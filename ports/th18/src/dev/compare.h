#pragma once
#include <cstddef>
#include <cstdint>

void compare_parse_command_line();
bool compare_enabled();
uint32_t compare_input();
bool compare_wait_frame();
void compare_end_frame();
void compare_checkpoint(uint32_t phase);
