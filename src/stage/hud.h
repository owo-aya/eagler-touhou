#pragma once
#include <cstdint>

namespace stage {
void hud_create(int difficulty, int player);
void hud_start_cards(); // 407f10：本关开始、卡效果更新前创建卡HUD
void hud_refresh_cards(bool animate);
void hud_clear_cards();
void hud_end_cards(); // 408020: retire card VMs without destroying the cards.
void hud_forget_card_icons(); // 4080e0: clear icon handles after resource retirement.
void hud_hide_cards(); // 4094c0: hide existing card VM trees, retaining handles and clocks.
void hud_select_card();
void hud_spell_start();
void hud_spell_end();
void hud_show_extend();
void hud_show_full_power();
void hud_show_stage_title();
void hud_refresh_lives();
void hud_refresh_bombs();
void hud_boss_segment(int boss,int index,float ratio,uint32_t color);
void hud_boss_spells(int count);
void hud_boss_name(); // 4422c0: MSG20 / visible boss gauge, using the current stage and wave.
void hud_update();
void hud_update_boss_marker(); // 43c93b: after MSG, before the A0x22 ANM pass.
void hud_update_cards(); // 408640：卡效果更新后的冷却/发动显示
void hud_render_cards(); // 408ab0：B0x33 卡牌专用状态文字
void hud_render();
void hud_destroy();
}
