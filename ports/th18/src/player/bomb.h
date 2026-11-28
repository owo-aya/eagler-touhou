#pragma once

void bomb_begin_run(int player);
void bomb_end_run();
// 444650 calls vtable +18 only while Bomb+30 is nonzero.
void bomb_on_stage_end();
// 0x420420 的库存、对话、敌机与正在发动状态判定。
bool bomb_available();
bool bomb_try_activate();
bool bomb_activate_from_card(); // 原410e60：不检查/不扣Bomb库存，仍受正在发动/+a0排它限制
bool bomb_active();
void bomb_marisa_hit(const float* pos); // 420bf0, enhanced Master Spark hit callback.
int bomb_elapsed_frames(); // Original Bomb+0x38, item auto-collect window.
bool bomb_spell_penalty(); // Original Bomb+0x68; finite Boss damage observation.
// 0x420360 的 +0xa0：自动Bomb/六文钱之庇护占用同一发动窗口。
void bomb_set_card_active(bool active);
void bomb_enable_magic_scroll(); // 40cbd0 slot8 latches Bomb+A4 until the next Bomb owner.
