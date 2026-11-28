// 声音与 BGM 播放实现（原版 sub_476410 / sub_452cb0 / sub_4546a0 / sub_48aba0 / sub_4895a0）。
// 原版 0x4895a0 / 0x48a730：八块通知缓冲，PCM 曲尾与 intro_size 连续拼接。
#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <mutex>
#include <thread>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "platform/audio.h"
#ifdef __EMSCRIPTEN__
#include "platform/web_bgm.h"
#include <emscripten.h>
#endif
#include "gameplay/score_data.h"
#include "presentation/sound.h"
#include "resources/bgm_file.h"
#include "resources/dat.h"
#include "storage/storage.h"

namespace {

constexpr int kMaxTracks = 32;

struct BgmPlayer {
    AudioBuffer* buffer;            // 八块循环流式缓冲
    std::FILE* file;                 // thbgm.dat
    std::future<void> thread;        // 音乐补充线程
    uint32_t block_size;             // 半秒 PCM，按 block_align 对齐
    uint32_t buffer_size;
    uint32_t refill_offset;          // 原版 CStreamingSound+0x90
    uint32_t read_position;          // 曲内下次读取位置，独立于环形播放游标
#ifdef __EMSCRIPTEN__
    uint32_t vorbis_block_positions[8];
    bool missing_vorbis_pcm;
#endif
    bool playing;
    int64_t started;
    int64_t paused_at;
    double paused_seconds;
    double initial_seconds;
    uint8_t* preloaded[kMaxTracks]; // 原版 476970 的曲目预载区
    BgmFmtEntry tracks[kMaxTracks];
    int track_count;
    int track;                    // Active source FMT; retained by kind3.
    int current_track;            // FMT index of stream-name 56d104; an empty name resolves to 0.
    int registered_track[kMaxTracks]; // 56f384: registered names, indexed by native resource slot.
    int memory_slot;              // Resource slot owning the active memory PCM.
    bool memory_source;           // CWaveFile+7c, independent of cached PCM availability.
    int volume;                   // 0..100
    int fade_remaining;           // 原版 CStreamingSound+0x18
    int fade_total;               // +0x1c
    bool fading;                  // +0x20 == 1
    std::atomic<int32_t> paused{0};          // 原kind6保存播放态，kind7只恢复此前播放中的缓冲。
};

enum class MusicSource { Archive, LocalArchive, Vorbis, None };
MusicSource music_source = MusicSource::Archive;
bool g_slot_ready[kMaxTracks];
bool g_audio_ready;
BgmPlayer g_bgm = {};
std::recursive_mutex g_bgm_lock;
std::recursive_mutex g_request_lock;
int64_t g_clock_frequency;
#ifdef __EMSCRIPTEN__
std::atomic<bool> music_mounted{false};
#endif

// 原版 0x4b47a0 资源表和 0x4c9b80 编号表；编号表按逻辑 ID 重排。
constexpr const char* kSeResources[72] = {
    "se_plst00.wav",
    "se_enep00.wav",
    "se_pldead00.wav",
    "se_power0.wav",
    "se_power1.wav",
    "se_tan00.wav",
    "se_tan01.wav",
    "se_tan02.wav",
    "se_ok00.wav",
    "se_cancel00.wav",
    "se_select00.wav",
    "se_gun00.wav",
    "se_cat00.wav",
    "se_lazer00.wav",
    "se_lazer01.wav",
    "se_enep01.wav",
    "se_damage00.wav",
    "se_item00.wav",
    "se_kira00.wav",
    "se_kira01.wav",
    "se_kira02.wav",
    "se_timeout.wav",
    "se_graze.wav",
    "se_powerup.wav",
    "se_pause.wav",
    "se_cardget.wav",
    "se_damage01.wav",
    "se_timeout2.wav",
    "se_invalid.wav",
    "se_slash.wav",
    "se_ch00.wav",
    "se_ch01.wav",
    "se_extend.wav",
    "se_cardget.wav",
    "se_nep00.wav",
    "se_bonus.wav",
    "se_bonus2.wav",
    "se_enep02.wav",
    "se_lazer02.wav",
    "se_nodamage.wav",
    "se_boon00.wav",
    "se_don00.wav",
    "se_boon01.wav",
    "se_ch02.wav",
    "se_ch03.wav",
    "se_extend2.wav",
    "se_pin00.wav",
    "se_pin01.wav",
    "se_lgods1.wav",
    "se_lgods2.wav",
    "se_lgods3.wav",
    "se_lgods4.wav",
    "se_lgodsget.wav",
    "se_msl.wav",
    "se_msl2.wav",
    "se_pldead01.wav",
    "se_heal.wav",
    "se_msl3.wav",
    "se_fault.wav",
    "se_noise.wav",
    "se_etbreak.wav",
    "se_tan03.wav",
    "se_wolf.wav",
    "se_bonus4.wav",
    "se_big.wav",
    "se_item01.wav",
    "se_release.wav",
    "se_changeitem.wav",
    "se_trophy.wav",
    "se_warpl.wav",
    "se_warpr.wav",
    "se_notice.wav",
};
struct SeDefinition {
    int resource;
    int32_t volume;
    uint32_t play_flags;
};
constexpr SeDefinition kSeDefinitions[84] = {
    {0, -1900, 0}, // 0
    {0, -200, 0}, // 1
    {2, -1100, 0}, // 2
    {1, -1200, 0}, // 3
    {1, -1500, 0}, // 4
    {15, -900, 0}, // 5
    {37, -500, 0}, // 6
    {8, -500, 0}, // 7
    {8, -300, 0}, // 8
    {9, -400, 0}, // 9
    {10, -800, 0}, // 10
    {21, -500, 0}, // 11
    {27, -300, 0}, // 12
    {23, -100, 0}, // 13
    {24, -800, 0}, // 14
    {25, -800, 0}, // 15
    {28, 0, 0}, // 16
    {32, -100, 0}, // 17
    {13, -1300, 0}, // 18
    {14, -1400, 0}, // 19
    {38, -3000, 1}, // 20
    {5, -1900, 0}, // 21
    {6, -2200, 0}, // 22
    {7, -2400, 0}, // 23
    {5, -300, 0}, // 24
    {6, -1800, 0}, // 25
    {7, -1800, 0}, // 26
    {5, -1100, 0}, // 27
    {3, -700, 0}, // 28
    {4, -700, 0}, // 29
    {30, -300, 0}, // 30
    {31, -300, 0}, // 31
    {11, -1500, 0}, // 32
    {12, -300, 0}, // 33
    {16, -880, 0}, // 34
    {26, -500, 0}, // 35
    {39, -880, 0}, // 36
    {17, -1500, 0}, // 37
    {18, -1100, 0}, // 38
    {19, -1300, 0}, // 39
    {20, -1500, 0}, // 40
    {18, -500, 0}, // 41
    {22, -600, 0}, // 42
    {22, -700, 0}, // 43
    {29, 0, 0}, // 44
    {29, -600, 0}, // 45
    {33, 0, 0}, // 46
    {35, 0, 0}, // 47
    {36, 0, 0}, // 48
    {34, -200, 0}, // 49
    {40, -500, 0}, // 50
    {41, 0, 0}, // 51
    {42, 0, 0}, // 52
    {42, -300, 0}, // 53
    {43, -300, 0}, // 54
    {44, -1500, 1}, // 55
    {45, 0, 0}, // 56
    {46, -200, 0}, // 57
    {47, -200, 0}, // 58
    {48, -500, 0}, // 59
    {49, -500, 0}, // 60
    {50, -500, 0}, // 61
    {51, 0, 0}, // 62
    {52, 0, 0}, // 63
    {53, -900, 0}, // 64
    {54, -900, 0}, // 65
    {55, 0, 0}, // 66
    {56, 0, 0}, // 67
    {57, -2500, 0}, // 68
    {58, -500, 0}, // 69
    {59, 0, 0}, // 70
    {60, -400, 0}, // 71
    {61, -500, 0}, // 72
    {62, -500, 0}, // 73
    {63, 0, 0}, // 74
    {64, 0, 0}, // 75
    {65, 0, 0}, // 76
    {66, 0, 0}, // 77
    {67, 0, 0}, // 78
    {68, 0, 0}, // 79
    {70, 0, 0}, // 80
    {69, 0, 0}, // 81
    {68, -500, 0}, // 82
    {71, 0, 0}, // 83
};
struct SePlayer {
    AudioBuffer* buffer;
    bool resume;
};
struct SeRequest {
    int id;
    int count; // -1 = 停止；正值 = 合并的声像数。
    int pan_sum;
};
SePlayer g_se[84];
SeRequest g_se_requests[12];
int g_se_request_count;
int g_se_volume = 100;
bool g_se_enabled = true;

// sub_476830：按 RIFF chunk 长度走到所需块。
const uint8_t* wave_chunk(const uint8_t* wave, const char* name) {
    const uint8_t* chunk = wave + 12;
    while (std::memcmp(chunk, name, 4) != 0)
        chunk += 8 + *reinterpret_cast<const uint32_t*>(chunk + 4);
    return chunk + 8;
}

// sub_4776f0：同资源不同编号用 DuplicateSoundBuffer，播放状态各自独立。
void load_se() {
    for (int id = 0; id < 84; ++id) {
        int previous = 0;
        while (previous < id && kSeDefinitions[previous].resource != kSeDefinitions[id].resource)
            ++previous;
        if (previous != id) {
            g_se[id].buffer=audio_duplicate_effect(g_se[previous].buffer);
            continue;
        }
        size_t size;
        auto* wave = static_cast<uint8_t*>(dat_read(kSeResources[kSeDefinitions[id].resource], &size));
        BgmWaveFormat format = {};
        std::memcpy(&format, wave_chunk(wave, "fmt "), 16);
        const uint8_t* pcm = wave_chunk(wave, "data");
        const uint32_t pcm_size = *reinterpret_cast<const uint32_t*>(pcm - 4);
        g_se[id].buffer=audio_create_effect(format,pcm_size);
        void* destination;
        uint32_t bytes;
        audio_lock_buffer(g_se[id].buffer,0, pcm_size, &destination, &bytes);
        std::memcpy(destination, pcm, pcm_size);
        audio_unlock_buffer(g_se[id].buffer,destination, bytes);
        std::free(wave);
    }
}

// sub_4775e3：SE 使用原版三次曲线及每个编号的基础音量。
int32_t se_volume_db(int id) {
    if (g_se_volume == 0) return -10000;
    const float amount = 1.0f - g_se_volume / 100.0f;
    return static_cast<int32_t>((1.0f - amount * amount * amount) *
                             (kSeDefinitions[id].volume + 5000)) - 5000;
}

void queue_se(int id, int pan) {
    int index = 0;
    while (index < g_se_request_count && g_se_requests[index].id != id) ++index;
    if (index == g_se_request_count) {
        // 原版十二种编号的请求上限：按到达顺序占槽，没有优先级抢占。
        if (g_se_request_count == 12) return;
        g_se_requests[g_se_request_count++] = {id, 1, pan};
    } else {
        SeRequest& request = g_se_requests[index];
        if (request.count < 0 || request.count == 60) return;
        ++request.count;
        request.pan_sum += pan;
    }
}


// sub_452cb0: 读 thbgm.fmt。原版从 "../../bgm/thbgm.fmt" 读；
// 本发布的 thbgm.fmt 在 th18.dat 里，所以走 DAT。
void load_tracks() {
    size_t size = 0;
    void* data = dat_read("thbgm.fmt", &size);
    if (data == nullptr) {
        return;
    }
    int count = static_cast<int>(size / sizeof(BgmFmtEntry));
    if (count > kMaxTracks) {
        count = kMaxTracks;
    }
    std::memcpy(g_bgm.tracks, data, static_cast<size_t>(count) * sizeof(BgmFmtEntry));
    g_bgm.track_count = count;
    std::free(data);
}

// sub_48aba0: 打开 thbgm.dat（工作目录已由 platform 切到游戏目录）。
void seek_source(uint32_t position) {
    const auto& entry = g_bgm.tracks[g_bgm.track];
#ifdef __EMSCRIPTEN__
    if (music_source == MusicSource::LocalArchive) return;
    if (music_source == MusicSource::Vorbis) {
        web_bgm_seek(entry, position);
        return;
    }
#endif
    if (!g_bgm.memory_source) {
        if (!g_bgm.file) g_bgm.file = file_open("thbgm.dat", "rb");
        std::fseek(g_bgm.file, entry.track_offset + position, SEEK_SET);
    }
}

void close_source() {
#ifdef __EMSCRIPTEN__
    if (music_source == MusicSource::Vorbis) web_bgm_close();
#endif
    if (g_bgm.file) {
        std::fclose(g_bgm.file);
        g_bgm.file = nullptr;
    }
}

// sub_48a5a0：配置百分比与过程衰减分别参与计算；正常播放传 0。
// 原版逐步使用单精度，乘积向零截断之后才减 5000；只有配置恰为 0 特判。
int32_t volume_db(int attenuation) {
    if (g_bgm.volume == 0) return -10000;
    const float amount = 1.0f - static_cast<float>(g_bgm.volume) / 100.0f;
    const float scale = 1.0f - amount * amount;
    return static_cast<int32_t>(scale * static_cast<float>(attenuation + 5000)) - 5000;
}

// 48acc0 / 48a1a0 / 48a730：读至曲尾，再从 intro_size 继续填满同一块。
// 播放游标始终在 DirectSound 环形缓冲内行进，不在音乐循环点跳转。
void fill_pcm(void* destination, uint32_t size, uint32_t ring_offset = 0) {
    const BgmFmtEntry& entry = g_bgm.tracks[g_bgm.track];
    auto* out = static_cast<uint8_t*>(destination);
    while (size != 0) {
        if (g_bgm.read_position == static_cast<uint32_t>(entry.track_size)) {
            g_bgm.read_position = entry.intro_size;
            seek_source(g_bgm.read_position);
        }
        uint32_t count = entry.track_size - g_bgm.read_position;
        if (count > size) count = size;
#ifdef __EMSCRIPTEN__
        if (music_source == MusicSource::Vorbis) {
            const auto in_block = ring_offset % g_bgm.block_size;
            if (!in_block)
                g_bgm.vorbis_block_positions[ring_offset / g_bgm.block_size] = g_bgm.read_position;
            count = std::min(count, g_bgm.block_size - in_block);
            ring_offset += count;
            if (!web_bgm_read(out, count)) g_bgm.missing_vorbis_pcm = true;
        } else if (music_source == MusicSource::LocalArchive && !g_bgm.memory_source) {
            web_bgm_read_archive(entry.track_offset + g_bgm.read_position, out, count);
        } else
#endif
        if (g_bgm.memory_source) {
            std::memcpy(out, g_bgm.preloaded[g_bgm.memory_slot] + g_bgm.read_position, count);
        } else {
            std::fread(out,1,count,g_bgm.file);
        }
        g_bgm.read_position += count;
        out += count;
        size -= count;
    }
}

void bgm_thread() {
    while (audio_wait_music_notification()) {
        g_bgm_lock.lock();
        if (g_bgm.playing) {
            // 48a730：一次通知填一块；write cursor 前一块属于声卡，不能覆盖。
            if (audio_refill_available(g_bgm.buffer,g_bgm.refill_offset,g_bgm.block_size,g_bgm.buffer_size)) {
#ifndef TH18_SDL
                uint32_t status;
                status=audio_status(g_bgm.buffer);
                if ((status & AudioBufferLost) != 0) {
                    // 48a7d9 / 48a1a0：丢失缓冲时恢复并从曲首重新填充。
                    int32_t restored;
                    do {
                        restored = audio_restore_buffer(g_bgm.buffer);
                        if (restored == AudioBufferLostError) std::this_thread::sleep_for(std::chrono::milliseconds(10));
                        restored = audio_restore_buffer(g_bgm.buffer);
                    } while (restored != 0);
                    g_bgm.read_position = 0;
                    if (!g_bgm.memory_source)
                        std::fseek(g_bgm.file,g_bgm.tracks[g_bgm.track].track_offset,SEEK_SET);
                    void* pcm;
                    uint32_t bytes;
                    audio_lock_buffer(g_bgm.buffer,0, g_bgm.buffer_size, &pcm, &bytes);
                    fill_pcm(pcm, bytes);
                    audio_unlock_buffer(g_bgm.buffer,pcm, bytes);
                } else
#endif
                {
                    void* pcm;
                    uint32_t bytes;
                    audio_lock_buffer(g_bgm.buffer,g_bgm.refill_offset, g_bgm.block_size, &pcm, &bytes);
                    fill_pcm(pcm, bytes, g_bgm.refill_offset);
                    audio_unlock_buffer(g_bgm.buffer,pcm, bytes);
                    g_bgm.refill_offset = (g_bgm.refill_offset + bytes) % g_bgm.buffer_size;
                }
            }
        }
        g_bgm_lock.unlock();
    }

}

// 4895a0 / 489e90 / 48a1a0: same buffer creation for a new track and 48af10 seek.
// The owner creates the events/thread once; seek retains them and the source.
void create_bgm_buffer(int format_track) {
    g_bgm.buffer=audio_create_music(g_bgm.tracks[format_track].wave_format,g_bgm.buffer_size,g_bgm.block_size);
#ifdef __EMSCRIPTEN__
    g_bgm.missing_vorbis_pcm = false;
#endif
}

// 48a1a0 is a separate request phase from 489e90 buffer construction.
void fill_bgm_buffer() {
    void* pcm;uint32_t bytes;
    audio_lock_buffer(g_bgm.buffer,0,g_bgm.buffer_size,&pcm,&bytes);
    fill_pcm(pcm,bytes);audio_unlock_buffer(g_bgm.buffer,pcm,bytes);
    audio_set_position(g_bgm.buffer,0);
}

void reset_bgm_source() {
    g_bgm.read_position=g_bgm.refill_offset=0;
    seek_source(0);
}

// 48a620: kind3 stops without destroying the CStreamingSound/worker.
void stop_bgm_buffer(bool close_file) {
    if(g_bgm.buffer==nullptr)return;
    g_bgm_lock.lock();
    g_bgm.playing=false;g_bgm.fading=false;
#ifdef __EMSCRIPTEN__
    g_bgm.missing_vorbis_pcm = false;
#endif
    g_bgm.paused.exchange(0);
    audio_stop(g_bgm.buffer);audio_set_position(g_bgm.buffer,0);
    // Repeated stop/shutdown after pause used CloseHandle(INVALID_HANDLE_VALUE),
    // which leaves the already closed stream alone.
    if (close_file) close_source();
    g_bgm_lock.unlock();
}

void destroy_bgm_owner() {
    g_bgm.thread.get();
    audio_destroy_music_notifications();
    audio_release_buffer(g_bgm.buffer);g_bgm.buffer=nullptr;
    // CSound's registered/stream names outlive the CStreamingSound owner.
}

// 476b40: kind1's synchronous release before replacing registered PCM.
void release_bgm() {
    if(g_bgm.buffer==nullptr)return;
    stop_bgm_buffer(true);
    audio_stop_music_notifications();g_bgm.thread.wait();
    destroy_bgm_owner();
}

// 476970: cached data does not itself select a memory-backed active source.
void register_bgm_slot(int slot,int track) {
    if(g_bgm.registered_track[slot]==track && g_slot_ready[slot])return;
    g_bgm.registered_track[slot]=track;
    if((storage_config().data[0x50]&0x10)==0 || !g_audio_ready)return;
    g_slot_ready[slot] = true;
    // Vorbis uses the active ring even when TH18 selects preloaded playback.
    if (music_source == MusicSource::Vorbis || music_source == MusicSource::None) return;
    std::free(g_bgm.preloaded[slot]);g_bgm.preloaded[slot]=nullptr;
    const BgmFmtEntry& entry=g_bgm.tracks[track];
    g_bgm.preloaded[slot]=static_cast<uint8_t*>(std::malloc(entry.preload_size));
#ifdef __EMSCRIPTEN__
    if (music_source == MusicSource::LocalArchive) {
        web_bgm_read_archive(entry.track_offset, g_bgm.preloaded[slot], entry.preload_size);
        return;
    }
#endif
    std::FILE* file=file_open("thbgm.dat","rb");
    std::fseek(file,entry.track_offset,SEEK_SET);
    std::fread(g_bgm.preloaded[slot],1,entry.preload_size,file);
    std::fclose(file);
}

// 4895a0/4898f0: create an owner once, retaining it for streamed requests.
void create_bgm_owner(int track,bool memory_source,int slot) {
    const BgmFmtEntry& entry=g_bgm.tracks[track];
    g_bgm.track=track;g_bgm.memory_source=memory_source;g_bgm.memory_slot=slot;
    g_bgm.block_size=entry.wave_format.samples_per_sec*entry.wave_format.block_align/2;
    g_bgm.block_size-=g_bgm.block_size%entry.wave_format.block_align;
    g_bgm.buffer_size=g_bgm.block_size*8;
    g_bgm.refill_offset=g_bgm.read_position=0;g_bgm.playing=false;
    g_bgm.fading=false;g_bgm.fade_remaining=g_bgm.fade_total=0;
    g_bgm.initial_seconds=g_bgm.paused_seconds=0;
    g_bgm.started=g_bgm.paused_at=0;
    g_bgm.paused.exchange(0);
    seek_source(0);
    audio_create_music_notifications();
    create_bgm_buffer(track);
    g_bgm.thread=std::async(std::launch::async,bgm_thread);
}

// 48a440 resets transport/fade state when a prepared buffer starts playing.
void play_bgm_buffer() {
    g_bgm.fading=false;g_bgm.fade_remaining=g_bgm.fade_total=0;
    g_bgm.paused.exchange(0);
    g_bgm.initial_seconds=g_bgm.paused_seconds=0;
    g_bgm.started=audio_counter();g_bgm.playing=true;
    audio_set_volume(g_bgm.buffer,volume_db(0));
    audio_play(g_bgm.buffer,1);
}

// TH18 477a50/476d20: 31 request entries plus the original empty sentinel.
struct BgmRequest {int kind,param,phase,track;};
BgmRequest g_bgm_requests[32];
int g_bgm_request_count;
void request_bgm(int kind,int param=0,int track=0) {
    g_request_lock.lock();
    if(g_bgm_request_count!=31) g_bgm_requests[g_bgm_request_count++]={kind,param,0,track};
    g_request_lock.unlock();
}
void pop_bgm_request() {
    --g_bgm_request_count;
    std::memmove(g_bgm_requests,g_bgm_requests+1,g_bgm_request_count*sizeof(BgmRequest));
}

void pause_bgm_now() {
    // 47712a reads the current configuration, independently of playback's
    // stream/preload gate (mode 0 may still play through the stream path).
    if (storage_config().data[0x45] == 1 && g_bgm.buffer != nullptr) {
        g_bgm_lock.lock();
        uint32_t status;
        status=audio_status(g_bgm.buffer);
        const bool playing = (status & AudioPlaying) != 0;
        g_bgm.paused.exchange(playing ? 1 : 0);
        if (playing) {
            g_bgm.playing = false;
            audio_stop(g_bgm.buffer);
            g_bgm.paused_at=audio_counter();
            if (!g_bgm.memory_source) {
                close_source();
            }
        }
        g_bgm_lock.unlock();
    }
}

void resume_bgm_now() {
    // 4771de tests mode before touching the saved pause state.
    if (storage_config().data[0x45] == 1 && g_bgm.buffer != nullptr &&
        g_bgm.paused.exchange(0) != 0) {
        g_bgm_lock.lock();
        if (!g_bgm.memory_source) {
            seek_source(g_bgm.read_position);
        }
        int64_t now;
        now=audio_counter();
        g_bgm.paused_seconds += static_cast<double>(now - g_bgm.paused_at) / g_clock_frequency;
        g_bgm.playing = true;
        audio_play(g_bgm.buffer,1);
        g_bgm_lock.unlock();
    }
}

// Each call matches one 476d20 request-consumer invocation, including rescans.
void process_bgm_requests_unlocked() {
    while(g_bgm_request_count!=0) {
        BgmRequest& q=g_bgm_requests[0];
        switch(q.kind) {
        case 1:
            if((storage_config().data[0x50]&0x10)!=0)release_bgm();
            register_bgm_slot(q.param,q.track);
            pop_bgm_request();continue; // Only kind1 continues within this call.
        case 2:
            if (music_source == MusicSource::None) {
                g_bgm.current_track = q.param < 0 ? q.track : g_bgm.registered_track[q.param];
                break;
            }
            // 476e42 re-reads the rewritten param on every invocation.
            if((storage_config().data[0x50]&0x10)==0 || q.param<0) {
                if(g_bgm.buffer==nullptr)break;
                if(q.phase==0)stop_bgm_buffer(false);
                else if(q.phase==1) {
                    const int track=q.param<0?q.track:g_bgm.registered_track[q.param];
                    g_bgm.current_track=track;q.param=track;
                    g_bgm_lock.lock();
                    audio_release_buffer(g_bgm.buffer);create_bgm_buffer(track);
                    g_bgm_lock.unlock();
                } else if(q.phase==2) {
                    // 48adc0 leaves a memory-backed source unchanged.
                    if(!g_bgm.memory_source) {
                        g_bgm.track=q.param;
                        reset_bgm_source();
                    }
                } else if(q.phase==3) {
                    g_bgm_lock.lock();
                    reset_bgm_source();q.param=g_bgm.tracks[g_bgm.track].track_size!=0;
                    fill_bgm_buffer();g_bgm_lock.unlock();
                } else if(q.phase==4) {
                    g_bgm_lock.lock();play_bgm_buffer();g_bgm_lock.unlock();
                } else if(q.phase>6)break;
            } else {
                if(q.phase==0) {
                    const int slot=q.param;
                    if(!g_audio_ready || storage_config().data[0x45]==0 || !g_slot_ready[slot])break;
                    create_bgm_owner(g_bgm.registered_track[slot],true,slot);
                } else if(q.phase==2) {
                    reset_bgm_source();
                } else if(q.phase==5) {
                    g_bgm_lock.lock();
                    q.param=g_bgm.tracks[g_bgm.track].track_size!=0;
                    fill_bgm_buffer();g_bgm_lock.unlock();
                } else if(q.phase==7) {
                    g_bgm_lock.lock();play_bgm_buffer();g_bgm_lock.unlock();
                } else if(q.phase>19)break;
            }
            ++q.phase;return;
        case 3:
            if(g_bgm.buffer!=nullptr && q.phase==0){stop_bgm_buffer(true);++q.phase;return;}
            break;
        case 4:
            if(g_bgm.buffer==nullptr)break;
            if(q.phase==0)stop_bgm_buffer(true);
            else if(q.phase==1)audio_stop_music_notifications();
            else if(q.phase==2) {
                if(g_bgm.thread.wait_for(std::chrono::milliseconds(0x100))!=std::future_status::ready) {
                    audio_stop_music_notifications();return;
                }
            } else if(q.phase==3)destroy_bgm_owner();
            else if(q.phase==10)break;
            ++q.phase;return;
        case 5:
            if(g_bgm.buffer!=nullptr) {
                g_bgm.fade_total=int(float(q.param)*60.0f);
                g_bgm.fade_remaining=g_bgm.fade_total;g_bgm.fading=true;
            }
            break;
        case 6:pause_bgm_now();break;
        case 7:resume_bgm_now();break;
        case 8:if(g_bgm.buffer!=nullptr)audio_set_volume(g_bgm.buffer,volume_db(0));break;
        }
        pop_bgm_request();return;
    }
}

void process_bgm_requests() {
    g_request_lock.lock();
    process_bgm_requests_unlocked();
    g_request_lock.unlock();
}
void request_registered_play(int slot) {
    if((storage_config().data[0x50]&0x10)!=0)request_bgm(4);
    request_bgm(2,slot);
}
void mark_bgm_heard(int track) {
    constexpr int music_index[]={0,1,2,3,4,5,6,7,8,9,10,11,12,15,16,13,14,0};
    score_data().state[0x26+music_index[track]]=1;
}

void consume_se_requests() {
    if (!g_se_enabled) return;
    for (int index = 0; index < g_se_request_count; ++index) {
        const SeRequest& request = g_se_requests[index];
        SePlayer& se = g_se[request.id];
        if (request.count < 0) {
            uint32_t status;
            status=audio_status(se.buffer);
            se.resume = (status & AudioPlaying) != 0;
            audio_stop(se.buffer);
        } else {
            audio_stop(se.buffer);
            audio_set_position(se.buffer,0);
            audio_set_pan(se.buffer,request.pan_sum / request.count);
            audio_set_volume(se.buffer,se_volume_db(request.id));
            audio_play(se.buffer,kSeDefinitions[request.id].play_flags);
        }
    }
    g_se_request_count = 0;
}

}  // namespace

#ifdef __EMSCRIPTEN__
extern "C" EMSCRIPTEN_KEEPALIVE void th18_music_mounted() {
    music_mounted.store(true);
}

static void restore_mounted_music() {
    if (!music_mounted.load()) return;
    std::unique_lock lock(g_bgm_lock, std::try_to_lock);
    if (!lock || !music_mounted.exchange(false) || !g_bgm.buffer || !g_bgm.missing_vorbis_pcm) return;

    // refill_offset is the oldest half-second block, even after loops and pauses.
    const auto start = g_bgm.refill_offset;
    const auto position = g_bgm.vorbis_block_positions[start / g_bgm.block_size];
    if (!web_bgm_seek(g_bgm.tracks[g_bgm.track], position)) return;
    g_bgm.read_position = position;
    g_bgm.missing_vorbis_pcm = false;
    void* pcm;
    uint32_t bytes;
    audio_lock_buffer(g_bgm.buffer, 0, g_bgm.buffer_size, &pcm, &bytes);
    fill_pcm(static_cast<uint8_t*>(pcm) + start, bytes - start, start);
    fill_pcm(pcm, start);
    audio_unlock_buffer(g_bgm.buffer, pcm, bytes);
    if (g_bgm.paused.load() && !g_bgm.memory_source) web_bgm_close();
}

void sound_set_music_archive_url(const char* url) {
    web_bgm_set_archive_url(url);
    music_source = MusicSource::LocalArchive;
}

void sound_set_music_source(const char* mode) {
    if (std::strcmp(mode, "ogg") == 0) music_source = MusicSource::Vorbis;
    else if (std::strcmp(mode, "none") == 0) music_source = MusicSource::None;
}
#endif

// sub_476410: CSound::Init。
void sound_init() {
    g_audio_ready=audio_init();
    if(!g_audio_ready)return;
    g_se_request_count = 0;

    g_clock_frequency=audio_counter_frequency();
    g_bgm.file = nullptr;
    g_bgm.track=g_bgm.current_track=0;
    std::memset(g_bgm.registered_track,0,sizeof(g_bgm.registered_track));
    std::memset(g_slot_ready,0,sizeof(g_slot_ready));
    g_bgm_request_count=0;
    g_bgm.volume = storage_config().data[0x4a]; // 453db0 initializes the field without a kind8 request.
}

void sound_load() {
    load_se();
    load_tracks();
    // 453db0 creates the stream owner at startup when preloading is off.
    if(music_source != MusicSource::None && (storage_config().data[0x50]&0x10)==0)create_bgm_owner(0,false,0);
}

// sub_476320: CSound::Shutdown。
void sound_shutdown() {
    request_bgm(4);bgm_flush();
    for (uint8_t*& pcm : g_bgm.preloaded) {
        std::free(pcm);
        pcm = nullptr;
    }
    for (SePlayer& se : g_se) {
        audio_stop(se.buffer);
        audio_release_buffer(se.buffer);
        se = {};
    }
    g_se_request_count = 0;
    close_source();
    audio_shutdown();g_audio_ready=false;
}

void sound_play_se(int id) {
    queue_se(id, 0);
}

void sound_play_se_at(int id, float x) {
    queue_se(id, static_cast<int>((x * 1000.0f) / 192.0f));
}

void sound_set_se_pan(int id, float x) {
    audio_set_pan(g_se[id].buffer,static_cast<int>((x * 1000.0f) / 192.0f));
}

void sound_stop_se(int id) {
    int index = 0;
    while (index < g_se_request_count && g_se_requests[index].id != id) ++index;
    if (index == g_se_request_count) {
        if (g_se_request_count == 12) return;
        g_se_requests[g_se_request_count++] = {id, -1, 0};
    } else {
        g_se_requests[index].count = -1;
    }
}

void sound_update() {
    if(!g_audio_ready)return; // 476d4a: the consumer requires an initialized audio device.
    process_bgm_requests();
#ifdef __EMSCRIPTEN__
    restore_mounted_music();
#endif
    // sub_453460：先消费 kind 5，再在同一逻辑帧递减，SE 开关不影响 BGM。
    if (g_bgm.fading) {
        --g_bgm.fade_remaining;
        if (g_bgm.fade_remaining < 1) {
            g_bgm.fading = false;
            g_bgm_lock.lock();
            g_bgm.playing = false;
            audio_stop(g_bgm.buffer);
            g_bgm_lock.unlock();
        } else {
            const int step = g_bgm.fade_remaining * 5000 / g_bgm.fade_total - 5000;
            audio_set_volume(g_bgm.buffer,volume_db(step));
        }
    }
    consume_se_requests();
}

void sound_pause_se() {
    g_se_request_count = 0;
    for (SePlayer& se : g_se) {
        se.resume = false;
        if (!se.buffer) continue;
        uint32_t status;
        status=audio_status(se.buffer);
        se.resume = (status & AudioPlaying) != 0;
        audio_stop(se.buffer);
    }
}

void sound_resume_se() {
    for (int id = 0; id < 84; ++id)
        if (g_se[id].buffer && g_se[id].resume)
            audio_play(g_se[id].buffer,kSeDefinitions[id].play_flags);
}

void sound_set_se_volume(int volume) {
    g_se_volume = volume;
}

void sound_set_se_enabled(bool enabled) {
    g_se_enabled = enabled;
}

// 454620 registers a filename; 4546a0 consumes an already registered slot.
void bgm_prepare_slot(int slot,int track) {request_bgm(1,slot,track);}
void bgm_play_registered(int slot) {
    request_registered_play(slot);mark_bgm_heard(g_bgm.registered_track[slot]);
}
bool bgm_stage_music(int slot) {
    // 43e4c5 compares the requested name before queueing or creating its effect.
    if(g_bgm.current_track==g_bgm.registered_track[slot])return false;
    bgm_play_registered(slot);return true;
}
void bgm_play(int track) {
    bgm_prepare_slot(0,track);request_registered_play(0);mark_bgm_heard(track);
}
void bgm_flush() {
    // 443153 / 458afe: explicitly drain the original consumer, not logic frames.
    while(g_audio_ready && g_bgm_request_count!=0){process_bgm_requests();consume_se_requests();}
}
void bgm_wait_requests() {
    for (;;) {
        g_request_lock.lock();
        const bool empty = g_bgm_request_count == 0;
        g_request_lock.unlock();
        if (empty) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
}

void bgm_clear_stream_name() {g_bgm.current_track=0;} // 56d104[0]=0; 476890 resolves empty to FMT0.

void bgm_preview(const char* name) {
    const char* basename = std::strrchr(name, '/');
    basename = basename == nullptr ? name : basename + 1;
    char filename[64];
    std::sprintf(filename, "%s.wav", basename);
    bgm_stop();
    for (int track = 0; track < g_bgm.track_count; ++track) {
        if (std::strcmp(filename, g_bgm.tracks[track].filename) == 0) {
            bgm_prepare_slot(0,track);request_registered_play(0);
            break;
        }
    }
    // Music-room playback calls the sound queue directly, then marks only #0.
    score_data().state[0x26] = 1;
}

int bgm_current_track() { return g_bgm.current_track; }

double bgm_position() {
    if (g_bgm.buffer == nullptr) return 0;
    int64_t now;
    now=audio_counter();
    double seconds = static_cast<double>(now - g_bgm.started) /
                     g_clock_frequency - g_bgm.paused_seconds + g_bgm.initial_seconds;
    const BgmFmtEntry& entry = g_bgm.tracks[g_bgm.track];
    const double end = static_cast<double>(entry.track_size) / entry.wave_format.avg_bytes_per_sec;
    const double loop = static_cast<double>(entry.track_size - entry.intro_size) / entry.wave_format.avg_bytes_per_sec;
    while (seconds >= end) seconds -= loop;
    return seconds;
}

void bgm_play_at(int track,double seconds) {
    // 458e40 queues kind2/-1, drains it, then performs the saved-time seek.
    request_bgm(2,-1,track);bgm_flush();
    if(g_bgm.buffer!=nullptr)bgm_seek(seconds);
}

void bgm_seek(double seconds) {
    if (g_bgm.buffer == nullptr) return;
    g_bgm_lock.lock();
    // 48af10 stops/recreates only the buffer; the PCM source and worker survive.
    audio_stop(g_bgm.buffer);
    audio_release_buffer(g_bgm.buffer);
    const BgmFmtEntry& entry = g_bgm.tracks[g_bgm.track];
    int position = static_cast<int>(entry.wave_format.samples_per_sec * seconds) *
                   entry.wave_format.block_align - entry.wave_format.block_align;
    if (position < 0) position = 0;
    if (!g_bgm.memory_source) {
        // 48acc0 adjusts a stream position by one loop segment only.
        if (position >= entry.track_size) position += entry.intro_size - entry.track_size;
    } else {
        // The original preloaded branch resets its PCM pointer, ignoring offset.
        position = 0;
    }
    seek_source(position);
    g_bgm.read_position = position;
    g_bgm.refill_offset = 0;
    create_bgm_buffer(g_bgm.track);fill_bgm_buffer();
    // 48a440: clear fade/pause state, restore volume, restart the position clock.
    g_bgm.fading = false;
    g_bgm.fade_remaining = g_bgm.fade_total = 0;
    g_bgm.paused.exchange(0);
    g_bgm.paused_seconds = 0;
    g_bgm.initial_seconds = seconds;
    g_bgm.started=audio_counter();
    g_bgm.playing = true;
    audio_set_volume(g_bgm.buffer,volume_db(0));
    audio_play(g_bgm.buffer,1);
    g_bgm_lock.unlock();
}

void bgm_stop() {request_bgm((storage_config().data[0x50]&0x10)!=0?4:3);}
void bgm_pause() {request_bgm(6);bgm_flush();} // Every actual pause caller drains before capture.
void bgm_resume() {request_bgm(7);} // 45a249: normal unpause leaves consumption to A1.

// sub_454720 / sub_476d20 kind 5：MSG 已在调用前按游戏速度换算秒数。
void bgm_fade(float seconds) {request_bgm(5,static_cast<int>(seconds));}

// CSound+0x5730 音量。
void bgm_set_volume(int volume) {
    g_bgm.volume=volume;request_bgm(8);
}
