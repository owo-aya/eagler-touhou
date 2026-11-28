#pragma once
#include <cstdint>

struct AbilityCard;
struct AttackObject;

bool card_passive_acquire(AbilityCard* card, uint32_t flags);
uint32_t card_passive_on_death(AbilityCard* card, uint32_t handled);
void card_passive_on_hit(AbilityCard* card);
void card_passive_after_death_penalty(AbilityCard* card);
void card_passive_player_reset(AbilityCard* card);
void card_passive_options_reset(AbilityCard* card);
void card_passive_player_update(AbilityCard* card);
void card_passive_on_shot(AbilityCard* card, AttackObject* shot);
void card_passive_update(AbilityCard* card);
void card_passive_on_drops(AbilityCard* card, const float* position, int* drop_counts);
void card_passive_reset(AbilityCard* card);
void card_passive_stage_start(AbilityCard* card);
void card_passive_unload(AbilityCard* card); // Slot19; not the scalar destructor.
void card_passive_destroy(AbilityCard* card); // Scalar path: forget port visual registrations only.

// Original 0042ed40 increments this once for each nonzero enemy damage event.
void card_passive_damage_event();
void card_passive_clear_damage_events(); // DAT_004cf2d4, confirmed death / Bomb
void card_passive_set_damage_events(int32_t value);
int32_t card_passive_damage_events(); // 4110a0 reads the live counter for the HUD.
// MUKADE's 411350/411360 slots 14/15 store only the instance's +54 cache.
void card_passive_set_value(AbilityCard* card, int32_t value);
int32_t card_passive_value(AbilityCard* card);
// SHT hit callback installed by MAINSHOT_SP (0040c440 -> 0040c4f0).
int card_passive_shot_hit(AttackObject* shot);
