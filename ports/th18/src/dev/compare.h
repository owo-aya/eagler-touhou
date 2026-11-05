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
// Only the known 15840 FrameEnd -> 15841 FrameEnd visual-RNG window.
// source: 1 ANM integer, 2 shop integer, 3 ANM float (assigned by float marker).
void compare_visual_rng(uint32_t source, uint32_t caller, uint32_t bits);
void compare_visual_rng_float(uint32_t caller);
void compare_visual_rng_logic();
