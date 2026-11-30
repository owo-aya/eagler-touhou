#include <SDL3/SDL.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include "platform/web_input.h"
#endif
#include <atomic>
#include <cstring>
#include <initializer_list>

#include "core/input.h"
#include "dev/compare.h"
#include "platform/input.h"
#include "storage/storage.h"

namespace {
std::atomic<bool> active;
std::atomic<bool> refresh_requested;
int device;
SDL_Gamepad* gamepads[4]{};
SDL_Joystick* joystick;
SDL_Joystick* developer_gamepad;
SDL_JoystickID developer_gamepad_id;
constexpr uint32_t actions[]={ACTION_SHOT,ACTION_BOMB,ACTION_SLOW,ACTION_MENU_CANCEL,
    0,0,0,0,ACTION_CARD,ACTION_CARD_CYCLE};
constexpr uint32_t buttons[]={0x1000,0x2000,0x4000,0x8000,0x100,0x200,
    0x10000,0x20000,0x40,0x80,0x10,0x20,0,0,0,0,0,0,0,0};
constexpr uint8_t config_keys[]={1,2,4,5,6,8,9,16,17,18,27,32,33,34,35,36,45,46,
    48,49,50,51,52,53,54,55,56,57,
    65,66,67,68,69,70,71,72,73,74,75,76,77,78,79,80,81,82,83,84,85,86,87,88,89,90,
    186,187,188,189,190,191,192,219,220,221,222,223,226};

bool key_down(int key) {
    const bool* state=SDL_GetKeyboardState(nullptr);
    if(key>='A'&&key<='Z')return state[SDL_GetScancodeFromKey(SDLK_A+key-'A',nullptr)];
    if(key>='0'&&key<='9')return state[SDL_GetScancodeFromKey(SDLK_0+key-'0',nullptr)];
    if(key>=0x70&&key<=0x7b)return state[SDL_SCANCODE_F1+key-0x70];
    if(key>=0x7c&&key<=0x87)return state[SDL_SCANCODE_F13+key-0x7c];
    if(key>=0x61&&key<=0x69)return state[SDL_SCANCODE_KP_1+key-0x61];
    switch(key) {
    case 1:return SDL_GetMouseState(nullptr,nullptr)&SDL_BUTTON_LMASK;
    case 2:return SDL_GetMouseState(nullptr,nullptr)&SDL_BUTTON_RMASK;
    case 4:return SDL_GetMouseState(nullptr,nullptr)&SDL_BUTTON_MMASK;
    case 5:return SDL_GetMouseState(nullptr,nullptr)&SDL_BUTTON_X1MASK;
    case 6:return SDL_GetMouseState(nullptr,nullptr)&SDL_BUTTON_X2MASK;
    case 8:return state[SDL_SCANCODE_BACKSPACE];
    case 9:return state[SDL_SCANCODE_TAB];
    case 13:return state[SDL_SCANCODE_RETURN]||state[SDL_SCANCODE_KP_ENTER];
    case 16:return state[SDL_SCANCODE_LSHIFT]||state[SDL_SCANCODE_RSHIFT];
    case 17:return state[SDL_SCANCODE_LCTRL]||state[SDL_SCANCODE_RCTRL];
    case 18:return state[SDL_SCANCODE_LALT]||state[SDL_SCANCODE_RALT];
    case 27:return state[SDL_SCANCODE_ESCAPE];
    case 32:return state[SDL_SCANCODE_SPACE];
    case 33:return state[SDL_SCANCODE_PAGEUP];
    case 34:return state[SDL_SCANCODE_PAGEDOWN];
    case 35:return state[SDL_SCANCODE_END];
    case 36:return state[SDL_SCANCODE_HOME];
    case 37:return state[SDL_SCANCODE_LEFT];
    case 38:return state[SDL_SCANCODE_UP];
    case 39:return state[SDL_SCANCODE_RIGHT];
    case 40:return state[SDL_SCANCODE_DOWN];
    case 45:return state[SDL_SCANCODE_INSERT];
    case 46:return state[SDL_SCANCODE_DELETE];
    case 0x60:return state[SDL_SCANCODE_KP_0];
    case 0x6a:return state[SDL_SCANCODE_KP_MULTIPLY];
    case 0x6b:return state[SDL_SCANCODE_KP_PLUS];
    case 0x6d:return state[SDL_SCANCODE_KP_MINUS];
    case 0x6e:return state[SDL_SCANCODE_KP_PERIOD];
    case 0x6f:return state[SDL_SCANCODE_KP_DIVIDE];
    case 186:return state[SDL_GetScancodeFromKey(SDLK_SEMICOLON,nullptr)];
    case 187:return state[SDL_GetScancodeFromKey(SDLK_EQUALS,nullptr)];
    case 188:return state[SDL_GetScancodeFromKey(SDLK_COMMA,nullptr)];
    case 189:return state[SDL_GetScancodeFromKey(SDLK_MINUS,nullptr)];
    case 190:return state[SDL_GetScancodeFromKey(SDLK_PERIOD,nullptr)];
    case 191:return state[SDL_GetScancodeFromKey(SDLK_SLASH,nullptr)];
    case 192:return state[SDL_GetScancodeFromKey(SDLK_GRAVE,nullptr)];
    case 219:return state[SDL_GetScancodeFromKey(SDLK_LEFTBRACKET,nullptr)];
    case 220:return state[SDL_GetScancodeFromKey(SDLK_BACKSLASH,nullptr)];
    case 221:return state[SDL_GetScancodeFromKey(SDLK_RIGHTBRACKET,nullptr)];
    case 222:return state[SDL_GetScancodeFromKey(SDLK_APOSTROPHE,nullptr)];
    case 223:return state[SDL_SCANCODE_GRAVE];
    case 226:return state[SDL_SCANCODE_NONUSBACKSLASH];
    default:return false;
    }
}

uint32_t gamepad_buttons(SDL_Gamepad* pad) {
    constexpr SDL_GamepadButton map[]={SDL_GAMEPAD_BUTTON_SOUTH,SDL_GAMEPAD_BUTTON_EAST,
        SDL_GAMEPAD_BUTTON_WEST,SDL_GAMEPAD_BUTTON_NORTH,SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
        SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,SDL_GAMEPAD_BUTTON_LEFT_STICK,SDL_GAMEPAD_BUTTON_RIGHT_STICK,
        SDL_GAMEPAD_BUTTON_START,SDL_GAMEPAD_BUTTON_BACK};
    constexpr uint32_t masks[]={0x1000,0x2000,0x4000,0x8000,0x100,0x200,0x40,0x80,0x10,0x20};
    uint32_t bits=0;
    for(int i=0;i<10;++i)if(SDL_GetGamepadButton(pad,map[i]))bits|=masks[i];
    // XInput reports triggers on 0..255; keep its inclusive threshold of 30.
    if(SDL_GetGamepadAxis(pad,SDL_GAMEPAD_AXIS_LEFT_TRIGGER)*255/32767>=30)bits|=0x10000;
    if(SDL_GetGamepadAxis(pad,SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)*255/32767>=30)bits|=0x20000;
    if(SDL_GetGamepadButton(pad,SDL_GAMEPAD_BUTTON_DPAD_UP)||SDL_GetGamepadAxis(pad,SDL_GAMEPAD_AXIS_LEFTY)<-7848)bits|=1;
    if(SDL_GetGamepadButton(pad,SDL_GAMEPAD_BUTTON_DPAD_DOWN)||SDL_GetGamepadAxis(pad,SDL_GAMEPAD_AXIS_LEFTY)>7848)bits|=2;
    if(SDL_GetGamepadButton(pad,SDL_GAMEPAD_BUTTON_DPAD_LEFT)||SDL_GetGamepadAxis(pad,SDL_GAMEPAD_AXIS_LEFTX)<-7848)bits|=4;
    if(SDL_GetGamepadButton(pad,SDL_GAMEPAD_BUTTON_DPAD_RIGHT)||SDL_GetGamepadAxis(pad,SDL_GAMEPAD_AXIS_LEFTX)>7848)bits|=8;
    return bits;
}

// Only the main thread opens, samples and closes these handles. Title loading
// and hotplug callbacks request a rescan before the next device read.
void refresh_devices_if_requested() {
    if (!refresh_requested.exchange(false)) return;
    for(auto& pad:gamepads)if(pad&&!SDL_GamepadConnected(pad)){SDL_CloseGamepad(pad);pad=nullptr;}
    if(joystick&&!SDL_JoystickConnected(joystick)){SDL_CloseJoystick(joystick);joystick=nullptr;}
    int count=0;auto* ids=SDL_GetJoysticks(&count);
    for(int i=0;i<count;++i) {
        if(SDL_IsGamepad(ids[i])) {
            bool opened=false;for(auto* pad:gamepads)if(pad&&SDL_GetGamepadID(pad)==ids[i])opened=true;
            if(!opened)for(auto& pad:gamepads)if(!pad){pad=SDL_OpenGamepad(ids[i]);break;}
        } else if(!joystick)joystick=SDL_OpenJoystick(ids[i]);
    }
    SDL_free(ids);
}
} // namespace

int input_devices_init() {
    input_devices_refresh();
    refresh_devices_if_requested();
    return 0;
}
void input_set_application_active(bool value) {active=value;}
int input_device_kind() {return device;}
void input_devices_refresh() {refresh_requested.store(true);}

void input_devices_shutdown() {
    for(auto& pad:gamepads)if(pad){SDL_CloseGamepad(pad);pad=nullptr;}
    if(joystick){SDL_CloseJoystick(joystick);joystick=nullptr;}
    if(developer_gamepad){SDL_CloseJoystick(developer_gamepad);SDL_DetachVirtualJoystick(developer_gamepad_id);developer_gamepad=nullptr;}
}

int input_read_keyboard(uint8_t* keys) {
    std::memset(keys,0,256);
    if(!active)return 0;
    // Preserve the DirectInput scan-code buffer consumed by secret sequences
    // and Practice's number-row life selection.
    constexpr SDL_Scancode scans[]={SDL_SCANCODE_UNKNOWN,SDL_SCANCODE_ESCAPE,
        SDL_SCANCODE_1,SDL_SCANCODE_2,SDL_SCANCODE_3,SDL_SCANCODE_4,SDL_SCANCODE_5,
        SDL_SCANCODE_6,SDL_SCANCODE_7,SDL_SCANCODE_8,SDL_SCANCODE_9,SDL_SCANCODE_0,
        SDL_SCANCODE_MINUS,SDL_SCANCODE_EQUALS,SDL_SCANCODE_BACKSPACE,SDL_SCANCODE_TAB,
        SDL_SCANCODE_Q,SDL_SCANCODE_W,SDL_SCANCODE_E,SDL_SCANCODE_R,SDL_SCANCODE_T,
        SDL_SCANCODE_Y,SDL_SCANCODE_U,SDL_SCANCODE_I,SDL_SCANCODE_O,SDL_SCANCODE_P,
        SDL_SCANCODE_LEFTBRACKET,SDL_SCANCODE_RIGHTBRACKET,SDL_SCANCODE_RETURN,SDL_SCANCODE_LCTRL,
        SDL_SCANCODE_A,SDL_SCANCODE_S,SDL_SCANCODE_D,SDL_SCANCODE_F,SDL_SCANCODE_G,
        SDL_SCANCODE_H,SDL_SCANCODE_J,SDL_SCANCODE_K,SDL_SCANCODE_L,SDL_SCANCODE_SEMICOLON,
        SDL_SCANCODE_APOSTROPHE,SDL_SCANCODE_GRAVE,SDL_SCANCODE_LSHIFT,SDL_SCANCODE_BACKSLASH,
        SDL_SCANCODE_Z,SDL_SCANCODE_X,SDL_SCANCODE_C,SDL_SCANCODE_V,SDL_SCANCODE_B,
        SDL_SCANCODE_N,SDL_SCANCODE_M,SDL_SCANCODE_COMMA,SDL_SCANCODE_PERIOD,SDL_SCANCODE_SLASH,
        SDL_SCANCODE_RSHIFT,SDL_SCANCODE_KP_MULTIPLY,SDL_SCANCODE_LALT,SDL_SCANCODE_SPACE};
    const bool* state=SDL_GetKeyboardState(nullptr);
    for(unsigned i=1;i<sizeof(scans)/sizeof(scans[0]);++i)keys[i]=state[scans[i]]?0x80:0;
    return 1;
}

int input_sample_config_button() {
    refresh_devices_if_requested();
    for(auto key:config_keys)if(key_down(key)){device=2;return key;}
    uint32_t held=0;for(auto* pad:gamepads)if(pad)held|=gamepad_buttons(pad);
    for(int i=0;i<12;++i)if(held&buttons[i]){device=0;return i;}
    if(joystick)for(int i=0;i<SDL_GetNumJoystickButtons(joystick)&&i<32;++i)
        if(SDL_GetJoystickButton(joystick,i)){device=1;return i<31?i:-1;}
    return -1;
}

uint32_t input_sample_device() {
    if(compare_device_input()) {
        if(!developer_gamepad) {
            SDL_VirtualJoystickDesc description;SDL_INIT_INTERFACE(&description);
            description.type=SDL_JOYSTICK_TYPE_GAMEPAD;
            description.naxes=SDL_GAMEPAD_AXIS_COUNT;description.nbuttons=SDL_GAMEPAD_BUTTON_COUNT;
            description.axis_mask=(1u<<SDL_GAMEPAD_AXIS_COUNT)-1;
            description.button_mask=(1u<<SDL_GAMEPAD_BUTTON_COUNT)-1;
            description.name="TH18 command controller";
            developer_gamepad_id=SDL_AttachVirtualJoystick(&description);
            developer_gamepad=SDL_OpenJoystick(developer_gamepad_id);
            input_devices_refresh();
        }
        constexpr SDL_GamepadButton map[]={SDL_GAMEPAD_BUTTON_SOUTH,SDL_GAMEPAD_BUTTON_EAST,
            SDL_GAMEPAD_BUTTON_WEST,SDL_GAMEPAD_BUTTON_NORTH,SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
            SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,SDL_GAMEPAD_BUTTON_LEFT_STICK,SDL_GAMEPAD_BUTTON_RIGHT_STICK,
            SDL_GAMEPAD_BUTTON_START,SDL_GAMEPAD_BUTTON_BACK,SDL_GAMEPAD_BUTTON_DPAD_UP,
            SDL_GAMEPAD_BUTTON_DPAD_DOWN,SDL_GAMEPAD_BUTTON_DPAD_LEFT,SDL_GAMEPAD_BUTTON_DPAD_RIGHT};
        constexpr uint32_t masks[]={0x1000,0x2000,0x4000,0x8000,0x100,0x200,0x40,0x80,0x10,0x20,1,2,4,8};
        const auto held=compare_gamepad_buttons();
        for(int i=0;i<14;++i)SDL_SetJoystickVirtualButton(developer_gamepad,map[i],(held&masks[i])!=0);
        SDL_SetJoystickVirtualAxis(developer_gamepad,SDL_GAMEPAD_AXIS_LEFTX,Sint16(compare_gamepad_axis(0)));
        SDL_SetJoystickVirtualAxis(developer_gamepad,SDL_GAMEPAD_AXIS_LEFTY,Sint16(compare_gamepad_axis(1)));
        SDL_SetJoystickVirtualAxis(developer_gamepad,SDL_GAMEPAD_AXIS_LEFT_TRIGGER,(held&0x10000)?32767:-32768);
        SDL_SetJoystickVirtualAxis(developer_gamepad,SDL_GAMEPAD_AXIS_RIGHT_TRIGGER,(held&0x20000)?32767:-32768);
        SDL_UpdateJoysticks();
    }
    refresh_devices_if_requested();
    const auto* mappings=reinterpret_cast<const int16_t*>(storage_config().data+4);
    uint32_t bits=0;
    int host_pad=-1;
#ifdef __EMSCRIPTEN__
    host_pad=EM_ASM_INT({ return globalThis.__eaglerGamepadInputBridge?.sample(0) ?? -1; });
    if(host_pad>=0) {
        constexpr uint32_t mapped[]={ACTION_SHOT,ACTION_BOMB,ACTION_SLOW,ACTION_MENU_CANCEL,
            ACTION_UP,ACTION_DOWN,ACTION_LEFT,ACTION_RIGHT,0x200,ACTION_MENU_OK,ACTION_CARD,0x200000};
        for(unsigned i=0;i<sizeof(mapped)/sizeof(*mapped);++i)
            if(host_pad&(1<<i))bits|=mapped[i];
    }
#endif
    if(host_pad<0)for(auto* pad:gamepads)if(pad){const auto held=gamepad_buttons(pad);bits|=(held&15)<<4;
        for(int j:{0,1,2,3,8,9})if(held&buttons[mappings[10+j]])bits|=actions[j];}
    if(bits)device=0;
    uint32_t previous=bits;
    if(active) {
        for(int j:{0,1,2,3,8,9})if(key_down(mappings[20+j]))bits|=actions[j];
        if(key_down(38)||key_down(0x68))bits|=ACTION_UP;
        if(key_down(40)||key_down(0x62))bits|=ACTION_DOWN;
        if(key_down(37)||key_down(0x64))bits|=ACTION_LEFT;
        if(key_down(39)||key_down(0x66))bits|=ACTION_RIGHT;
        if(key_down(0x61))bits|=ACTION_DOWN|ACTION_LEFT;
        if(key_down(0x63))bits|=ACTION_DOWN|ACTION_RIGHT;
        if(key_down(0x67))bits|=ACTION_UP|ACTION_LEFT;
        if(key_down(0x69))bits|=ACTION_UP|ACTION_RIGHT;
        if(key_down(13))bits|=ACTION_MENU_OK;
        if(key_down('R')||key_down(35))bits|=0x200000;
        if(key_down('P')||key_down(36))bits|=ACTION_SNAPSHOT;
        if(bits!=previous)device=2;
    }
    previous=bits;
    if(joystick && host_pad<0) {
        for(int j:{0,1,2,3,8,9})if(mappings[j]>=0&&SDL_GetJoystickButton(joystick,mappings[j]))bits|=actions[j];
        const auto* thresholds=reinterpret_cast<const int16_t*>(storage_config().data+0x40);
        const int x=SDL_GetJoystickAxis(joystick,0)*1000/32767,y=SDL_GetJoystickAxis(joystick,1)*1000/32767;
        if(x<-int(thresholds[0]))bits|=ACTION_LEFT;
        if(x>thresholds[0])bits|=ACTION_RIGHT;
        if(y<-int(thresholds[1]))bits|=ACTION_UP;
        if(y>thresholds[1])bits|=ACTION_DOWN;
        if(bits!=previous)device=1;
    }
#ifdef __EMSCRIPTEN__
    bits|=web_touch_sample(bits);
#endif
    return bits;
}
