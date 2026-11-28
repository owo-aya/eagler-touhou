#pragma once

struct SpellPracticeMenu;

// 46bca0/46c1d0/46cd50: stage, spell group, then difficulty.
SpellPracticeMenu* spell_practice_create(int player);
// The title advances the shared timer after this page callback. True returns to Main.
bool spell_practice_update(SpellPracticeMenu* menu, int& title_state, int& substate, int& timer);
void spell_practice_render(const SpellPracticeMenu* menu);
void spell_practice_destroy(SpellPracticeMenu* menu);
