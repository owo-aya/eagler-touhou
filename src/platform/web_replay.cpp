#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <emscripten.h>
#include "core/app.h"
#include "player/player.h"
#include "presentation/title.h"
#include "replay/replay.h"
#include "stage/session.h"

namespace {
unsigned selected_stage, selected_frames;
}

extern "C" {
EMSCRIPTEN_KEEPALIVE void* eagler_replay_allocate(size_t size) { return std::malloc(size); }
EMSCRIPTEN_KEEPALIVE void eagler_replay_free(void* data) { std::free(data); }

EMSCRIPTEN_KEEPALIVE const char* eagler_replay_inspect(void* data, unsigned size, const char*) {
    if (size < sizeof(ReplayFileHeader)) return nullptr;
    const auto& header = *static_cast<ReplayFileHeader*>(data);
    if (header.compressed_size > size - sizeof(ReplayFileHeader) || header.decoded_size < sizeof(ReplayInfo)) return nullptr;
    ReplayEntry entry;
    replay_decode_entry(entry, data, size);
    const ReplayInfo& info = entry.info;
    static std::string description;
    description = "{\"nameBytes\":[";
    for (size_t i=0; i<8 && info.name[i]; ++i) {
        if (i) description += ',';
        description += std::to_string(static_cast<unsigned char>(info.name[i]));
    }
    description += "],\"timestamp\":" + std::to_string(info.date)
        + ",\"character\":" + std::to_string(info.player) + ",\"shot\":" + std::to_string(info.shot)
        + ",\"difficulty\":" + std::to_string(info.difficulty) + ",\"score\":" + std::to_string(uint64_t(info.score)*10)
        + ",\"slowdown\":" + std::to_string(info.slow_rate) + ",\"lastStage\":" + std::to_string(info.last_stage)
        + ",\"stages\":[";
    bool first=true;
    for (int id=1; id<=7; ++id) {
        if (!entry.stage_present[id]) continue;
        if (!first) description += ',';
        first=false;
        description += "{\"id\":" + std::to_string(id) + ",\"score\":" + std::to_string(uint64_t(entry.stage_scores[id])*10)
            + ",\"frames\":" + std::to_string(entry.stage_headers[id].frame_count) + "}";
    }
    description += "]}";
    return description.c_str();
}

EMSCRIPTEN_KEEPALIVE bool eagler_replay_ready() {
    const auto* app=app_context();
    return !app_worker_busy() && ((app->state==4 && app->title_menu && !title_compare_loading())
        || (app->state==7 && stage_session_started()));
}

EMSCRIPTEN_KEEPALIVE int eagler_replay_open(const char* path, int stage) {
    const char* name=std::strrchr(path,'/');
    if (!name || stage<1 || stage>7 || !replay_load(name+1,false) || !replay_has_stage(stage)) return 0;
    app_context()->demo_playback=false;
    selected_stage=stage;
    selected_frames=replay_stage_header(stage).frame_count;
    replay_enter_selected_stage(stage);
    return 1;
}

EMSCRIPTEN_KEEPALIVE bool eagler_replay_preparing() {
    return !stage_session_started() || !replay_stage_ready() || app_context()->state!=7;
}

EMSCRIPTEN_KEEPALIVE const uint32_t* eagler_replay_state() {
    const bool preparing=eagler_replay_preparing();
    const bool ended=replay_end_menu_opened() || (!preparing && g_status.current_stage!=selected_stage);
    const auto frame=preparing && !ended ? 0 : replay_compare_frame();
    static uint32_t state[5];
    state[0]=frame; state[1]=ended ? frame : std::max(frame,selected_frames); state[2]=ended;
    state[3]=state[4]=selected_stage;
    return state;
}
}
