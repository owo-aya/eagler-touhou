#include "replay/replay.h"
#include "replay/replay_date.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cmath>
#include <memory>
#include <utility>
#ifdef TH18_SDL
#include <SDL3/SDL.h>
#else
#include <windows.h>
#endif

#include "cards/card_manager.h"
#include "core/app.h"
#include "core/game_session.h"
#include "core/input.h"
#include "dev/compare.h"
#include "dev/compare_fields.h"
#include "core/rng.h"
#include "stage/session.h"
#if TH18_THPRAC
#include "stage/enemy.h"
#endif
#include "player/player.h"
#include "presentation/sound.h"
#include "presentation/text.h"
#include "resources/dat.h"

namespace {
struct ReplayMotion {
    uint32_t tick;
    float x, y; // Pixels per movement callback, before the stage time scale.
};

struct ReplayStage {
    std::vector<ReplayMotion> motion;
    size_t motion_cursor = 0;
    uint32_t motion_tick = 0;
    ReplayStageHeader header{};
    std::vector<ReplayFrame> frames;
    std::vector<uint8_t> fps;
    size_t fps_offset = 0;
    bool present = false;
};
using DecodedReplay = std::unique_ptr<uint8_t, decltype(&std::free)>;

ReplayMode g_mode = ReplayMode::None;
ReplayInfo g_info{};
ReplayStage g_stages[8];
ReplayInfo g_preview_info{}; // 4615e0 mode 2 does not publish a live Replay owner.
ReplayStageHeader g_preview_headers[8]{};
bool g_preview_present[8]{};
std::string g_selected_file;
bool g_selected_from_dat;
bool g_owner_present;
DecodedReplay g_decoded{nullptr, std::free};
int32_t g_stage = 0;
int32_t g_prepared_stage = 0; // Next header is prepared before 462da2/462df5 switches the live owner.
uint32_t g_frame = 0;
uint32_t g_input_cursor = 0; // Per-stage +0xd8, separate from replay +0x20c.
Thread* g_speed_task = nullptr;
Thread* g_display_task = nullptr;
bool g_fast_forward = false; // Replay +0x10.
uint32_t g_fps_cursor = 0;
uint8_t g_display_fps = 0; // Replay +208: last FPS byte read by A0x11, not the advanced pointer.
bool g_ready = false;
bool g_finished = false; // Explicit FFFF input terminator, native current-stage index -1.
bool g_end_menu_opened = false; // Replay +218 bit 2; also set by clear/death completion.
bool g_started = false;
bool g_saved = false; // Original replay object +0x218 bit 0.
// FPS manager +0x20/+0x28, independent of the replay object's lifetime.
double g_slow_frames = 0.0;
double g_slow_total = 0.0;

ThreadStatus replay_speed_step(void*) {
    // 462c30 -> 461db0, A0x23. Return 6 before the A queue's tail/render.
    if (stage_session() == nullptr || (stage_session_flags() & 4) != 0 ||
        g_mode != ReplayMode::Playback) return THREAD_CONTINUE;
    if ((input_state().held & 0x201u) == 0) {
        if (g_fast_forward)
            bgm_seek(static_cast<int32_t>(g_status.counter_014 - 8u) / 60.0);
        g_fast_forward = false;
        return THREAD_CONTINUE;
    }
    g_fast_forward = true;
    return (g_frame & 7u) != 0 ? THREAD_RESCAN : THREAD_CONTINUE;
}

ThreadStatus replay_draw_fps(void*) {
    // 462c50, B0x4d: draw the recording's sampled FPS inside the playfield.
    // Keep the text state inherited from preceding B tasks, as 419cb0 does.
    if(stage_session()==nullptr || (stage_session_flags()&4)!=0 ||
       g_mode!=ReplayMode::Playback)return THREAD_CONTINUE;
    const uint8_t fps = g_display_fps;
    text_set_color(fps<30?0xff5050ffu:fps<50?0xffa0a0ffu:0xffffffffu);
    const TextPos position{383*2.0f,450*2.0f,0};
    text_draw_fmt(text_manager(),&position,"%3d",unsigned(fps));
    text_set_color(0xffffffffu);
    return THREAD_CONTINUE;
}

void create_replay_tasks() {
    stage_replay_input_create();
    g_speed_task = thread_create(replay_speed_step);
    g_speed_task->flags &= ~2u;
    thread_set_priority(g_speed_task, 0x23);
    thread_enqueue_logic(g_speed_task);
    // 4615e0 creates this for Record and Playback; its callback gates mode=1.
    g_display_task=thread_create(replay_draw_fps);
    g_display_task->flags&=~2u;
    thread_set_priority(g_display_task,0x4d);
    thread_enqueue_render(g_display_task);
}

void enable_replay_tasks() {
    stage_replay_input_start();
    if (g_speed_task) g_speed_task->flags |= 2;
    if (g_display_task) g_display_task->flags |= 2;
}

int32_t status_int(const uint8_t* status, size_t offset) {
    int32_t value;
    std::memcpy(&value, status + offset, sizeof(value));
    return value;
}

// FUN_00417a60 copies the status and rebuilds its two timer representations.
void copy_status(uint8_t* dest, const uint8_t* source) {
    std::memcpy(dest, source, 0xc4);
    for (size_t offset : {size_t{0xc4}, size_t{0xd8}}) {
        const int32_t current = status_int(source, offset + 4);
        uint32_t flags = static_cast<uint32_t>(status_int(dest, offset + 0x10));
        if ((flags & 1) == 0) {
            const int32_t zero = 0;
            std::memcpy(dest + offset + 0xc, &zero, 4);
            flags |= 1;
            std::memcpy(dest + offset + 0x10, &flags, 4);
        }
        const uint32_t previous = static_cast<uint32_t>(current) - 1;
        const float value = static_cast<float>(current);
        std::memcpy(dest + offset, &previous, 4);
        std::memcpy(dest + offset + 4, &current, 4);
        std::memcpy(dest + offset + 8, &value, 4);
    }
    std::memcpy(dest + 0xec, source + 0xec, 0x10);
}

void capture_status(uint8_t* dest) {
    copy_status(dest, reinterpret_cast<const uint8_t*>(&g_status));
}

void apply_status(const uint8_t* source) {
    copy_status(reinterpret_cast<uint8_t*>(&g_status), source);
    session().stage = status_int(source, 0);
    session().player = status_int(source, 0x18);
    session().difficulty = static_cast<Difficulty>(status_int(source, 0x24));
    session().score = static_cast<uint32_t>(status_int(source, 0x20));
    app_context()->current_stage = static_cast<uint32_t>(session().stage);
    app_context()->start_stage = static_cast<uint32_t>(status_int(source, 4));
    app_context()->selected_player = session().player;
    app_context()->difficulty = static_cast<int32_t>(session().difficulty);
    g_player_character = session().player;
    g_player_shot_type = status_int(source, 0x1c);
}

int32_t card_count(const int32_t* ids) {
    int32_t count = 0;
    while (ids[count] >= 0) ++count;
    return count;
}

void capture_cards(int32_t* ids, int32_t* values, int32_t& selected) {
    const int32_t count = card_manager_card_count();
    const int32_t id_count = count < 255 ? count : 255;
    std::memset(ids, 0, 0x400); // 418c70 clears the ID list before walking the deck.
    for (int32_t i = 0; i < id_count; ++i) {
        const AbilityCard* card = card_manager_card_at(i);
        ids[i] = card->id;
    }
    ids[id_count] = -1;
    selected = card_manager_selected_id();
    for (int32_t i = 0; i < count; ++i)
        values[i] = card_manager_value(i);
    // The 408ba0 sentinel follows all the values and reaches selected at 256.
    if (count == 256) selected = -1;
    else values[count] = -1;
}

void apply_card_values(const int32_t* values, int32_t selected) {
    card_manager_select_id(selected);
    for (int32_t i = 0; i < card_manager_card_count(); ++i)
        card_manager_set_value(i, values[i]);
}

DecodedReplay decode(void* data) {
    const auto& header = *static_cast<const ReplayFileHeader*>(data);
    auto* compressed = static_cast<uint8_t*>(data) + 0x24;
    th_decrypt(compressed, header.compressed_size, 0x5c, 0xe1, 0x400,
               header.compressed_size);
    th_decrypt(compressed, header.compressed_size, 0x7d, 0x3a, 0x100,
               header.compressed_size);
    // 46282b requests exactly decoded_size from malloc. The USER blocks stay in
    // the file and provide no storage past the decoded allocation.
    DecodedReplay decoded{static_cast<uint8_t*>(std::malloc(header.decoded_size)), std::free};
    th_unlzss(compressed, header.compressed_size, decoded.get(), header.decoded_size);
    return decoded;
}

const char* replay_path(char* path, size_t capacity, const char* name) {
    char relative[300];
    std::snprintf(relative, sizeof(relative), "replay/%s", name);
    return storage_user_path(path, capacity, relative);
}

void append(std::vector<uint8_t>& data, const void* bytes, size_t size) {
    const auto* first = static_cast<const uint8_t*>(bytes);
    if (size != 0) data.insert(data.end(), first, first + size);
}

// Launcher THMOTION v2: 20 counts, packed movement entries, then a 24-byte footer.
uint32_t motion_checksum(const uint8_t* bytes, size_t size) {
    uint32_t result = 2166136261u;
    for (size_t i = 0; i < size; ++i) result = (result ^ bytes[i]) * 16777619u;
    return result;
}

bool load_motion(const uint8_t* file, size_t size) {
    if (size < 24 || std::memcmp(file + size - 24, "THMOTION", 8) != 0) return true;
    uint32_t footer[4];
    std::memcpy(footer, file + size - sizeof(footer), sizeof(footer));
    const uint32_t length = footer[2];
    uint32_t counts[20];
    if (footer[0] != 18 || footer[1] != 2 || length < sizeof(counts) ||
        length > size - 24 || length > sizeof(counts) + 600000 * sizeof(ReplayMotion)) return false;
    const uint8_t* cursor = file + size - 24 - length;
    if (motion_checksum(cursor, length) != footer[3]) return false;
    std::memcpy(counts, cursor, sizeof(counts));
    cursor += sizeof(counts);
    size_t remaining = length - sizeof(counts);
    for (size_t stage = 0; stage < 20; ++stage) {
        const auto count = counts[stage];
        if (!count) continue;
        if (stage == 0 || stage >= 8 || count > remaining / sizeof(ReplayMotion)) return false;
        auto& entries = g_stages[stage].motion;
        entries.resize(count);
        const size_t bytes = count * sizeof(ReplayMotion);
        std::memcpy(entries.data(), cursor, bytes);
        for (size_t i = 0; i < count; ++i) {
            const auto& entry = entries[i];
            if ((i && entry.tick <= entries[i-1].tick) ||
                !(std::abs(entry.x) <= 10000000 && std::abs(entry.y) <= 10000000)) return false;
        }
        cursor += bytes;
        remaining -= bytes;
    }
    return remaining == 0;
}

#if TH18_THPRAC
ReplayPractice current_practice;

ReplayPractice read_practice_block(const void* file, size_t size, const ReplayInfo& info) {
    const auto* bytes = static_cast<const uint8_t*>(file);
    size_t offset = static_cast<const ReplayFileHeader*>(file)->user_offset;
    while (offset <= size && size - offset >= 12 && std::memcmp(bytes + offset, "USER", 4) == 0) {
        uint32_t length;
        std::memcpy(&length, bytes + offset + 4, sizeof(length));
        if (length < 12 || length > size - offset) break;
        if (std::memcmp(bytes + offset + 8, "PRAC", 4) == 0) {
            std::string_view json(reinterpret_cast<const char*>(bytes + offset + 12), length - 12);
            return read_prac_param(json.substr(0, json.find(char(0))), info.player, info.difficulty);
        }
        offset += length;
    }
    return {};
}

void select_practice(const ReplayPractice& practice) {
    current_practice = practice;
    current_practice.border_xy = practice.border_xy.value_or(practice_enabled());
    if (practice.run) practice_restore(*practice.run);
    else practice_clear();
}
#endif

void append_motion(std::vector<uint8_t>& file) {
    uint32_t counts[20]{};
    size_t total = 0;
    for (int i = 1; i <= 7; ++i) {
        counts[i] = static_cast<uint32_t>(g_stages[i].motion.size());
        total += counts[i];
    }
    if (!total) return;
    const size_t start = file.size();
    append(file, counts, sizeof(counts));
    for (const auto& stage : g_stages)
        append(file, stage.motion.data(), stage.motion.size() * sizeof(ReplayMotion));
    const auto length = static_cast<uint32_t>(file.size() - start);
    const uint32_t footer[] = {18, 2, length, motion_checksum(file.data() + start, length)};
    append(file, "THMOTION", 8);
    append(file, footer, sizeof(footer));
}

void append_user(std::vector<uint8_t>& file, uint32_t kind, const char* text) {
    const uint32_t length = static_cast<uint32_t>((12 + std::strlen(text) + 1 + 3) & ~3u);
    const size_t start = file.size();
    file.resize(start + length);
    const uint32_t fields[3] = {0x52455355, length, kind};
    std::memcpy(file.data() + start, fields, sizeof(fields));
    std::memcpy(file.data() + start + 12, text, std::strlen(text) + 1);
}

} // namespace

void replay_decode_entry(ReplayEntry& entry, void* file, size_t size) {
    const auto data = decode(file);
    std::memcpy(&entry.info, data.get(), sizeof(entry.info));
#if TH18_THPRAC
    entry.practice = read_practice_block(file, size, entry.info);
#endif
    const uint8_t* cursor = data.get() + 0xc8;
    for (uint32_t i = 0; i < entry.info.stage_count; ++i) {
        ReplayStageHeader header;
        std::memcpy(&header, cursor, sizeof(header));
        entry.stage_present[header.stage] = true;
        entry.stage_headers[header.stage] = header;
        entry.stage_scores[header.stage] = static_cast<uint32_t>(status_int(header.initial_status, 0x20));
        entry.stage_continues[header.stage] = status_int(header.initial_status, 0x28);
        cursor += 0x126c + header.data_size;
    }
    // 004683cc: the row shows the next stage's opening score, or the run total.
    for (int stage = 1; stage < 8; ++stage) {
        if (stage < 6 && entry.stage_present[stage + 1]) {
            entry.stage_scores[stage] = entry.stage_scores[stage + 1];
            entry.stage_continues[stage] = entry.stage_continues[stage + 1];
        } else {
            entry.stage_scores[stage] = entry.info.score;
            entry.stage_continues[stage] = entry.info.continues;
        }
    }
}

namespace {
void add_entry(std::vector<ReplayEntry>& entries, int32_t slot, const char* filename) {
    char path[600];
    size_t size;
    void* file = file_read(replay_path(path, sizeof(path), filename), &size, true);
    if(file==nullptr)return; // 461cf0: an external mode-2 owner can fail its actual read.
    ReplayEntry entry;
    entry.slot = slot;
    entry.filename = filename;
    replay_decode_entry(entry, file, size);
    std::free(file);
    entries.push_back(std::move(entry));
}
} // namespace

std::vector<ReplayEntry> replay_list(bool include_user) {
    std::vector<ReplayEntry> entries;
    char filename[32];
    char path[600];
    for (int32_t slot = 0; slot < 25; ++slot) {
        storage_replay_name(filename, sizeof(filename), slot);
        if (file_exists(replay_path(path, sizeof(path), filename)))
            add_entry(entries, slot, filename);
    }
    if (!include_user) return entries;
#ifdef TH18_SDL
    std::vector<std::string> names;
    SDL_EnumerateDirectory(storage_user_path(path,sizeof(path),"replay"),
        [](void* context,const char*,const char* filename) {
            auto& names=*static_cast<std::vector<std::string>*>(context);
            const size_t length=std::strlen(filename);
            // FindFirstFile's th18_ud????.rpy: DOS '?' may consume zero
            // characters at the dot. Keep the original fifty user slots.
            if(length>=11 && SDL_strncasecmp(filename,"th18_ud",7)==0 &&
               SDL_strcasecmp(filename+length-4,".rpy")==0) {
                const std::string suffix(filename+7,length-11);
                if(suffix.find('.')==std::string::npos && SDL_utf8strlen(suffix.c_str())<=4)
                    names.emplace_back(filename);
            }
            return names.size()==50?SDL_ENUM_SUCCESS:SDL_ENUM_CONTINUE;
        },&names);
    int32_t slot=25;
    for(const auto& filename:names)add_entry(entries,slot++,filename.c_str());
#else
    WIN32_FIND_DATAA found;
    HANDLE search = FindFirstFileA(replay_path(path, sizeof(path), "th18_ud????.rpy"), &found);
    if (search != INVALID_HANDLE_VALUE) {
        int32_t slot = 25;
        do {
            add_entry(entries, slot++, found.cFileName);
        } while (slot < 75 && FindNextFileA(search, &found));
        FindClose(search);
    }
#endif
    return entries;
}

void replay_reload_slot(std::vector<ReplayEntry>& entries, int32_t slot) {
    for (auto entry = entries.begin(); entry != entries.end(); ++entry) {
        if (entry->slot == slot) {
            entries.erase(entry);
            break;
        }
    }
    char filename[32];
    storage_replay_name(filename, sizeof(filename), slot);
    add_entry(entries, slot, filename);
}

void replay_release_tasks() {
    stage_replay_input_destroy();
    if (g_speed_task != nullptr) thread_remove(g_speed_task);
    g_speed_task = nullptr;
    if(g_display_task!=nullptr)thread_remove(g_display_task);
    g_display_task=nullptr;
    g_fast_forward = false;
    g_ready = g_started = false;
    g_owner_present=false;
}

void replay_suspend_stage_tasks() {
    // 4435de..4435f9 preserve the input task and its old-stage cursor.
    g_speed_task->flags &= ~2u;
    g_display_task->flags &= ~2u;
}

void replay_close() {
    replay_release_tasks();
#if TH18_THPRAC
    current_practice = {};
#endif
    for (auto& stage : g_stages) stage = ReplayStage{};
    g_decoded.reset();
    g_info = ReplayInfo{};
    g_stage = g_prepared_stage = 0;
    g_frame = g_input_cursor = g_fps_cursor = 0;
    g_display_fps = 0;
    g_ready = g_finished = g_started = false;
    g_end_menu_opened = false;
    g_saved = false;
    g_mode = ReplayMode::None;
    g_preview_info={};
    for(auto& header:g_preview_headers)header={};
    std::memset(g_preview_present,0,sizeof(g_preview_present));
    g_selected_file.clear();g_selected_from_dat=false;
}

bool replay_load(const char* name, bool from_dat) {
    char path[600];
    size_t size;
    void* file = from_dat ? dat_read(name, &size)
                         : file_read(replay_path(path, sizeof(path), name), &size, true);
    if (!from_dat && file == nullptr) return false;
    const auto data = decode(file);
    replay_close();
    g_selected_file=name;g_selected_from_dat=from_dat;
    std::memcpy(&g_preview_info, data.get(), sizeof(g_preview_info));
#if TH18_THPRAC
    select_practice(read_practice_block(file, size, g_preview_info));
#endif
    std::free(file);
    const uint8_t* cursor = data.get() + 0xc8;
    int32_t first_stage=0;
    for (uint32_t i = 0; i < g_preview_info.stage_count; ++i) {
        ReplayStageHeader header;
        std::memcpy(&header, cursor, sizeof(header));
        g_preview_headers[header.stage]=header;
        g_preview_present[header.stage]=true;
        if(i==0)first_stage=header.stage;
        cursor += 0x126c + header.data_size;
    }
    g_mode = ReplayMode::Playback;
    auto* app = app_context();
    app->selected_player = g_preview_info.player;
    app->difficulty = g_preview_info.difficulty;
    app->start_stage = static_cast<uint32_t>(first_stage);
    session().mode = GameMode::Replay;
    session().player = g_preview_info.player;
    session().difficulty = static_cast<Difficulty>(g_preview_info.difficulty);
    session().stage = first_stage;
    return true;
}

void replay_select(const ReplayEntry& entry,int32_t stage) {
    // 467fbd..468025 consumes the existing mode-2 row; only 462680 in the
    // loading worker rereads the selected file for the live Playback owner.
    replay_close();g_mode=ReplayMode::Playback;
    g_selected_file=entry.filename;g_selected_from_dat=false;g_preview_info=entry.info;
#if TH18_THPRAC
    select_practice(entry.practice);
#endif
    for(int i=0;i<8;++i) {
        g_preview_headers[i]=entry.stage_headers[i];
        g_preview_present[i]=entry.stage_present[i];
    }
    auto* app=app_context();app->selected_player=entry.info.player;
    app->difficulty=entry.info.difficulty;app->start_stage=stage;
    session().mode=GameMode::Replay;session().player=entry.info.player;
    session().difficulty=static_cast<Difficulty>(entry.info.difficulty);session().stage=stage;
}

void replay_enter_selected_stage(int stage) {
    // 467f94..468025 publishes the menu selection before the session loads.
    auto* app = app_context();
    const ReplayInfo& info = replay_info();
    session().stage = stage;
    app->start_stage = app->current_stage = stage;
    g_status.current_stage = g_status.start_stage = stage;
    g_status.player = info.player;
    g_status.shot = info.shot;
    g_status.difficulty = info.difficulty;
    app->selected_spell = (info.mode_flags & 2) ? info.spell_id : -1;
    g_status.spell_id = app->selected_spell;
    // Case B retires an active stage before creating the same parameter-1
    // replay session as title case D.
    app->next_state = app->state == 7 ? 0xb : 0xd;
}

void replay_begin_record(const ConfigBlob& config) {
    replay_close();
#if TH18_THPRAC
    current_practice.border_xy = practice_enabled();
    if (const auto* settings = practice_settings()) current_practice.run = *settings;
#endif
    g_mode = ReplayMode::Record;
    // 4615e0(Record) initializes +20c to -1; 462d20 resets it only after
    // the stage-card observation/capture, before the first recorded frame.
    g_frame = 0xffffffffu;
    g_info.config = config;
    g_info.player = g_status.player;
    g_info.shot = g_status.shot;
    g_info.difficulty = g_status.difficulty;
    g_info.mode_flags = session().mode == GameMode::SpellPractice ? 2 :
                        session().mode == GameMode::Practice ? 1 : 0;
    g_info.spell_id = g_status.spell_id;
    g_info.continues = g_status.continues; // 4615e0 snapshots this once, including an Extra retry.
}

ReplayMode replay_mode() { return g_mode; }

bool replay_uses_thprac_border_xy() {
#if TH18_THPRAC
    return current_practice.border_xy.value_or(false);
#else
    return false;
#endif
}
bool replay_stage_ready() { return g_ready; }
const ReplayInfo& replay_info() { return g_mode==ReplayMode::Playback && !g_owner_present?g_preview_info:g_info; }
bool replay_has_stage(int32_t stage) { return g_mode==ReplayMode::Playback && !g_owner_present?g_preview_present[stage]:g_stages[stage].present; }
const ReplayStageHeader& replay_stage_header(int32_t stage) { return g_mode==ReplayMode::Playback && !g_owner_present?g_preview_headers[stage]:g_stages[stage].header; }

bool replay_begin_stage(int32_t stage_index,bool new_run) {
    if(new_run) {
        g_owner_present=true;g_stage=0;g_ready=false;g_finished=false;
        g_started=false;g_frame=g_mode==ReplayMode::Record?0xffffffffu:0;
        g_input_cursor=g_fps_cursor=0;g_display_fps=0;
        g_fast_forward=false;g_saved=false;
        g_end_menu_opened=false;
        if(g_mode==ReplayMode::Playback) {
            // 442b41 -> 4615e0(1) -> 462680: read the selected file again in
            // the loading worker. Menu mode-2 data is only a preview.
            for(auto& stage:g_stages)stage=ReplayStage{};
            g_decoded.reset();g_info={};
            char path[600];size_t size;
            void* file=g_selected_from_dat?dat_read(g_selected_file.c_str(),&size):
                file_read(replay_path(path,sizeof(path),g_selected_file.c_str()),&size,true);
            if(!g_selected_from_dat && file==nullptr) {
                replay_release_tasks();
                return false;
            }
            if (!load_motion(static_cast<const uint8_t*>(file), size)) {
                std::free(file);
                replay_release_tasks();
                return false;
            }
            g_decoded=decode(file);std::free(file);
            std::memcpy(&g_info,g_decoded.get(),sizeof(g_info));
            const uint8_t* cursor=g_decoded.get()+0xc8;
            for(uint32_t i=0;i<g_info.stage_count;++i) {
                ReplayStageHeader header;
                std::memcpy(&header,cursor,sizeof(header));
                auto& stage=g_stages[header.stage];
                stage.header=header;stage.present=true;
                stage.frames.resize(header.frame_count);
                std::memcpy(stage.frames.data(),cursor+0x126c,header.frame_count*sizeof(ReplayFrame));
                const uint8_t* fps=cursor+0x126c+header.frame_count*sizeof(ReplayFrame);
                stage.fps_offset=static_cast<size_t>(fps-g_decoded.get());
                cursor+=0x126c+header.data_size;
            }
        }
        // 442ad9 -> 4615e0: a new Replay owner creates A11/A23/B4d disabled;
        // transfers retain the existing tasks and the old A11 enable state.
        create_replay_tasks();
    }
    // 442f1a..442f2f prepares only the next stage's cursors. The retained
    // A11 still consumes the previous stage until 462d20 reaches +214.
    g_prepared_stage=stage_index;
    auto& stage = g_stages[stage_index];
    if (g_mode == ReplayMode::Record) {
        stage = ReplayStage{};
        stage.present = true;
        stage.header.stage = static_cast<uint16_t>(stage_index);
        stage.header.seed = rng().state;
        stage.header.flags = app_context()->game_flag & 1;
        if (new_run) {
            // 4617a6 initializes this header before the first 462d20.
            capture_status(stage.header.initial_status);
            for (uint32_t i = 0; i < 20; ++i)
                stage.header.spell_times[i] = i * 0xdeaddeadU;
        }
    } else if (g_mode == ReplayMode::Playback) {
        rng().state = stage.header.seed;
        // 004615e0 restores status on first load; the 004424e0 continuation
        // branch preserves the previous shop result until late 00462ea0.
        if (!g_started) apply_status(stage.header.initial_status);
    }
    rng().counter = 0;
    if (g_started) card_rng().state = stage.header.seed;
    g_started = true;
    return true;
}

const int32_t* replay_stage_cards() { return g_stages[g_stage].header.initial_cards; }
int32_t replay_stage_card_count() { return card_count(replay_stage_cards()); }

void replay_prepare_stage_cards() {
    compare_checkpoint(StageCards);
    enable_replay_tasks(); // 462d4b, before input reset or card callbacks.
    input_battle_reset();
    g_stage=g_prepared_stage; // 462da2 (Record) / 462df5 (Playback).
    g_ready = false;
    g_input_cursor=g_fps_cursor=0;g_finished=false;
    auto& header = g_stages[g_stage].header;
    if (g_mode == ReplayMode::Record) {
        capture_cards(header.initial_cards, header.initial_values, header.initial_selected);
    } else if (g_mode == ReplayMode::Playback) {
        // 462e04..462e6e: both initial load and stage transfer replace the
        // complete deck here, preserving 407da0(0)'s acquisition history.
        card_manager_clear_cards();
        for (int32_t i = 0; i < 256 && header.initial_cards[i] >= 0; ++i)
            card_manager_acquire(static_cast<CardId>(header.initial_cards[i]), CardAdd_NoImmediate);
        apply_card_values(header.initial_values, header.initial_selected);
    }
    // 462dc7 / 462e7e reset +20c after the card checkpoint, including
    // continuation into the next stage. Its entry still observes the old frame.
    g_frame = 0;
    // Record A0x11 can write while the GUI/STD transfer runs. Playback's
    // per-stage cursor stays at -1 until 462ea0 restores its starting state.
    g_ready = g_mode == ReplayMode::Record;
}

void replay_start_stage() {
    compare_checkpoint(StageStart);
    enable_replay_tasks();
    input_battle_reset(); // 462eea: before replay position/options callbacks.
    auto& header = g_stages[g_stage].header;
    if (g_mode == ReplayMode::Record) {
        // 462f02 -> 463180 discards the provisional input blocks, then
        // 4630e0 starts the actual stage recording at frame zero.
        g_stages[g_stage].frames.clear();
        g_stages[g_stage].fps.clear();
        capture_status(header.initial_status);
        header.x_sub = g_player->x_sub;
        header.y_sub = g_player->y_sub;
        header.focus = g_player->focus_mode;
    } else if (g_mode == ReplayMode::Playback) {
        g_player->x_sub = header.x_sub;
        g_player->y_sub = header.y_sub;
        g_player->x = static_cast<float>(header.x_sub) / 128.0f;
        g_player->y = static_cast<float>(header.y_sub) / 128.0f;
        player_reset(g_player); // 462fca: retained options snap to the restored position.
        g_player->focus_mode = header.focus;
        for (auto& point : g_player->trail) {
            point[0] = header.x_sub;
            point[1] = header.y_sub;
        }
        player_refresh_power_options();
        apply_status(header.initial_status); // 46302f refreshes before 463040 restores status.
        g_end_menu_opened=false; // 463045: Playback start clears bit 2 after restoring status.
    }
#if TH18_THPRAC
    if (g_stage == 1 || g_stage == 7) {
        if (g_mode == ReplayMode::Record) {
            current_practice.hidden_koishi = stage::g_enemy_manager->contact_disabled && !card_manager_owned(Koishi);
        } else if (g_mode == ReplayMode::Playback && current_practice.hidden_koishi) {
            stage::g_enemy_manager->contact_disabled = 1;
        }
    }
#endif
    auto& motion_stage = g_stages[g_stage];
    motion_stage.motion_cursor = motion_stage.motion_tick = 0;
    if (g_mode == ReplayMode::Record) motion_stage.motion.clear();
    g_frame = g_input_cursor = g_fps_cursor = 0;
    g_ready = true;
}

void replay_player_motion(int32_t& dx, int32_t& dy, bool touched) {
    if (!g_stage || !g_ready) return;
    auto& stage = g_stages[g_stage];
    const uint32_t tick = stage.motion_tick++;
    if (g_mode == ReplayMode::Record && touched) {
        stage.motion.push_back({tick, dx / 128.0f, dy / 128.0f});
    } else if (g_mode == ReplayMode::Playback && stage.motion_cursor < stage.motion.size()) {
        const auto& entry = stage.motion[stage.motion_cursor];
        if (entry.tick == tick) {
            dx = static_cast<int32_t>(entry.x * 128.0f);
            dy = static_cast<int32_t>(entry.y * 128.0f);
            ++stage.motion_cursor;
        }
    }
}

bool replay_next_input(uint32_t& held) {
    if (!g_ready) return false;
    if (g_finished) {
        ++g_frame; // 462bf9: +214 is -1; no per-stage input/FPS advance.
        return false;
    }
    input_battle_latch_previous(); // 462abe precedes the frame count and FFFF checks.
    auto& stage = g_stages[g_stage];
    if (g_input_cursor >= stage.frames.size()) {
        ++g_input_cursor;
        ++g_frame;
        return false;
    }
    const ReplayFrame& input = stage.frames[g_input_cursor];
    if (input.held == 0xffff && input.pressed == 0xffff && input.released == 0xffff) {
        g_finished = true;
        return false;
    }
    // 462b87 reads before advancing the FPS pointer on frame 0,30,....
    // This reads the next header byte, or native heap memory after the last
    // stage, once the stage's FPS bytes have been consumed.
    const uintptr_t sample = reinterpret_cast<uintptr_t>(g_decoded.get()) +
        stage.fps_offset + g_fps_cursor;
    g_display_fps = *reinterpret_cast<const volatile uint8_t*>(sample);
    if (g_frame % 30 == 0) ++g_fps_cursor;
    ++g_input_cursor;
    ++g_frame;
    held = input.held;
    return true;
}

void replay_record_input(float fps, bool shop_active) {
    input_battle_update(input_state().held & 0xffffu);
    const InputState& battle = input_battle_state();
    // 46296b: 42abc0 has already used the physical held bits for edges.
    // The synthesized focus remains in held when the next frame copies prev.
    if ((storage_config().data[0x51] & 2) != 0 && (battle.held & ACTION_SHOT) != 0 &&
        static_cast<uint32_t>(battle.extra[0]) >= 10)
        input_battle_set_held(battle.held | ACTION_SLOW);
    if (static_cast<int32_t>(g_frame) < 0 || shop_active) return;
    auto& stage = g_stages[g_stage];
    if (g_frame % 30 == 0) {
        const float rounded = fps + 0.5f;
        // Toward zero: the plain float-to-integer cast truncates on every target.
        stage.fps.push_back(rounded >= 256.0f ? 255 : static_cast<uint8_t>(rounded));
    }
    stage.frames.push_back({static_cast<uint16_t>(battle.held),
                            static_cast<uint16_t>(battle.pressed),
                            static_cast<uint16_t>(battle.released)});
    ++g_frame;
}

bool replay_finished() { return g_finished; }
bool replay_end_menu_opened() { return g_end_menu_opened; }
void replay_mark_end_menu_opened() { g_end_menu_opened=true; }
bool replay_shop_result() {
    // 00417880 clears battle input through 00418ce0 before saving/restoring cards.
    input_battle_reset();
    compare_checkpoint(ShopResult); // Native result branch at 4178d4, not the destructor entry.
    const int32_t stage = g_status.current_stage;
    auto& header = g_stages[stage].header;
    if (g_mode == ReplayMode::Record) {
        capture_cards(header.shop_cards, header.shop_values, header.shop_selected);
        capture_status(header.shop_status);
    } else {
        if (status_int(header.shop_status, 0) != stage) return false;
        card_manager_clear_cards();
        for (int32_t i = 0; i < 256 && header.shop_cards[i] >= 0; ++i)
            card_manager_acquire(static_cast<CardId>(header.shop_cards[i]),
                                 CardAdd_NoImmediate | CardAdd_CheckEquip);
        apply_card_values(header.shop_values, header.shop_selected);
        apply_status(header.shop_status);
    }
    return true;
}

uint32_t replay_spell_time(int32_t index, uint32_t value) {
    auto& stored = g_stages[g_stage].header.spell_times[index];
    if (g_mode == ReplayMode::Record) stored = value;
    return g_mode == ReplayMode::Playback ? stored : value;
}

uint32_t replay_compare_frame() { return g_owner_present?g_frame:0; }

void replay_reset_slow_rate() {
    // 44313a: every stage load, including retained-replay stage transfers.
    g_slow_frames = g_slow_total = 0.0;
}

void replay_sample_slow_rate(float fps) {
    // 472926: sampled after Present, once per completed FPS window. Shop,
    // playback and result sequences have no additional exclusion here.
    if (stage_session() == nullptr || (stage_session_flags() & 0x14) != 0) return;
    g_slow_total += 60.0;
    g_slow_frames += fps > 57.0f ? 60.0 : static_cast<double>(fps);
}

float replay_current_slow_rate() {
    // 457932 / 4620bc: divide doubles, narrow before the single-precision
    // multiply/subtract. Zero samples retain the original 0/0 result.
    const float ratio = static_cast<float>(g_slow_frames / g_slow_total);
    const float percent = ratio * 100.0f;
    return 100.0f - percent;
}

void replay_finish_run(bool cleared) {
    g_info.date = static_cast<int64_t>(std::time(nullptr));
    g_info.last_stage = cleared ? 8 : g_status.current_stage;
}

const ReplayInfo& replay_ingame_save_preview() {
    std::memcpy(g_info.name, "        ", sizeof(g_info.name)); // 457fd0
    return g_info;
}

void replay_save(int32_t slot, const char* name, bool partial) {
    std::memset(g_info.name, ' ', 8);
    const size_t name_size = std::strlen(name);
    std::memcpy(g_info.name, name, name_size < 8 ? name_size : 8);
    g_info.name[8] = '\0';
    if (!g_saved && partial)
        g_stages[g_stage].frames.push_back({0xffff, 0xffff, 0xffff});
    g_info.score = g_status.score;
    // 4620bc computes this for every actual save, including repeated saves.
    g_info.slow_rate = replay_current_slow_rate();
    g_info.stage_count = 0;
    for (const auto& stage : g_stages)
        if (stage.present) ++g_info.stage_count;
    std::vector<uint8_t> decoded;
    append(decoded, &g_info, sizeof(g_info));
    int32_t first_stage = 0;
    int32_t last_stage = 0;
    for (int32_t i = 1; i < 8; ++i) {
        auto& stage = g_stages[i];
        if (!stage.present) continue;
        if (first_stage == 0) first_stage = i;
        last_stage = i;
        if (!g_saved) {
            stage.header.frame_count = static_cast<uint32_t>(stage.frames.size());
            stage.header.data_size = static_cast<uint32_t>(stage.frames.size() * 6 + stage.fps.size());
        }
        append(decoded, &stage.header, sizeof(stage.header));
        append(decoded, stage.frames.data(), stage.frames.size() * sizeof(ReplayFrame));
        append(decoded, stage.fps.data(), stage.fps.size());
    }
    std::vector<uint8_t> compressed(decoded.size() * 2 + 3);
    const uint32_t size = static_cast<uint32_t>(th_lzss(decoded.data(), decoded.size(), compressed.data()));
    compressed.resize(size);
    th_encrypt(compressed.data(), size, 0x7d, 0x3a, 0x100, size);
    th_encrypt(compressed.data(), size, 0x5c, 0xe1, 0x400, size);
    ReplayFileHeader header{};
    header.magic = 0x72383174;
    header.version = 6;
    header.user_offset = size + 0x24;
    header.flags = 0x100;
    header.compressed_size = size;
    header.decoded_size = static_cast<uint32_t>(decoded.size());
    std::vector<uint8_t> file;
    append(file, &header, sizeof(header));
    append(file, compressed.data(), compressed.size());

    const char* players[] = {"Reimu ", "Marisa", "Sakuya", "Sanae "};
    const char* difficulties[] = {"Easy   ", "Normal ", "Hard   ", "Lunatic", "Extra  "};
    const std::tm local = record_local_time(g_info.date);
    char stage_text[64];
    if (g_info.last_stage >= 8)
        std::snprintf(stage_text, sizeof(stage_text), "%s", first_stage == 7 ? "Extra Stage Clear" : "Stage All Clear");
    else if (first_stage == 7)
        std::snprintf(stage_text, sizeof(stage_text), "Extra Stage");
    else if (first_stage == last_stage)
        std::snprintf(stage_text, sizeof(stage_text), "Stage %d", first_stage);
    else
        std::snprintf(stage_text, sizeof(stage_text), "Stage %d \x81\x60 %d", first_stage, last_stage);
    char text[512];
    std::snprintf(text, sizeof(text),
        "\x93\x8c\x95\xfb\x93\xf8\x97\xb4\x93\xb4 "
        "\x83\x8a\x83\x76\x83\x8c\x83\x43\x83\x74\x83\x40\x83\x43\x83\x8b\x8f\xee\x95\xf1\r\n"
        "Version 1.00a\r\nName %s\r\nDate %02d/%02d/%02d %02d:%02d\r\n"
        "Chara %s\r\nRank %s\r\n%s\r\nScore %d\r\nSlow Rate %2.2f\r\n",
        g_info.name, local.tm_year % 100, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min,
        players[g_info.player + g_info.shot], difficulties[g_info.difficulty], stage_text,
        static_cast<int32_t>(g_info.score), g_info.slow_rate);
    append_user(file, 0, text);
    append_user(file, 1, "\x83\x52\x83\x81\x83\x93\x83\x67\x82\xf0\x8f\x91\x82\xaf\x82\xdc\x82\xb7");
#if TH18_THPRAC
    if (replay_uses_thprac_border_xy() || current_practice.run || current_practice.hidden_koishi) {
        const auto json = write_prac_param(current_practice);
        append_user(file, 0x43415250, json.c_str());
    }
#endif
    append_motion(file);
    char filename[32];
    char path[600];
    storage_replay_name(filename, sizeof(filename), slot);
    file_write(replay_path(path, sizeof(path), filename), file.data(), file.size());
    g_saved = true;
}
