#include "dev/compare.h"

// The browser runs with the Windows development controller disconnected.
void compare_parse_command_line() {}
bool compare_enabled() { return false; }
int compare_display_refresh(int reported_hz) { return reported_hz; }
bool compare_unpaced() { return false; }
uint32_t compare_input() { return 0; }
bool compare_device_input() { return false; }
uint32_t compare_gamepad_buttons() { return 0; }
int32_t compare_gamepad_axis(unsigned) { return 0; }
bool compare_wait_frame() { return true; }
void compare_end_frame() {}
void compare_checkpoint(uint32_t) {}
bool compare_load_enter() { return true; }
void compare_load_leave() {}
bool compare_service_loading() { return true; }
void compare_shutdown() {}
void compare_homing_begin(const float*, const float*, float, float, int32_t) {}
void compare_homing_end(float, float, float, float) {}
void compare_visual_rng(uint32_t, uint32_t, uint32_t) {}
void compare_visual_rng_float(uint32_t) {}
void compare_visual_rng_logic() {}
bool compare_cancel_window() { return false; }
void compare_cancel_bomb(bool) {}
uint32_t compare_cancel_source() { return 1; }
void compare_cancel_point(uint32_t, float, float, int32_t) {}
bool compare_cancel_boundary(uint32_t) { return false; }
void compare_cancel_line(uint32_t, int32_t, uint32_t, int32_t, const float*, float, float) {}
bool compare_laser_window() { return false; }
void compare_laser_birth(const laser::Object*, const laser::LineArgs*) {}
void compare_laser_line(const laser::Object*, const laser::LineArgs*, int32_t, uint32_t, const float*) {}
void compare_border_spawn(int, int, bool, float, float, int32_t) {}
