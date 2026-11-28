#include "dev/compare.h"
#include "dev/compare_fields.h"
#include <windows.h>
#include <shellapi.h>
#include <cstring>
#include <vector>
#include <algorithm>
#include <map>
#include "core/app.h"
#include "presentation/ending.h"
#include "core/input.h"
#include "core/rng.h"
#include "player/player.h"
#include "player/bomb.h"
#include "projectiles/laser.h"
#include "gameplay/spell.h"
#include "cards/card_manager.h"
#include "stage/session.h"
#include "stage/enemy.h"
#include "stage/stage.h"
#include "presentation/anm.h"
#include "presentation/title.h"
#include "presentation/msg.h"
#include "presentation/sound.h"
#include "platform/gfx.h"
#include "replay/replay.h"

namespace {
bool enabled;
bool display_60hz;
volatile bool started, quitting;
uint32_t tick, input;
HANDLE ready, resume, controller, mapping;
CompareChannel* channel;
HANDLE load_entered, load_allowed, load_finished, load_checkpoint, load_checkpoint_resume, load_quit;
volatile bool loading;

void quit_compare() {
    quitting = true;
    if ((app_context()->runtime_flags & 0x180) == 0) app_context()->runtime_flags |= 0x80;
    SetEvent(load_allowed);
    SetEvent(load_checkpoint_resume);
    SetEvent(load_quit);
}
CompareHoming homing;
CompareVisualRng visual_rng;
CompareCancel cancel_trace;
bool cancel_trace_active;
bool cancel_trace_bomb;
bool laser_active;
CompareLaser* laser_frame;
struct LaserBirth { CompareLaserBirth value; uint32_t seen; };
std::map<uintptr_t, LaserBirth> laser_births;
std::vector<CompareBorderSpawn> border_spawns;
bool visual_rng_active;
uint32_t visual_rng_phase, visual_rng_float_caller;
void visual_rng_boundary(int index) {
    auto* b = visual_rng.boundaries[index];
    const auto& random = visual_rng.tick == 16296 ? rng() : card_rng();
    b[0] = random.state; b[1] = random.counter;
    b[2] = input_state().held; b[3] = input_state().pressed;
    b[4] = input_battle_state().held; b[5] = input_battle_state().pressed;
    b[6] = bomb_active(); b[7] = msg_active();
}
uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, 4);
    return bits;
}
void laser_parameters(CompareLaserParameters& out, const laser::LineArgs& a) {
    for (int i = 0; i < 3; ++i) out.fields[i] = float_bits(a.pos[i]);
    out.fields[3] = float_bits(a.angle); out.fields[4] = float_bits(a.max_length);
    out.fields[5] = float_bits(a.start_length); out.fields[6] = float_bits(a.end_travel);
    out.fields[7] = float_bits(a.width); out.fields[8] = float_bits(a.speed);
    out.fields[9] = a.type; out.fields[10] = a.color; out.fields[11] = float_bits(a.offset);
    out.fields[12] = a.cursor; out.fields[13] = a.flags; out.fields[14] = a.se; out.fields[15] = a.transform_se;
    for (uint32_t i = uint32_t(a.cursor); i < 24 && a.extras[i].type; ++i) {
        const uint32_t n = out.extra_count++;
        out.extra_index[n] = i; out.extra_type[n] = a.extras[i].type; out.extra_async[n] = a.extras[i].async;
        if (a.extras[i].type == 0x10000 || a.extras[i].type == 0x80000000 || a.extras[i].type == 0x800) out.extra_i0[n] = a.extras[i].i[0];
        if (a.extras[i].type == 0x10000) out.extra_i1[n] = a.extras[i].i[1];
    }
}
void publish(ComparePhase phase) {
    if (quitting) return;
    const bool publish_border_spawns = phase == FrameEnd && !border_spawns.empty();
    channel->border_spawn_address = publish_border_spawns ? reinterpret_cast<uintptr_t>(border_spawns.data()) : 0;
    channel->border_spawn_count = publish_border_spawns ? uint32_t(border_spawns.size()) : 0;
    bool initialized;
    do {
    Snapshot& out = channel->current;
    out = {};
    out.tick = tick + (phase != FrameEnd && phase != MenuReady);
    out.phase = phase;
    if (homing.tick == out.tick) out.homing = homing;
    if (visual_rng.tick == out.tick) out.visual_rng = visual_rng;
    if (cancel_trace.tick == out.tick) out.cancel = cancel_trace;
    if (phase == FrameEnd && g_status.current_stage == 3 &&
        replay_compare_frame() >= kCompareLaserFirstFrame && replay_compare_frame() <= kCompareLaserLastFrame) {
        out.laser.active = 1;
        laser_frame = &out.laser;
        laser::compare_lines();
        laser_frame = nullptr;
        for (auto it = laser_births.begin(); it != laser_births.end();) {
            if (it->second.seen != out.tick) it = laser_births.erase(it); else ++it;
        }
    }
    auto* f = out.fields;
    if (phase == FrameEnd && laser::manager)
        f[FieldLaserIdCounter] = laser::manager->field79c;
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
    f[FieldGraze] = g_status.graze;
    f[FieldGrazeTotal] = g_status.graze_total;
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
        for (int i = 0; i < player_bullet_count(); ++i) {
            const PlayerBullet& shot = *player_bullet_at(i);
            if (!(shot.flags & 1u)) continue;
            const auto& motion = *reinterpret_cast<const Motion*>(shot.motion);
            auto& observed = out.shots[out.shot_count++];
            observed = {
                uint32_t(i), shot.flags, float_bits(motion.x), float_bits(motion.y), float_bits(motion.z),
                float_bits(shot.angle), float_bits(shot.half_width), float_bits(shot.half_height),
                uint32_t(shot.life_prev), uint32_t(shot.life), float_bits(shot.life_f),
                uint32_t(shot.damage), uint32_t(shot.damage_accum), uint32_t(shot.damage_max),
                uint32_t(shot.hit_interval), uint32_t(shot.last_hit_enemy), uint32_t(shot.hit_cooldown),
                uint32_t(shot.hit_type), uint32_t(shot.attack_id), uint32_t(shot.kind)
            };
            // +90 is an enemy ID only for the 45f7c0 homing callback. A
            // recycled straight-shot attack can retain unrelated old bytes.
            if (shot.kind == 1 && player_attack_pool(g_player)[shot.attack_id].handler_update == 1) {
                observed.target_id = player_attack_pool(g_player)[shot.attack_id].unk_090;
                if (auto* target = stage::find_enemy(observed.target_id)) {
                    observed.target_present = 1;
                    observed.target_x = float_bits(target->x);
                    observed.target_y = float_bits(target->y);
                    observed.target_z = float_bits(target->z);
                }
            }
        }
    }
    title_compare_state(f[FieldMenuState], f[FieldMenuSubstate]);
    // Title readiness is a real observation point with no stage session.
    // Match the original collector's absent-session representation.
    f[FieldSessionFlags] = stage_session() ? stage_session_flags() : 0;
    f[FieldReplayFrame] = stage_session() ? replay_compare_frame() : 0;
    out.replay_end_open = stage_session() && replay_end_menu_opened();
    if (f[FieldStage] == 2 && f[FieldReplayFrame] >= 6853 && f[FieldReplayFrame] <= 7217) {
        out.boss.active = 1;
        auto* b = out.boss.fields;
        if (const auto* enemy = stage::find_enemy(0xa9)) {
            b[0] = 1; b[1] = enemy->id;
            std::memcpy(b + 2, &enemy->health, 6 * sizeof(uint32_t));
            b[8] = enemy->phase_previous; b[9] = enemy->phase_time; b[10] = float_bits(enemy->phase_fraction);
            b[11] = enemy->flag; b[12] = enemy->flags6238 & 3; b[13] = enemy->state6320;
            b[14] = float_bits(enemy->alpha); b[27] = float_bits(enemy->local_slowdown);
        }
        const auto* spell = spell_manager();
        b[15] = spell->id; b[16] = spell->flags & 0x23; b[17] = spell->bonus;
        b[18] = spell->initial_bonus; b[19] = spell->time_limit;
        b[20] = spell->timer_previous; b[21] = spell->timer; b[22] = float_bits(spell->timer_fraction);
        b[23] = spell->frame_count;
        b[24] = bomb_active(); b[25] = bomb_elapsed_frames(); b[26] = bomb_spell_penalty();
    }
    f[FieldCardCount] = card_manager_card_count();
    f[FieldSelectedCard] = card_manager_selected_id();
    for (uint32_t i = 0; i < f[FieldCardCount]; ++i) {
        auto* card = card_manager_card_at(i);
        out.cards[i] = {uint32_t(card->id), uint32_t(card->count), card->flags_50,
                       uint32_t(card->unk_24), float_bits(card->unk_28)};
    }
    if (const auto* gui = stage::g_stage) {
        auto& clear = out.clear;
        clear.gui_present = 1;
        clear.gui_flags = gui->flags;
        clear.wave = gui->wave_current;
        if (const auto* vm = gui->clear_vm) {
            clear.vm_present = 1;
            clear.script = vm->script->id;
            clear.cursor = vm->script_cursor;
            clear.time = vm->time;
            clear.label = vm->label;
            clear.alpha = vm->color >> 24;
            clear.layer = vm->draw_layer;
            clear.flags2 = vm->flags2;
            clear.flags3 = vm->flags3;
            clear.position[0] = vm->pos_x;
            clear.position[1] = vm->pos_y;
            clear.position[2] = vm->pos_z;
            std::memcpy(clear.corners, vm->screen_corners, sizeof(clear.corners));
        }
    }
    if (f[FieldStage] == 2 && (f[FieldReplayFrame] == 339 || f[FieldReplayFrame] == 340)) {
        std::vector<const AnmVm*> objects;
        const auto* manager = anm_manager();
        for (const auto* head : {manager->queue_head, manager->queue_head2}) {
            for (auto* vm = static_cast<const AnmVm*>(head); vm;
                 vm = static_cast<const AnmVm*>(vm->node_next)) {
                const int script = vm->script->id;
                if (vm->anm_index != 8 || (script != 44 && script != 146 && script != 142 &&
                    script != 46 && script != 47)) continue;
                objects.push_back(vm);
                auto& wave = out.breakwaves[out.breakwave_count++];
                wave.script = script;
                wave.sprite = vm->sprite_id;
                wave.time = vm->time;
                wave.cursor = vm->script_cursor;
                wave.layer = vm->draw_layer;
                wave.flags2 = vm->flags2;
                wave.flags3 = vm->flags3;
                const auto* raw = reinterpret_cast<const uint8_t*>(vm);
                std::memcpy(wave.position, raw + 0x30, sizeof(wave.position));
                std::memcpy(wave.rotation, raw + 0x3c, sizeof(wave.rotation));
                std::memcpy(wave.angular, raw + 0x48, sizeof(wave.angular));
                std::memcpy(wave.extra, raw + 0x5f0, sizeof(wave.extra));
                std::memcpy(wave.offset, raw + 0x4e4, sizeof(wave.offset));
                std::memcpy(wave.variables, raw + 0x4b4, 4 * sizeof(float));
                std::memcpy(wave.variables + 4, raw + 0x4c4, 3 * sizeof(float));
                if (script == 47)
                    std::memcpy(wave.position_interp, raw + 0x90, sizeof(wave.position_interp));
            }
        }
        for (size_t i = 0; i < objects.size(); ++i) {
            auto index = [&](const AnmVm* object) -> int32_t {
                const auto found = std::find(objects.begin(), objects.end(), object);
                return found == objects.end() ? -1 : int32_t(found - objects.begin());
            };
            out.breakwaves[i].parent = index(static_cast<const AnmVm*>(objects[i]->parent));
            out.breakwaves[i].root = index(objects[i]->root);
        }
    }
    SetEvent(ready);
    HANDLE waits[] = {resume, controller};
    if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0) {
        quit_compare();
        return;
    }
    if (channel->quit != 0) quit_compare();
    input = channel->input;
    initialized = channel->initialize != 0;
    if (initialized) rng_reset(uint16_t(channel->seed));
    if(channel->capture) {
        channel->capture_result=gfx_read_scene(channel->image,channel->image_width,channel->image_height);
        channel->capture=0;
        initialized=true;
    }
    if(channel->audio_request) {
#ifdef TH18_SDL
        channel->audio=audio_output_state();
        channel->audio_result=S_OK;
#else
        channel->audio_result=E_NOTIMPL;
#endif
        channel->audio_request=0;
        initialized=true;
    }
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
            load_entered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            load_allowed = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            load_finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            load_checkpoint = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            load_checkpoint_resume = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            load_quit = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            enabled = true;
        } else if (wcscmp(argv[i], L"--display-60hz") == 0) {
            display_60hz = true;
        }
    }
    LocalFree(argv);
}
bool compare_enabled() { return enabled; }
int compare_display_refresh(int reported_hz) { return enabled && display_60hz ? 60 : reported_hz; }
// Only the main-loop QPC entry reads this; it cannot run again until
// publish(MenuReady) returns after seed synchronization and the final resume.
bool compare_unpaced() { return enabled && started; }
uint32_t compare_input() { return input; }
bool compare_device_input() { return enabled && channel->gamepad_mode; }
uint32_t compare_gamepad_buttons() { return channel->gamepad_buttons; }
int32_t compare_gamepad_axis(unsigned axis) { return axis==0?channel->gamepad_x:channel->gamepad_y; }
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
        if (g_status.current_stage == 3 && replay_compare_frame() == kCompareLaserFirstFrame - 1) {
            laser_births.clear(); laser_active = true;
        }
        if (tick == 33921 && g_status.current_stage == 3 && replay_compare_frame() == 13481) {
            cancel_trace = {};
            cancel_trace.tick = 33922;
            cancel_trace_active = true;
            cancel_trace_bomb = false;
        } else if (tick == 33922) cancel_trace_active = false;
        if ((tick == 15840 && g_status.current_stage == 2 && replay_compare_frame() == 5879) ||
            (tick == 16295 && g_status.current_stage == 7 && replay_compare_frame() == 16112)) {
            visual_rng = {};
            visual_rng.tick = tick + 1;
            visual_rng_active = true;
            visual_rng_phase = visual_rng_float_caller = 0;
            visual_rng_boundary(0);
        } else if (visual_rng_active && tick == visual_rng.tick) {
            visual_rng_boundary(2);
            visual_rng_active = false;
        }
        publish(FrameEnd);
        border_spawns.clear();
        if (g_status.current_stage == 3 && replay_compare_frame() == kCompareLaserLastFrame) laser_active = false;
    }
}
void compare_checkpoint(uint32_t phase) {
    if (started && loading && phase == StageCards) {
        SetEvent(load_checkpoint);
        HANDLE waits[] = {load_checkpoint_resume, load_quit, controller};
        if (WaitForMultipleObjects(3, waits, FALSE, INFINITE) != WAIT_OBJECT_0) quit_compare();
        return;
    }
    if (started) publish(static_cast<ComparePhase>(phase));
}

bool compare_load_enter() {
    if (!enabled || !started) return true;
    if (quitting) return false;
    ResetEvent(load_allowed);
    ResetEvent(load_finished);
    ResetEvent(load_checkpoint);
    ResetEvent(load_checkpoint_resume);
    loading = true;
    SetEvent(load_entered);
    HANDLE waits[] = {load_allowed, load_quit, controller};
    if (WaitForMultipleObjects(3, waits, FALSE, INFINITE) != WAIT_OBJECT_0) quit_compare();
    return !quitting;
}

void compare_load_leave() {
    if (!enabled || !started) return;
    loading = false;
    SetEvent(load_finished);
}

bool compare_service_loading() {
    if (!enabled || !started) return true;
    if (quitting) return false;
    if ((stage_session() == nullptr || (stage_session_flags() & 4) == 0) &&
        !title_compare_loading() && !ending_compare_loading()) return true;

    // The creation frame has already published FrameEnd. The worker is held
    // before its loading body, including when its OS entry has not run yet.
    HANDLE entry_waits[] = {load_entered, load_quit, controller};
    if (WaitForMultipleObjects(3, entry_waits, FALSE, INFINITE) != WAIT_OBJECT_0) quit_compare();
    SetEvent(load_allowed);
    for (;;) {
        // Development service does not advance a game task, input, or fading.
        anm_pump_resources();
        bgm_flush();
        HANDLE waits[] = {load_checkpoint, load_finished, controller};
        const DWORD result = WaitForMultipleObjects(3, waits, FALSE, 1);
        if (result == WAIT_OBJECT_0) {
            publish(StageCards);
            SetEvent(load_checkpoint_resume);
        } else if (result == WAIT_OBJECT_0 + 1) break;
        else if (result == WAIT_OBJECT_0 + 2) quit_compare();
    }
    ResetEvent(load_entered);
    return !quitting;
}

void compare_shutdown() {
    if (!enabled) return;
    UnmapViewOfFile(channel);
    for (HANDLE handle : {load_entered, load_allowed, load_finished, load_checkpoint,
                          load_checkpoint_resume, load_quit, ready, resume, controller, mapping})
        CloseHandle(handle);
    channel = nullptr;
    enabled = false;
}
void compare_homing_begin(const float* attack, const float* target, float angle, float speed, int32_t life) {
    homing = {};
    homing.present = 1;
    homing.tick = tick + 1;
    std::memcpy(homing.attack_xyz, attack, sizeof(homing.attack_xyz));
    std::memcpy(homing.target_xy, target, sizeof(homing.target_xy));
    const auto* target_bytes = reinterpret_cast<const uint8_t*>(target);
    std::memcpy(homing.target_motion, target_bytes, sizeof(homing.target_motion));
    std::memcpy(homing.target_speed_interp, target_bytes + 0x1624 - 0x1270,
        sizeof(homing.target_speed_interp));
    homing.angle = float_bits(angle);
    homing.speed = float_bits(speed);
    homing.life = life;
}
void compare_homing_end(float target_angle, float delta, float step, float angle_after) {
    homing.target_angle = float_bits(target_angle);
    homing.delta = float_bits(delta);
    homing.step = float_bits(step);
    homing.angle_after = float_bits(angle_after);
}
void compare_visual_rng(uint32_t source, uint32_t caller, uint32_t bits) {
    if (!visual_rng_active || ((visual_rng.tick == 16296) != (source == 8))) return;
    if (source == 1 && visual_rng_float_caller) {
        source = 3; caller = visual_rng_float_caller; visual_rng_float_caller = 0;
    }
    for (uint32_t i = 0; i < visual_rng.count; ++i) {
        auto& c = visual_rng.calls[i];
        if (c.phase == visual_rng_phase && c.source == source && c.caller == caller && c.bits == bits) {
            ++c.count; return;
        }
    }
    visual_rng.calls[visual_rng.count++] = {visual_rng_phase, source, caller, bits, 1};
}
void compare_visual_rng_float(uint32_t caller) {
    if (visual_rng_active) visual_rng_float_caller = caller;
}
void compare_visual_rng_logic() {
    if (!visual_rng_active) return;
    visual_rng_phase = 1;
    visual_rng_boundary(1);
}
bool compare_cancel_window() { return cancel_trace_active; }
void compare_cancel_bomb(bool active) { if (cancel_trace_active) cancel_trace_bomb = active; }
uint32_t compare_cancel_source() { return cancel_trace_bomb ? 0 : 1; }
void compare_cancel_point(uint32_t caller, float x, float y, int32_t kind) {
    if (!cancel_trace_active) return;
    const uint32_t source = compare_cancel_source();
    cancel_trace.points[cancel_trace.count++] = {caller, uint32_t(kind), float_bits(x), float_bits(y),
        source, cancel_trace.boundary_calls[source]};
}
bool compare_cancel_boundary(uint32_t boundary) {
    if (!cancel_trace_active) return false;
    auto& line = cancel_trace.lines[cancel_trace.line_count++];
    line.boundary = boundary; line.call = ++cancel_trace.boundary_calls[boundary];
    line.label = 0x10014;
    return true;
}
void compare_cancel_line(uint32_t boundary, int32_t label, uint32_t flags, int32_t state,
                         const float* motion, float max_length, float immune) {
    if (!cancel_trace_active || label != 0x10014) return;
    auto& line = cancel_trace.lines[cancel_trace.line_count - 1];
    line.present = 1;
    line.boundary = boundary; line.label = label; line.flags = flags; line.state = state;
    std::memcpy(line.motion, motion, sizeof(line.motion));
    line.max_length = float_bits(max_length); line.immune = float_bits(immune);
}
bool compare_laser_window() { return laser_active; }
void compare_border_spawn(int effect, int label, bool far_selected, float x, float y, int32_t selected_z) {
    if (!started || quitting) return;
    border_spawns.push_back({uint32_t(effect), uint32_t(label), uint32_t(far_selected),
        float_bits(x), float_bits(y), uint32_t(selected_z)});
}
void compare_laser_birth(const laser::Object* object, const laser::LineArgs* args) {
    if (!laser_active) return;
    auto& birth = laser_births[reinterpret_cast<uintptr_t>(object)];
    birth = {}; birth.value.tick = tick + 1;
    laser_parameters(birth.value.parameters, *args);
}
void compare_laser_line(const laser::Object* object, const laser::LineArgs* args,
                        int32_t cursor, uint32_t effects, const float* timers) {
    auto& line = laser_frame->lines[laser_frame->count++];
    line.label = object->label; line.flags = object->flags; line.state = object->state;
    line.wave_previous = object->wave0; line.wave_current = object->wave1;
    line.wave_fraction = float_bits(object->wave_frac);
    std::memcpy(line.motion, &object->x, sizeof(line.motion));
    line.traveled = float_bits(object->traveled); line.cursor = cursor; line.effects = effects;
    std::memcpy(line.timers, timers, sizeof(line.timers));
    laser_parameters(line.parameters, *args);
    if (auto it = laser_births.find(reinterpret_cast<uintptr_t>(object)); it != laser_births.end()) {
        line.birth_present = 1; line.birth = it->second.value; it->second.seen = tick;
    }
}
