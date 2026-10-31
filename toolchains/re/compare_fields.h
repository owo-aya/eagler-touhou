#pragma once
#include <cstdint>
#include <cstddef>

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
    X(CardCount, "cards.count") X(SelectedCard, "cards.selected_id")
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
inline constexpr const char* kCompareShotNames[] = {
    "slot", "flags", "x_bits", "y_bits", "z_bits", "angle_bits", "width_bits", "height_bits",
    "life_previous", "life", "life_float_bits", "damage", "damage_accum", "damage_max",
    "hit_interval", "last_enemy", "hit_cooldown", "hit_group", "attack_id", "kind",
    "target_id", "target_present", "target_x_bits", "target_y_bits", "target_z_bits"
};
struct Snapshot {
    uint32_t tick, phase;
    uint32_t fields[kCompareFieldCount];
    CompareCard cards[256];
    uint32_t shot_count;
    CompareShot shots[1024];
};
struct CompareChannel {
    uint32_t input, seed, initialize, quit;
    Snapshot current;
};
