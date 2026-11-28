#pragma once

struct AchievementMenu;
AchievementMenu* achievement_menu_create();
bool achievement_menu_update(AchievementMenu* menu, int& substate, int& timer);
void achievement_menu_render(const AchievementMenu* menu);
void achievement_menu_destroy(AchievementMenu* menu);
// 464860: the original unlock operation shared by both raw-key sequences.
void achievement_menu_unlock_secret_records();

void achievement_notice_enqueue(int id);
bool achievement_notice_blocks_title();
void achievement_notice_shutdown();
