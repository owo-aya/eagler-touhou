#pragma once

#include <cstdint>

namespace stage {
// ItemManager 445820/445920 and its pickup-score PopupManager.
void pickups_create();
void pickups_reset(); // 42aa30 clears the retained item pool without replacing its tasks.
void pickups_start();
void pickup_popups_start();
void pickups_destroy();
void pickup_popup(const float* position,int value,uint32_t color);
}
