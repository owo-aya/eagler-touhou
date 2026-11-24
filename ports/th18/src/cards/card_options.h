#pragma once

struct AbilityCard;

// 45dc31 clears Player's twelve slot states; 45dcfb then calls slot6 per card.
// Creation overwrites the card's old Player pointers without dereferencing them.
void card_options_create(AbilityCard* card);

// 45b170 advances all twelve slots after the four main options.
void card_options_move_all();
void card_options_player_update(AbilityCard* card); // Slot9 contact effects.
void card_options_shoot(AbilityCard* card, int timer_a, int timer_b);

void card_options_stage_start(AbilityCard* card); // Slot13 clears the old option pointers.
void card_options_unload(AbilityCard* card); // Slot19: only clear flags_50 bit1.
void card_options_destroy(AbilityCard* card); // Slot20: retire only the +1c VM handle.
