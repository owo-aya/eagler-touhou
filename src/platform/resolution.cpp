#include <windows.h>
#include <mmsystem.h>
#include <initializer_list>

#include "core/input.h"
#include "storage/storage.h"

namespace {
// 4b4280 maps the saved display mode to its button in dialog 203/204.
constexpr int radio_ids[] = {211, 210, 209, 216, 215, 214, 213, 212, 207, 208};
constexpr uint8_t display_scales[] = {0, 1, 2, 0, 1, 2, 3, 4, 5, 5};

INT_PTR CALLBACK resolution_proc(HWND dialog, UINT message, WPARAM command, LPARAM argument) {
    auto& cfg = storage_config();
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrW(dialog, DWLP_USER, argument);
        CheckDlgButton(dialog, 202, (cfg.data[0x51] & 1) ? BST_CHECKED : BST_UNCHECKED);
        CheckRadioButton(dialog, 207, 216, radio_ids[cfg.data[0x47]]);
        return FALSE;
    }
    if (message == WM_COMMAND && LOWORD(command) == 206) {
        // 4747d0: commit both selections only when Play is pressed.
        cfg.data[0x51] = (cfg.data[0x51] & ~1) | (IsDlgButtonChecked(dialog, 202) == BST_CHECKED);
        for (int mode = 0; mode < 10; ++mode) {
            if (IsDlgButtonChecked(dialog, radio_ids[mode]) == BST_CHECKED) {
                cfg.data[0x47] = static_cast<uint8_t>(mode);
                cfg.data[0x4e] = display_scales[mode];
                break;
            }
        }
        *reinterpret_cast<bool*>(GetWindowLongPtrW(dialog, DWLP_USER)) = true;
    } else if (message != WM_CLOSE) {
        return FALSE;
    }
    DestroyWindow(dialog);
    return TRUE;
}
}

bool platform_choose_resolution(HINSTANCE instance) {
    auto& cfg = storage_config();
    BYTE keys[256]{};
    GetKeyboardState(keys);
    if (!(cfg.data[0x51] & 1) && !(keys[VK_SHIFT] & 0x80)) return true;
    bool accepted = false;
    HWND dialog = CreateDialogParamW(instance, MAKEINTRESOURCEW(GetUserDefaultLCID() == 0x411 ? 203 : 204),
        nullptr, resolution_proc, reinterpret_cast<LPARAM>(&accepted));
    DEVMODEW display{};
    display.dmSize = sizeof(display);
    EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &display);
    const auto w = display.dmPelsWidth, h = display.dmPelsHeight;
    // 4748b6..4749e7: windowed and fullscreen choices have different cutoffs.
    if (w <= 2560 || h <= 1920) EnableWindow(GetDlgItem(dialog, 212), FALSE);
    if (w <= 1920 && h <= 1440) EnableWindow(GetDlgItem(dialog, 213), FALSE);
    if (w <= 1280 && h <= 960) {
        EnableWindow(GetDlgItem(dialog, 214), FALSE);
        EnableWindow(GetDlgItem(dialog, 209), FALSE);
    }
    if (w <= 960 && h <= 720) {
        EnableWindow(GetDlgItem(dialog, 215), FALSE);
        EnableWindow(GetDlgItem(dialog, 210), FALSE);
    }
    int selected = radio_ids[cfg.data[0x47]];
    JOYCAPSW caps{};
    joyGetDevCapsW(JOYSTICKID1, &caps, sizeof(caps));
    const DWORD center_y = (caps.wYmax + caps.wYmin) / 2, quarter_y = (caps.wYmax - caps.wYmin) / 4;
    ShowWindow(dialog, SW_SHOW);
    while (IsWindow(dialog)) {
        JOYINFOEX joy{};
        joy.dwSize = sizeof(joy);
        joy.dwFlags = JOY_RETURNALL;
        if (joyGetPosEx(JOYSTICKID1, &joy) == JOYERR_NOERROR) {
            uint32_t bits = (joy.dwButtons & 15) != 0;
            if (joy.dwYpos < center_y - quarter_y) bits |= 0x10;
            if (joy.dwYpos > center_y + quarter_y) bits |= 0x20;
            input_update(bits);
        }
        MSG msg;
        if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (IsDialogMessageW(dialog, &msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        const auto& input = input_state();
        if (input.pressed & 1) {
            SendMessageW(dialog, WM_COMMAND, 206, 0);
        } else {
            const uint32_t move = input.pressed | input.repeat;
            for (int direction : {1, -1}) {
                if (!(move & (direction > 0 ? 0x20 : 0x10))) continue;
                int next = selected + direction;
                while (next >= 207 && next <= 216 && !IsWindowEnabled(GetDlgItem(dialog, next))) next += direction;
                if (next >= 207 && next <= 216) {
                    selected = next;
                    CheckRadioButton(dialog, 207, 216, selected);
                }
            }
        }
        if (IsWindow(dialog)) Sleep(6);
    }
    return accepted;
}
