#pragma once
#include <windows.h>
#include <cstdint>

// 00475050 / 00475380: DirectInput lifetime and title-entry discovery.
int input_devices_init(HINSTANCE instance, HWND window); // 475050: caller ignores 0/-1.
void input_devices_refresh();
void input_devices_shutdown();
// 4722b7 / 00568c40: WM_ACTIVATEAPP is the sole writer.
void input_set_application_active(bool active);
// 467740: clear 256 bytes; return 0 when inactive, 1 after a DI read attempt.
int input_read_keyboard(uint8_t* keys);
// 004ca444: 0 = XInput, 1 = DirectInput, 2 = keyboard.
int input_device_kind();
// 004019f0 / 00447700: raw button capture for the selected device bank.
int input_sample_config_button();
uint32_t input_sample_device();
