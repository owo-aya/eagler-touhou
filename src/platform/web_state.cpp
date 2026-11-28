#include <emscripten.h>
#include <cstdio>
#include "core/app.h"
#include "core/frame.h"
#include "core/input.h"
#include "platform/audio.h"
#include "practice/practice.h"
#include "stage/enemy.h"
#include "player/bomb.h"
#include "player/player.h"
#include "presentation/title.h"
#include "replay/replay.h"
#include "stage/session.h"
#include "stage/stage.h"

// The host reads between SDL frames. During loading the worker still owns the player.
extern "C" EMSCRIPTEN_KEEPALIVE const char* th18_host_state() {
    static char state[640];
    uint32_t menu, substate;
    title_compare_state(menu, substate);
    const bool battle = stage_session() && stage_session_started() && g_player;
    const bool paused = battle && (stage_session_flags() & 0x10u);
    unsigned shots = 0;
    if (battle) {
        for (int i = 0; i < player_bullet_count(); ++i) {
            if (player_bullet_at(i)->flags & 1u) ++shots;
        }
    }
    const auto audio = audio_output_state();
    const PracticeSettings* practice = practice_settings();
    std::snprintf(state, sizeof(state),
        "{\"frame\":%u,\"app\":%u,\"menu\":%d,\"sub\":%d,\"stage\":%u,"
        "\"world\":%u,\"paused\":%s,\"playerState\":%d,\"x\":%.3f,\"y\":%.3f,"
        "\"held\":%u,\"shots\":%u,\"bombs\":%u,\"bombActive\":%s,"
        "\"music\":%s,\"signalFrames\":%.0f,\"musicCursor\":%u,"
        "\"practiceStage\":%d,\"practiceSection\":%d,\"difficulty\":%d,\"character\":%d,"
        "\"life\":%d,\"lifeFragments\":%d,\"bombFragments\":%d,\"power\":%d,\"funds\":%d,\"scoreDiv10\":%u,"
        "\"boss\":%s}",
        frame_count(), app_context()->state, int(menu), int(substate),
        battle ? g_status.current_stage : 0u, battle ? replay_compare_frame() : 0u,
        paused ? "true" : "false", battle ? g_player->state : -1,
        battle ? g_player->x : 0.0, battle ? g_player->y : 0.0,
        input_state().held, shots, battle ? uint32_t(g_status.unk_07c) : 0u,
        battle && bomb_active() ? "true" : "false", audio.music_playing ? "true" : "false",
        double(audio.signal_frames), audio.music_cursor, practice ? practice->stage : 0,
        practice ? practice->section : 0, battle ? g_status.difficulty : 0, battle ? g_status.player : 0,
        battle ? g_status.lives : 0, battle ? g_status.unk_070 : 0, battle ? g_status.unk_080 : 0,
        battle ? g_status.power : 0, battle ? g_status.money : 0, battle ? g_status.score : 0,
        battle && stage::g_enemy_manager && stage::g_enemy_manager->boss_id[0] > 0 ? "true" : "false");
    return state;
}
