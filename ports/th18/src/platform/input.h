#pragma once
#include <windows.h>
#include <cstdint>

// 00475050 / 00475380: DirectInput lifetime and title-entry discovery.
void input_devices_init(HINSTANCE instance, HWND window);
void input_devices_refresh();
void input_devices_shutdown();
// 004ca444: 0 = XInput, 1 = DirectInput, 2 = keyboard.
int input_device_kind();
// 004019f0 / 00447700: raw button capture for the selected device bank.
int input_sample_config_button();
uint32_t input_sample_device();
