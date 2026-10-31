#include "dev/compare.h"
#include "../../../../toolchains/re/compare_fields.h"
#include <windows.h>
#include <shellapi.h>
#include <cstring>
#include "core/app.h"
#include "core/input.h"
#include "core/rng.h"
#include "player/player.h"
#include "cards/card_manager.h"
#include "stage/session.h"
#include "presentation/title.h"
#include "replay/replay.h"

namespace {
bool enabled, started, quitting;
uint32_t tick, input;
HANDLE ready, resume, controller, mapping;
CompareChannel* channel;
uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, 4);
    return bits;
}
void publish(ComparePhase phase) {
    if (quitting) return;
    bool initialized;
    do {
    Snapshot& out = channel->current;
    out = {};
    out.tick = tick + (phase != FrameEnd && phase != MenuReady);
    out.phase = phase;
    auto* f = out.fields;
    const auto& app = *app_context();
    f[FieldState] = app.state;
    f[FieldNextState] = app.next_state;
    f[FieldStage] = g_status.current_stage;
    f[FieldStartStage] = g_status.start_stage;
    f[FieldPlayer] = g_status.player;
    f[FieldShot] = g_status.shot;
    f[FieldDifficulty] = g_status.difficulty;
    f[FieldInputHeld] = input_state().held;
    f[FieldInputPressed] = input_state().pressed;
    f[FieldBattleHeld] = input_battle_state().held;
    f[FieldBattlePressed] = input_battle_state().pressed;
    f[FieldRngState] = rng().state;
    f[FieldRngCounter] = rng().counter;
    f[FieldCardRngState] = card_rng().state;
    f[FieldCardRngCounter] = card_rng().counter;
    f[FieldScore] = g_status.score;
    f[FieldMoney] = g_status.money;
    f[FieldPower] = g_status.power;
    f[FieldLives] = g_status.lives;
    f[FieldLifePieces] = g_status.unk_070;
    f[FieldBombs] = g_status.unk_07c;
    f[FieldBombPieces] = g_status.unk_080;
    f[FieldPlayerPresent] = g_player != nullptr;
    if (g_player) {
        f[FieldPlayerX] = float_bits(g_player->x);
        f[FieldPlayerY] = float_bits(g_player->y);
        f[FieldPlayerState] = g_player->state;
    }
    title_compare_state(f[FieldMenuState], f[FieldMenuSubstate]);
    // Title readiness is a real observation point with no stage session.
    // Match the original collector's absent-session representation.
    f[FieldSessionFlags] = stage_session() ? stage_session_flags() : 0;
    f[FieldReplayFrame] = replay_compare_frame();
    f[FieldCardCount] = card_manager_card_count();
    f[FieldSelectedCard] = card_manager_selected_id();
    for (uint32_t i = 0; i < f[FieldCardCount]; ++i) {
        auto* card = card_manager_card_at(i);
        out.cards[i] = {uint32_t(card->id), uint32_t(card->count), card->flags_50,
                       uint32_t(card->unk_24), float_bits(card->unk_28)};
    }
    SetEvent(ready);
    HANDLE waits[] = {resume, controller};
    if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0) {
        quitting = true;
        return;
    }
    quitting = channel->quit != 0;
    input = channel->input;
    initialized = channel->initialize != 0;
    if (initialized) rng_reset(uint16_t(channel->seed));
    // Initialization acknowledges another snapshot at the same boundary,
    // before render or the first working frame can consume the new seed.
    } while (initialized && !quitting);
}
}
void compare_parse_command_line() {
    int argc;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; ++i) {
        if (wcscmp(argv[i], L"--compare-ipc") == 0) {
            const DWORD pid = wcstoul(argv[++i], nullptr, 10);
            controller = OpenProcess(SYNCHRONIZE, FALSE, pid);
            wchar_t name[100];
            swprintf_s(name, L"Local\\TH18Compare-%lu-Ready", pid);
            ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
            swprintf_s(name, L"Local\\TH18Compare-%lu-Resume", pid);
            resume = OpenEventW(SYNCHRONIZE, FALSE, name);
            swprintf_s(name, L"Local\\TH18Compare-%lu-State", pid);
            mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
            channel = static_cast<CompareChannel*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(CompareChannel)));
            enabled = true;
        }
    }
    LocalFree(argv);
}
bool compare_enabled() { return enabled; }
uint32_t compare_input() { return input; }
bool compare_wait_frame() { return !quitting; }
void compare_end_frame() {
    if (!enabled) return;
    if (!started) {
        uint32_t state, substate;
        title_compare_state(state, substate);
        if (app_context()->state != 4 || state != 1 || substate != 2) return;
        started = true;
        publish(MenuReady);
    } else {
        ++tick;
        publish(FrameEnd);
    }
}
void compare_checkpoint(uint32_t phase) {
    if (started) publish(static_cast<ComparePhase>(phase));
}
