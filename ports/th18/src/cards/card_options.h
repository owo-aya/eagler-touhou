#pragma once

struct AbilityCard;

// 45dc31 clears Player's twelve slot states; 45dcfb then calls slot6 per card.
// Creation overwrites the card's old Player pointers without dereferencing them.
void card_options_create(AbilityCard* card);
void card_options_reset(AbilityCard* card);

// After player movement/trail and option_a: option_b following, then slot 9 contact.
// The player path must not separately advance these options' ANM VMs.
void card_options_player_move(AbilityCard* card);
void card_options_shoot(AbilityCard* card, int timer_a, int timer_b);

// Notify visual state; the ANM manager advances owned VMs, including exit animations.
void card_options_update(AbilityCard* card);
void card_options_unload(AbilityCard* card); // Slot19: only clear flags_50 bit1.
void card_options_destroy(AbilityCard* card); // Slot20: retire only the +1c VM handle.
