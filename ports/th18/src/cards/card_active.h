#pragma once

struct AbilityCard;

void card_active_activate(AbilityCard* card);
void card_active_update(AbilityCard* card);
void card_active_on_death(AbilityCard* card);
void card_active_detach_player(AbilityCard* card);
void card_active_unload(AbilityCard* card); // Slot19 timer/VM reset; preserves flags_50 bit5.
void card_active_destroy(AbilityCard* card); // Scalar path: forget port visual registrations only.
void card_active_stage_start(AbilityCard* card);
