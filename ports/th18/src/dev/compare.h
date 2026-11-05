#pragma once
#include <cstddef>
#include <cstdint>

void compare_parse_command_line();
bool compare_enabled();
uint32_t compare_input();
bool compare_wait_frame();
void compare_end_frame();
void compare_checkpoint(uint32_t phase);
void compare_homing_begin(const float* attack, const float* target, float angle, float speed, int32_t life);
void compare_homing_end(float target_angle, float delta, float step, float angle_after);
