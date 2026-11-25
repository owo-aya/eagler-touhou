#pragma once
#include <cstdint>
#include <cstddef>
#include "../../ports/th18/src/platform/audio.h"

// Raw 32-bit values, including IEEE float bits; no process-local pointers.
#define TH18_COMPARE_FIELDS(X) \
    X(State, "app.state") X(NextState, "app.next_state") \
    X(Stage, "status.current_stage") X(StartStage, "status.start_stage") \
    X(Player, "status.player") X(Shot, "status.shot") X(Difficulty, "status.difficulty") \
    X(InputHeld, "input.held") X(InputPressed, "input.pressed") \
    X(BattleHeld, "battle.held") X(BattlePressed, "battle.pressed") \
    X(RngState, "rng.state") X(RngCounter, "rng.counter") \
    X(CardRngState, "visual_rng.state") X(CardRngCounter, "visual_rng.counter") \
    X(Score, "status.score_div10") X(Money, "status.money") X(Power, "status.power") \
    X(Lives, "status.lives") X(LifePieces, "status.life_pieces") \
    X(Bombs, "status.bombs") X(BombPieces, "status.bomb_pieces") \
    X(PlayerPresent, "player.present") X(PlayerX, "player.x_bits") \
    X(PlayerY, "player.y_bits") X(PlayerState, "player.state") \
    X(MenuState, "title.state") X(MenuSubstate, "title.substate") \
    X(SessionFlags, "session.flags") X(ReplayFrame, "replay.frame") \
    X(CardCount, "cards.count") X(SelectedCard, "cards.selected_id") \
    X(LaserIdCounter, "laser.id_counter") \
    X(Graze, "status.graze") X(GrazeTotal, "status.graze_total")
enum CompareField {
#define X(id, name) Field##id,
    TH18_COMPARE_FIELDS(X)
#undef X
    kCompareFieldCount
};
inline constexpr const char* kCompareFieldNames[] = {
#define X(id, name) name,
    TH18_COMPARE_FIELDS(X)
#undef X
};
enum ComparePhase : uint32_t { MenuReady, FrameEnd, StageCards, StageStart, ShopResult };
inline constexpr const char* kComparePhaseNames[] = {
    "menu-ready", "frame-end", "before-stage-cards", "before-stage-start", "before-shop-result"
};
struct CompareCard { uint32_t id, value, flags, timer, timer_float; };
struct CompareShot {
    uint32_t slot;
    uint32_t flags, x, y, z, angle, width, height;
    uint32_t life_previous, life, life_float, damage, damage_accum, damage_max;
    uint32_t hit_interval, last_enemy, hit_cooldown, hit_group, attack_id, kind;
    uint32_t target_id, target_present, target_x, target_y, target_z;
};
// Stage Clear investigation only: printed by p, not an equality criterion.
// Frame-end precedes render, so corners belong to the last completed draw.
struct CompareClear {
    uint32_t gui_present, gui_flags, wave, vm_present;
    uint32_t script, cursor, time, label, alpha, layer, flags2, flags3;
    float position[3];
    float corners[4][3];
};
// Finite stage-2 frame339/340 effect44 ->146 ->142 investigation.
struct CompareBreakwave {
    uint32_t script, sprite, time, cursor, layer, flags2, flags3;
    int32_t parent, root; // Queue-order indices within this observation; -1 absent/outside.
    float position[3], rotation[3], angular[3], extra[3], offset[3];
    float variables[7]; // 10004..10007, 10033..10035.
    uint32_t position_interp[22]; // Native +90 three-component block, for script47.
};
struct CompareHoming {
    uint32_t present, tick;
    uint32_t attack_xyz[3], target_xy[2], angle, speed, life;
    uint32_t target_angle, delta, step, angle_after;
    uint32_t target_motion[3][17]; // Native +1270/+12b4/+12f8, each 0x44 bytes.
    uint32_t target_speed_interp[12]; // Native +1624, 0x30 bytes.
};
struct CompareVisualRngCall {
    uint32_t phase, source, caller, bits, count;
};
struct CompareVisualRng {
    uint32_t tick, count;
    // start, next logic entry, end: RNG state/counter, input held/pressed,
    // battle held/pressed, Bomb active, MSG active.
    uint32_t boundaries[3][8];
    CompareVisualRngCall calls[256];
};
inline constexpr const char* kCompareBossNames[] = {
    "present", "id", "health", "max_health", "phase_health", "scaled_health", "threshold", "damage_total",
    "phase.previous", "phase.current", "phase.float_bits", "enemy.flags", "health_flags", "invulnerability",
    "bomb_damage_scale_bits", "spell.id", "spell.flags_23", "spell.bonus", "spell.initial_bonus", "spell.limit",
    "spell.previous", "spell.current", "spell.float_bits", "spell.frames", "bomb.active", "bomb.clock", "bomb.penalty",
    "local_slowdown_bits"
};
inline constexpr size_t kCompareBossFieldCount = sizeof(kCompareBossNames) / sizeof(*kCompareBossNames);
struct CompareBoss {
    uint32_t active;
    uint32_t fields[kCompareBossFieldCount]; // Boss 0xa9, stage2 replay6853..7217 only.
};
struct CompareCancelPoint {
    uint32_t caller, kind, x, y, source, call;
};
struct CompareCancelLine {
    uint32_t boundary, call, present, label, flags, state;
    uint32_t motion[10]; // XYZ, velocity XYZ, angle, length, width, speed.
    uint32_t max_length, immune;
};
struct CompareCancel {
    uint32_t tick, count, boundary_calls[3], line_count;
    CompareCancelPoint points[1024];
    CompareCancelLine lines[64];
};
// st03bs BossCard3_at: begins before phase120's ET-to-Line source bullets.
inline constexpr uint32_t kCompareLaserFirstFrame = 13300;
inline constexpr uint32_t kCompareLaserLastFrame = 13482;
inline constexpr const char* kCompareLaserParameterNames[] = {
    "origin.x", "origin.y", "origin.z", "angle", "max_length", "start_length", "end_travel",
    "width", "speed", "type", "color", "offset", "cursor", "flags", "se", "transform_se"
};
struct CompareLaserParameters {
    uint32_t fields[16];
    uint32_t extra_count, extra_index[24], extra_type[24], extra_async[24];
    uint32_t extra_i0[24], extra_i1[24]; // Actual wait/jump/SE operands in this program only.
};
struct CompareLaserBirth {
    uint32_t tick;
    CompareLaserParameters parameters;
};
inline constexpr const char* kCompareLaserLineNames[] = {
    "label", "flags", "state", "wave.previous", "wave.current", "wave.float_bits",
    "x", "y", "z", "vx", "vy", "vz", "angle", "length", "width", "speed", "traveled",
    "ET.cursor", "ET.effects", "outside", "delay", "immune", "stateTime", "graze", "elapsed"
};
struct CompareLaserLine {
    uint32_t label, flags, state;
    uint32_t wave_previous, wave_current, wave_fraction;
    uint32_t motion[10], traveled, cursor, effects;
    uint32_t timers[6]; // outside, delay, immune (int -> float), stateTime(0), graze, elapsed.
    uint32_t birth_present;
    CompareLaserBirth birth;
    CompareLaserParameters parameters;
};
struct CompareLaser {
    uint32_t active, count;
    CompareLaserLine lines[64];
};
inline constexpr const char* kCompareShotNames[] = {
    "slot", "flags", "x_bits", "y_bits", "z_bits", "angle_bits", "width_bits", "height_bits",
    "life_previous", "life", "life_float_bits", "damage", "damage_accum", "damage_max",
    "hit_interval", "last_enemy", "hit_cooldown", "hit_group", "attack_id", "kind",
    "target_id", "target_present", "target_x_bits", "target_y_bits", "target_z_bits"
};
struct Snapshot {
    uint32_t tick, phase;
    uint32_t replay_end_open;
    uint32_t fields[kCompareFieldCount];
    CompareClear clear;
    CompareHoming homing; // One attack36/target0x72 callback; observation only.
    CompareVisualRng visual_rng; // One known first-difference window; p only.
    CompareBoss boss;
    CompareCancel cancel; // Only stage3 tick33921 -> 33922; p observation.
    CompareLaser laser; // Current frame only; previous snapshot retains the preceding frame.
    uint32_t breakwave_count;
    CompareBreakwave breakwaves[1024];
    CompareCard cards[256];
    uint32_t shot_count;
    CompareShot shots[1024];
};
struct CompareBorderSpawn {
    uint32_t effect, label, far_selected, x_bits, y_bits, z_bits;
};
struct CompareChannel {
    uint32_t input, seed, initialize, quit;
    Snapshot current;
    // Explicit controller request: read the last presented scene without advancing logic.
    uint32_t capture, capture_result, image_width, image_height;
    uint32_t gamepad_mode, gamepad_buttons;
    int32_t gamepad_x, gamepad_y;
    uint32_t image[1280 * 960];
    uint32_t audio_request,audio_result;
    AudioOutputState audio;
    // Candidate memory remains readable while the FrameEnd publisher waits for resume.
    uint32_t border_spawn_address;
    uint32_t border_spawn_count;
};
