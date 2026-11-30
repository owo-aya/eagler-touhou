#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <Xinput.h>
#include <wbemidl.h>
#include <oleauto.h>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <cwchar>

#include "core/input.h"
#include "platform/input.h"
#include "platform/gfx.h"
#include "storage/storage.h"

namespace {
IDirectInput8W* g_direct_input;
IDirectInputDevice8W* g_keyboard; // 004cce10: retained for the process lifetime.
IDirectInputDevice8W* g_joystick;
HWND g_input_window;
bool g_application_active; // 00568c40: written only by WM_ACTIVATEAPP.
int g_device;
constexpr uint32_t kButtons[] = {0x1000,0x2000,0x4000,0x8000,0x100,0x200,
    0x10000,0x20000,0x40,0x80,0x10,0x20,0,0,0,0,0,0,0,0};
constexpr uint32_t kActions[] = {ACTION_SHOT,ACTION_BOMB,ACTION_SLOW,ACTION_MENU_CANCEL,
    0,0,0,0,ACTION_CARD,ACTION_CARD_CYCLE};
constexpr uint8_t kKeys[] = {1,2,4,5,6,8,9,16,17,18,27,32,33,34,35,36,45,46,
    48,49,50,51,52,53,54,55,56,57,
    65,66,67,68,69,70,71,72,73,74,75,76,77,78,79,80,81,82,83,84,85,86,87,88,89,90,
    186,187,188,189,190,191,192,219,220,221,222,223,226};

// 00474cd0 excludes the DirectInput duplicates of XInput devices by PnP ID.
bool is_xinput_device(const GUID& product) {
    const HRESULT initialized = CoInitialize(nullptr);
    IWbemLocator* locator = nullptr;
    IWbemServices* services = nullptr;
    IEnumWbemClassObject* enumerator = nullptr;
    bool result = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_WbemLocator,nullptr,CLSCTX_INPROC_SERVER,
                                   IID_IWbemLocator,reinterpret_cast<void**>(&locator)))) {
        BSTR root = SysAllocString(L"\\\\.\\root\\cimv2");
        if (SUCCEEDED(locator->ConnectServer(root,nullptr,nullptr,nullptr,0,nullptr,nullptr,&services))) {
            CoSetProxyBlanket(services,RPC_C_AUTHN_WINNT,RPC_C_AUTHZ_NONE,nullptr,
                              RPC_C_AUTHN_LEVEL_CALL,RPC_C_IMP_LEVEL_IMPERSONATE,nullptr,EOAC_NONE);
            BSTR class_name = SysAllocString(L"Win32_PNPEntity");
            if (SUCCEEDED(services->CreateInstanceEnum(class_name,0,nullptr,&enumerator))) {
                IWbemClassObject* objects[20]{};
                ULONG count = 0;
                while (SUCCEEDED(enumerator->Next(10000,20,objects,&count)) && count != 0) {
                    for (ULONG i = 0; i < count; ++i) {
                        VARIANT id;
                        VariantInit(&id);
                        if (SUCCEEDED(objects[i]->Get(L"DeviceID",0,&id,nullptr,nullptr)) &&
                            id.vt == VT_BSTR && id.bstrVal != nullptr && wcsstr(id.bstrVal,L"IG_")) {
                            unsigned vendor = 0, device = 0;
                            const wchar_t* vid = wcsstr(id.bstrVal,L"VID_");
                            const wchar_t* pid = wcsstr(id.bstrVal,L"PID_");
                            if (vid) swscanf(vid,L"VID_%4X",&vendor);
                            if (pid) swscanf(pid,L"PID_%4X",&device);
                            if (MAKELONG(vendor,device) == product.Data1) result = true;
                        }
                        VariantClear(&id);
                        objects[i]->Release();
                    }
                    if (result) break;
                }
                enumerator->Release();
            }
            SysFreeString(class_name);
            services->Release();
        }
        SysFreeString(root);
        locator->Release();
    }
    if (SUCCEEDED(initialized)) CoUninitialize();
    return result;
}

BOOL CALLBACK select_joystick(const DIDEVICEINSTANCEW* instance, void*) {
    if (is_xinput_device(instance->guidProduct)) return DIENUM_CONTINUE;
    if (g_joystick != nullptr) return DIENUM_STOP;
    g_direct_input->CreateDevice(instance->guidInstance,&g_joystick,nullptr);
    return DIENUM_CONTINUE;
}

BOOL CALLBACK set_axis_range(const DIDEVICEOBJECTINSTANCEW* object, void*) {
    if ((object->dwType & DIDFT_AXIS) != 0) {
        DIPROPRANGE range{{sizeof(DIPROPRANGE),sizeof(DIPROPHEADER),object->dwType,DIPH_BYID},-1000,1000};
        if (FAILED(g_joystick->SetProperty(DIPROP_RANGE,&range.diph))) return DIENUM_STOP;
    }
    return DIENUM_CONTINUE;
}

bool poll_joystick(DIJOYSTATE2& state, int attempts) {
    if (g_joystick == nullptr) return false;
    if (FAILED(g_joystick->Poll())) {
        HRESULT acquired = g_joystick->Acquire();
        for (int i = 0; acquired == DIERR_INPUTLOST && i < attempts; ++i)
            acquired = g_joystick->Acquire();
        return false;
    }
    return SUCCEEDED(g_joystick->GetDeviceState(sizeof(state),&state));
}

uint32_t xinput_buttons(const XINPUT_GAMEPAD& pad) {
    uint32_t buttons = pad.wButtons;
    if (pad.bLeftTrigger >= 30) buttons |= 0x10000;
    if (pad.bRightTrigger >= 30) buttons |= 0x20000;
    return buttons;
}
}

int input_devices_init() {
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    const HWND window = static_cast<HWND>(gfx_native_window());
    g_input_window = window;
    HRESULT result = DirectInput8Create(instance,DIRECTINPUT_VERSION,IID_IDirectInput8W,
                                        reinterpret_cast<void**>(&g_direct_input),nullptr);
    if (FAILED(result)) {
        g_direct_input = nullptr;
        storage_log("DirectInput \x82\xaa\x8e\x67\x97\x70\x82\xc5\x82\xab\x82\xdc\x82\xb9\x82\xf1");
        return -1;
    }
    result = g_direct_input->CreateDevice(GUID_SysKeyboard,&g_keyboard,nullptr);
    if (FAILED(result)) {
        if (g_direct_input != nullptr) {
            g_direct_input->Release();
            g_direct_input = nullptr;
        }
        storage_log("DirectInput \x82\xaa\x8e\x67\x97\x70\x82\xc5\x82\xab\x82\xdc\x82\xb9\x82\xf1");
        return -1;
    }
    result = g_keyboard->SetDataFormat(&c_dfDIKeyboard);
    if (FAILED(result)) {
        if (g_keyboard != nullptr) {
            g_keyboard->Release();
            g_keyboard = nullptr;
        }
        if (g_direct_input != nullptr) {
            g_direct_input->Release();
            g_direct_input = nullptr;
        }
        storage_log("DirectInput SetDataFormat \x82\xaa\x8e\x67\x97\x70\x82\xc5\x82\xab\x82\xdc\x82\xb9\x82\xf1");
        return -1;
    }
    result = g_keyboard->SetCooperativeLevel(g_input_window,
        DISCL_NONEXCLUSIVE | DISCL_FOREGROUND | DISCL_NOWINKEY);
    if (FAILED(result)) {
        if (g_keyboard != nullptr) {
            g_keyboard->Release();
            g_keyboard = nullptr;
        }
        if (g_direct_input != nullptr) {
            g_direct_input->Release();
            g_direct_input = nullptr;
        }
        storage_log("DirectInput SetCooperativeLevel \x82\xaa\x8e\x67\x97\x70\x82\xc5\x82\xab\x82\xdc\x82\xb9\x82\xf1");
        return -1;
    }
    g_keyboard->Acquire(); // 475187: ignore this result and continue discovery.
    storage_log("DirectInput \x82\xcd\x90\xb3\x8f\xed\x82\xc9\x8f\x89\x8a\xfa\x89\xbb\x82\xb3\x82\xea\x82\xdc\x82\xb5\x82\xbd");
    g_direct_input->EnumDevices(DI8DEVCLASS_GAMECTRL,select_joystick,nullptr,DIEDFL_ATTACHEDONLY);
    if (g_joystick == nullptr) return 0;
    g_joystick->SetDataFormat(&c_dfDIJoystick2);
    g_joystick->SetCooperativeLevel(g_input_window,DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
    DIDEVCAPS capabilities{sizeof(DIDEVCAPS)};
    g_joystick->GetCapabilities(&capabilities);
    g_joystick->EnumObjects(set_axis_range,nullptr,DIDFT_ALL);
    return 0;
}

void input_set_application_active(bool active) { g_application_active = active; }

int input_read_keyboard(uint8_t* keys) {
    // 467740: focus selects DI; inactivity returns an empty buffer, not VK input.
    std::memset(keys,0,256);
    if (!g_application_active) return 0;
    const HRESULT result = g_keyboard->GetDeviceState(256,keys);
    if (result != DI_OK) g_keyboard->Acquire(); // Once, without rereading.
    return 1;
}

void input_devices_refresh() {
    // 00475380: refresh on title entry; a failed poll releases this device so
    // the next title entry can select another attached non-XInput controller.
    if (g_joystick != nullptr) {
        if (FAILED(g_joystick->Poll())) {
            g_joystick->Unacquire();
            g_joystick->Release();
            g_joystick = nullptr;
        }
        return;
    }
    if (g_direct_input == nullptr) return;
    g_direct_input->EnumDevices(DI8DEVCLASS_GAMECTRL,select_joystick,nullptr,DIEDFL_ATTACHEDONLY);
    if (g_joystick == nullptr) return;
    g_joystick->Acquire();
    g_joystick->SetDataFormat(&c_dfDIJoystick2);
    g_joystick->SetCooperativeLevel(g_input_window,DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
    DIDEVCAPS capabilities{sizeof(DIDEVCAPS)};
    g_joystick->GetCapabilities(&capabilities);
    g_joystick->EnumObjects(set_axis_range,nullptr,DIDFT_ALL);
}

void input_devices_shutdown() {
    if (g_joystick != nullptr) {
        g_joystick->Unacquire();
        g_joystick->Release();
        g_joystick = nullptr;
    }
    if (g_direct_input != nullptr) {
        g_direct_input->Release();
        g_direct_input = nullptr;
    }
}

int input_device_kind() { return g_device; }

int input_sample_config_button() {
    // 004019f0: keyboard wins, then all four XInput pads, then 32 DI buttons.
    BYTE keyboard[256]{};
    GetKeyboardState(keyboard);
    for (uint8_t key : kKeys) {
        if (keyboard[key] & 0x80) { g_device = 2; return key; }
    }
    uint32_t buttons = 0;
    for (DWORD i = 0; i < 4; ++i) {
        XINPUT_STATE state{};
        if (XInputGetState(i,&state) == ERROR_SUCCESS) buttons |= xinput_buttons(state.Gamepad);
    }
    for (int i = 0; i < 12; ++i) {
        if (buttons & kButtons[i]) { g_device = 0; return i; }
    }
    DIJOYSTATE2 joystick{};
    if (poll_joystick(joystick,10)) {
        for (int i = 0; i < 32; ++i) {
            if (joystick.rgbButtons[i] != 0) {
                g_device = 1;
                // 00447700 scans only the first 31 sampled DI buttons.
                return i < 31 ? i : -1;
            }
        }
    }
    return -1;
}

uint32_t input_sample_device() {
    const auto* mappings = reinterpret_cast<const int16_t*>(storage_config().data + 4);
    uint32_t bits = 0;
    for (DWORD i = 0; i < 4; ++i) {
        XINPUT_STATE state{};
        if (XInputGetState(i,&state) != ERROR_SUCCESS) continue;
        uint32_t buttons = xinput_buttons(state.Gamepad);
        if (state.Gamepad.sThumbLY > 7848) buttons |= 1;
        if (state.Gamepad.sThumbLY < -7848) buttons |= 2;
        if (state.Gamepad.sThumbLX > 7848) buttons |= 8;
        if (state.Gamepad.sThumbLX < -7848) buttons |= 4;
        bits |= (buttons & 15) << 4;
        for (int j : {0,1,2,3,8,9})
            if (buttons & kButtons[mappings[10 + j]]) bits |= kActions[j];
    }
    if (bits != 0) g_device = 0;
    uint32_t previous = bits;
    // 401c50/401c88: activation gates VK sampling independently of the DI keyboard.
    if (g_application_active) {
        BYTE keyboard[256]{};
        GetKeyboardState(keyboard);
        for (int j : {0,1,2,3,8,9})
            if (keyboard[mappings[20 + j]] & 0x80) bits |= kActions[j];
        if ((keyboard[VK_UP] | keyboard[VK_NUMPAD8]) & 0x80) bits |= ACTION_UP;
        if ((keyboard[VK_DOWN] | keyboard[VK_NUMPAD2]) & 0x80) bits |= ACTION_DOWN;
        if ((keyboard[VK_LEFT] | keyboard[VK_NUMPAD4]) & 0x80) bits |= ACTION_LEFT;
        if ((keyboard[VK_RIGHT] | keyboard[VK_NUMPAD6]) & 0x80) bits |= ACTION_RIGHT;
        if (keyboard[VK_NUMPAD1] & 0x80) bits |= ACTION_DOWN | ACTION_LEFT;
        if (keyboard[VK_NUMPAD3] & 0x80) bits |= ACTION_DOWN | ACTION_RIGHT;
        if (keyboard[VK_NUMPAD7] & 0x80) bits |= ACTION_UP | ACTION_LEFT;
        if (keyboard[VK_NUMPAD9] & 0x80) bits |= ACTION_UP | ACTION_RIGHT;
        if (keyboard[VK_RETURN] & 0x80) bits |= ACTION_MENU_OK;
        if ((keyboard['R'] | keyboard[VK_END]) & 0x80) bits |= 0x200000;
        if ((keyboard['P'] | keyboard[VK_HOME]) & 0x80) bits |= ACTION_SNAPSHOT;
        if (bits != previous) g_device = 2;
    }
    previous = bits;
    DIJOYSTATE2 joystick{};
    if (poll_joystick(joystick,400)) {
        for (int j : {0,1,2,3,8,9})
            if (mappings[j] >= 0 && (joystick.rgbButtons[mappings[j]] & 0x80)) bits |= kActions[j];
        const auto* thresholds = reinterpret_cast<const int16_t*>(storage_config().data + 0x40);
        if (joystick.lX < -int(thresholds[0])) bits |= ACTION_LEFT;
        if (joystick.lX > thresholds[0]) bits |= ACTION_RIGHT;
        if (joystick.lY < -int(thresholds[1])) bits |= ACTION_UP;
        if (joystick.lY > thresholds[1]) bits |= ACTION_DOWN;
        if (bits != previous) g_device = 1;
    }
    return bits;
}
