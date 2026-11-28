#pragma once
#include <cstdint>

uint32_t web_touch_sample(uint32_t held);
bool web_touch_velocity(int32_t& dx, int32_t& dy, bool focused);
bool web_always_hitbox();
