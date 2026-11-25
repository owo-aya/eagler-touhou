#pragma once
#include <cstddef>
#include <cstdint>

void compare_parse_command_line();
bool compare_enabled();
int compare_display_refresh(int reported_hz);
// Main-loop pacing only: MenuReady publish blocks through seed sync and final resume.
bool compare_unpaced();
uint32_t compare_input();
bool compare_device_input();
uint32_t compare_gamepad_buttons();
int32_t compare_gamepad_axis(unsigned axis);
bool compare_wait_frame();
void compare_end_frame();
void compare_checkpoint(uint32_t phase);
bool compare_load_enter(); // Stage/TitleMenu worker waits for the following A1 service segment.
void compare_load_leave(); // The loading body has actually returned.
bool compare_service_loading(); // Main A1: resource/BGM service and worker checkpoint IPC.
void compare_shutdown(); // After all loading workers have joined.
void compare_homing_begin(const float* attack, const float* target, float angle, float speed, int32_t life);
void compare_homing_end(float target_angle, float delta, float step, float angle_after);
// Known stage2 5879->5880 visual / Extra 16112->16113 gameplay RNG windows only.
// source: 1 ANM integer, 2 shop integer, 3 ANM float, 8 gameplay integer.
void compare_visual_rng(uint32_t source, uint32_t caller, uint32_t bits);
void compare_visual_rng_float(uint32_t caller);
void compare_visual_rng_logic();
// Stage3 tick33921 FrameEnd -> 33922 FrameEnd only.
bool compare_cancel_window();
void compare_cancel_bomb(bool active);
uint32_t compare_cancel_source();
void compare_cancel_point(uint32_t caller, float x, float y, int32_t kind);
// 0: Bomb inline-equivalent before; 1/2: subsequent public circle before/after.
// Count each invocation, reserve target0x10014's absent record, and return true in-window.
bool compare_cancel_boundary(uint32_t boundary);
void compare_cancel_line(uint32_t boundary, int32_t label, uint32_t flags, int32_t state,
                         const float* motion, float max_length, float immune);
namespace laser { struct Object; struct LineArgs; }
bool compare_laser_window();
void compare_laser_birth(const laser::Object*, const laser::LineArgs*);
void compare_laser_line(const laser::Object*, const laser::LineArgs*,
                        int32_t cursor, uint32_t effects, const float* timers);
void compare_border_spawn(int effect, int label, bool far_selected, float x, float y, int32_t selected_z);
