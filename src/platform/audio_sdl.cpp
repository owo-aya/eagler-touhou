#include "platform/audio.h"
#include "resources/bgm_file.h"
#include "storage/storage.h"
#include <SDL3/SDL.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <eagler/audio/WebSfx.hpp>
namespace web_sfx = eagler::audio::web_sfx;
#endif
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

struct AudioBuffer {
    BgmWaveFormat format;
    std::shared_ptr<std::vector<uint8_t>> pcm;
    double frame=0;
    float volume=1,left=1,right=1;
    bool playing=false,looping=false;
    uint32_t block_bytes=0; // Music has eight half-second notification blocks.
#ifdef __EMSCRIPTEN__
    bool uploaded=false;
#endif
};

namespace {
SDL_AudioStream* output;
std::mutex buffers_lock;
std::vector<AudioBuffer*> buffers;
AudioOutputState output_state{};
struct MusicNotifications {
    std::mutex lock;
    std::condition_variable changed;
    bool pending=false,quit=false;
};
std::unique_ptr<MusicNotifications> notifications;

float gain(int32_t hundredths_db) {
    // DirectSound's minimum volume/pan attenuation is digital silence.
    return hundredths_db==-10000?0.0f:float(std::pow(10.0,double(hundredths_db)/2000.0));
}

#ifdef __EMSCRIPTEN__
AudioBuffer* web_voice(AudioBuffer* buffer) {
    // sound_load fills PCM on the title worker. The game consumes effects on the AudioContext thread.
    if (!buffer->uploaded) {
        const auto& format = buffer->format;
        buffer->uploaded = web_sfx::upload(buffer, buffer->pcm->data(),
            static_cast<unsigned>(buffer->pcm->size() / format.block_align),
            format.channels, format.samples_per_sec, format.bits_per_sample == 8 ? 2 : 1);
    }
    return buffer;
}
#endif

float sample(const AudioBuffer& buffer,uint32_t frame,int channel) {
    const int input_channel=buffer.format.channels==1?0:channel;
    const uint8_t* pcm=buffer.pcm->data()+size_t(frame)*buffer.format.block_align+
        input_channel*(buffer.format.bits_per_sample/8);
    if(buffer.format.bits_per_sample==8)return (int(*pcm)-128)*(1.0f/128.0f);
    int16_t value;std::memcpy(&value,pcm,2);
    return value*(1.0f/32768.0f);
}

void music_notification() {
    std::lock_guard lock(notifications->lock);
    notifications->pending=true; // Like the native auto-reset event, notifications coalesce.
    ++output_state.notifications;
    notifications->changed.notify_one();
}

void SDLCALL mix(void*,SDL_AudioStream* stream,int additional_bytes,int) {
    // SDL can call with zero additional demand while draining its converter.
    if(additional_bytes<=0)return;
    std::vector<float> mixed(additional_bytes/sizeof(float));
    const size_t frames=mixed.size()/2;
    {
        std::lock_guard lock(buffers_lock);
        for(AudioBuffer* buffer:buffers) {
            if(!buffer->playing)continue;
            const uint32_t length=uint32_t(buffer->pcm->size()/buffer->format.block_align);
            const double step=double(buffer->format.samples_per_sec)/44100.0;
            for(size_t frame=0;frame<frames;++frame) {
                const uint32_t first=uint32_t(buffer->frame);
                const uint32_t next=first+1<length?first+1:buffer->looping?0:first;
                const float fraction=float(buffer->frame-first);
                const float left=sample(*buffer,first,0),right=sample(*buffer,first,1);
                mixed[frame*2]+=(left+(sample(*buffer,next,0)-left)*fraction)*buffer->volume*buffer->left;
                mixed[frame*2+1]+=(right+(sample(*buffer,next,1)-right)*fraction)*buffer->volume*buffer->right;
                const uint32_t previous_block=buffer->block_bytes?
                    first*buffer->format.block_align/buffer->block_bytes:0;
                buffer->frame+=step;
                if(buffer->frame>=length) {
                    if(buffer->looping)buffer->frame-=length;
                    else {buffer->playing=false;break;}
                }
                if(buffer->block_bytes && previous_block!=
                    uint32_t(buffer->frame)*buffer->format.block_align/buffer->block_bytes)
                    music_notification();
            }
        }
        output_state.mixed_frames+=frames;
        for(size_t frame=0;frame<frames;++frame) {
            const float peak=std::max(std::abs(mixed[frame*2]),std::abs(mixed[frame*2+1]));
            if(peak!=0)++output_state.signal_frames;
            output_state.peak=std::max(output_state.peak,peak);
        }
    }
    if(SDL_PutAudioStreamData(stream,mixed.data(),int(mixed.size()*sizeof(float)))) {
        std::lock_guard lock(buffers_lock);output_state.submitted_frames+=frames;
    }
}

AudioBuffer* create_buffer(const BgmWaveFormat& format,uint32_t bytes,uint32_t block_bytes) {
    auto* buffer=new AudioBuffer{format,std::make_shared<std::vector<uint8_t>>(bytes)};
    buffer->block_bytes=block_bytes;
    std::lock_guard lock(buffers_lock);buffers.push_back(buffer);
    return buffer;
}
}

#ifdef __EMSCRIPTEN__
extern "C" EMSCRIPTEN_KEEPALIVE double th18_audio_queued_ms() {
    if (!output) return -1;
    const int bytes = SDL_GetAudioStreamQueued(output);
    return bytes < 0 ? -1 : bytes * 1000.0 / (44100 * 2 * sizeof(float));
}
#endif

bool audio_init() {
    output_state={};
    if(!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        storage_log("SDL audio init: %s",SDL_GetError());return false;
    }
    const SDL_AudioSpec format{SDL_AUDIO_F32,2,44100};
    output=SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,&format,mix,nullptr);
    if(!output){storage_log("SDL audio open: %s",SDL_GetError());return false;}
    const SDL_AudioDeviceID device=SDL_GetAudioStreamDevice(output);
    SDL_AudioSpec actual;int frames;
    SDL_GetAudioDeviceFormat(device,&actual,&frames);
    storage_log("SDL audio: %s, device %d Hz / %d channels / %d frames, mixer 44100 Hz stereo",
        SDL_GetAudioDeviceName(device),actual.freq,actual.channels,frames);
    SDL_ResumeAudioStreamDevice(output);
    return true;
}
void audio_shutdown() {
    SDL_DestroyAudioStream(output);output=nullptr;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}
int64_t audio_counter() {return static_cast<int64_t>(SDL_GetPerformanceCounter());}
int64_t audio_counter_frequency() {return static_cast<int64_t>(SDL_GetPerformanceFrequency());}
AudioBuffer* audio_create_effect(const BgmWaveFormat& format,uint32_t bytes) {
    return create_buffer(format,bytes,0);
}
AudioBuffer* audio_create_music(const BgmWaveFormat& format,uint32_t bytes,uint32_t block_bytes) {
    return create_buffer(format,bytes,block_bytes);
}
AudioBuffer* audio_duplicate_effect(AudioBuffer* source) {
    std::lock_guard lock(buffers_lock);
    auto* buffer=new AudioBuffer{source->format,source->pcm};
    buffer->volume=source->volume;buffer->left=source->left;buffer->right=source->right;
    buffers.push_back(buffer);return buffer;
}
void audio_release_buffer(AudioBuffer* buffer) {
#ifdef __EMSCRIPTEN__
    if (!buffer->block_bytes) web_sfx::erase(buffer);
#endif
    std::lock_guard lock(buffers_lock);
    std::erase(buffers,buffer);delete buffer;
}
void audio_lock_buffer(AudioBuffer* buffer,uint32_t offset,uint32_t bytes,void** data,uint32_t* locked_bytes) {
    buffers_lock.lock();
    *data=buffer->pcm->data()+offset;*locked_bytes=bytes;
}
void audio_unlock_buffer(AudioBuffer* buffer,void*,uint32_t) {
    if(buffer->block_bytes)++output_state.music_writes;
    buffers_lock.unlock();
}
void audio_set_position(AudioBuffer* buffer,uint32_t position) {
#ifdef __EMSCRIPTEN__
    if (!buffer->block_bytes) {
        web_sfx::seek(web_voice(buffer), position / buffer->format.block_align, buffer->format.samples_per_sec);
        return;
    }
#endif
    std::lock_guard lock(buffers_lock);buffer->frame=position/buffer->format.block_align;
}
void audio_set_volume(AudioBuffer* buffer,int32_t value) {
#ifdef __EMSCRIPTEN__
    if (!buffer->block_bytes) {
        web_sfx::volume(web_voice(buffer), gain(value));
        return;
    }
#endif
    std::lock_guard lock(buffers_lock);buffer->volume=gain(value);
}
void audio_set_pan(AudioBuffer* buffer,int32_t value) {
#ifdef __EMSCRIPTEN__
    if (!buffer->block_bytes) {
        web_sfx::pan(web_voice(buffer), value > 0 ? 1.0f - gain(-value) : gain(value) - 1.0f);
        return;
    }
#endif
    std::lock_guard lock(buffers_lock);
    buffer->left=value>0?gain(-value):1;
    buffer->right=value<0?gain(value):1;
}
void audio_play(AudioBuffer* buffer,uint32_t flags) {
#ifdef __EMSCRIPTEN__
    if (!buffer->block_bytes) {
        web_voice(buffer);
        if (web_sfx::cursor(buffer) >= buffer->pcm->size() / buffer->format.block_align)
            web_sfx::seek(buffer, 0, buffer->format.samples_per_sec);
        web_sfx::play(buffer, (flags & 1) != 0);
        return;
    }
#endif
    std::lock_guard lock(buffers_lock);
    if(buffer->frame>=buffer->pcm->size()/buffer->format.block_align)buffer->frame=0;
    buffer->looping=(flags&1)!=0;buffer->playing=true;
}
void audio_stop(AudioBuffer* buffer) {
#ifdef __EMSCRIPTEN__
    if (!buffer->block_bytes) {
        web_sfx::stop(buffer);
        return;
    }
#endif
    std::lock_guard lock(buffers_lock);buffer->playing=false;
}
uint32_t audio_status(AudioBuffer* buffer) {
#ifdef __EMSCRIPTEN__
    if (!buffer->block_bytes) return web_sfx::playing(buffer) ? AudioPlaying : 0;
#endif
    std::lock_guard lock(buffers_lock);return buffer->playing?AudioPlaying:0;
}
bool audio_refill_available(AudioBuffer* buffer,uint32_t offset,uint32_t block_bytes,uint32_t) {
    std::lock_guard lock(buffers_lock);
    // SDL reads owned PCM while holding this lock; only its current input block
    // must be retained. There is no hardware DMA write cursor for these bytes.
    return offset/block_bytes!=uint32_t(buffer->frame)*buffer->format.block_align/block_bytes;
}
void audio_create_music_notifications() {
    std::lock_guard lock(buffers_lock);notifications=std::make_unique<MusicNotifications>();
}
bool audio_wait_music_notification() {
    std::unique_lock lock(notifications->lock);
    notifications->changed.wait(lock,[]{return notifications->quit||notifications->pending;});
    if(notifications->quit)return false;
    notifications->pending=false;return true;
}
void audio_stop_music_notifications() {
    std::lock_guard lock(notifications->lock);
    notifications->quit=true;notifications->changed.notify_one();
}
void audio_destroy_music_notifications() {
    std::lock_guard lock(buffers_lock);notifications.reset();
}
AudioOutputState audio_output_state() {
    std::lock_guard lock(buffers_lock);
    AudioOutputState result=output_state;
    for(const auto* buffer:buffers) {
#ifdef __EMSCRIPTEN__
        if (!buffer->block_bytes) {
            if (web_sfx::playing(buffer)) ++result.voices;
            continue;
        }
#endif
        if(buffer->playing)++result.voices;
        if(buffer->block_bytes) {
            result.music_playing=buffer->playing;
            result.music_cursor=uint32_t(buffer->frame)*buffer->format.block_align;
            result.music_bytes=uint32_t(buffer->pcm->size());
        }
    }
    return result;
}
