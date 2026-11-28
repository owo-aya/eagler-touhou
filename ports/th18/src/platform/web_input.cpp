#include "platform/web_input.h"
#include "../../portable/input/TouchController.hpp"
#include "core/input.h"
#include "player/player.h"
#include "presentation/msg.h"
#include "replay/replay.h"
#include "stage/session.h"
#include "stage/stage.h"
#include <SDL3/SDL.h>
#include <emscripten.h>

namespace {
touhou::input::TouchController touch;
touhou::input::TouchSample snapshot;
bool enabled = false, always_hitbox = false;

touhou::input::TouchState player_state() {
    touhou::input::TouchState state;
    if (!stage_session() || !stage_session_started() || (stage_session_flags() & 0x10) || stage::shop_active())
        return state;
    if (replay_mode() == ReplayMode::Playback) {
        state.context = 3;
        return state;
    }
    state.context = msg_active() ? 2 : 1;
    if (g_player && g_player->state == 1 && !(g_player->flags_4779c & 0x180)) {
        state.ready = true;
        state.instance = static_cast<int>(reinterpret_cast<uintptr_t>(g_player));
        state.x = g_player->x;
        state.y = g_player->y;
        state.fast = float(g_player->speed_normal) / 128;
        state.slow = float(g_player->speed_focus) / 128;
    }
    // 45b170 bounds the player centre after the 1/128-pixel movement step.
    state.min_x = -184; state.max_x = 184;
    state.min_y = 32; state.max_y = 432;
    return state;
}
}

extern "C" EMSCRIPTEN_KEEPALIVE void th18_touch_config(int on, int mode, int sensitivity,
                                                        int two_fingers, int double_tap, int hitbox) {
    enabled = touch.enabled = on != 0;
    always_hitbox = hitbox != 0;
    touch.mode = mode;
    touch.unlimited = mode == 1;
    touch.sensitivity = float(sensitivity) / 100;
    touch.two_finger = two_fingers != 0;
    touch.double_tap = double_tap != 0;
}

extern "C" EMSCRIPTEN_KEEPALIVE void th18_touch_controls(int fire, int focus, uint32_t bomb,
        uint32_t escape, int x, int y, int sensitivity) {
    touch.sensitivity = float(sensitivity) / 100;
    touch.controls(fire != 0, focus != 0, bomb, escape, float(x), float(y));
}

extern "C" EMSCRIPTEN_KEEPALIVE void th18_touch_pointer(int type, int id, float x, float y) {
    if (enabled) touch.pointer(type, id, x, y, SDL_GetTicks(), player_state(),
                               (input_state().held & ACTION_SLOW) != 0);
}

extern "C" EMSCRIPTEN_KEEPALIVE void th18_touch_cancel() {
    touch.reset();
    touch.focus = false;
    touch.stick_x = touch.stick_y = 0;
    snapshot = {};
}

uint32_t web_touch_sample(uint32_t held) {
    if (!enabled) return 0;
    snapshot = touch.sample(player_state(), SDL_GetTicks(), (held & ACTION_SLOW) != 0,
        (held & (ACTION_UP | ACTION_DOWN | ACTION_LEFT | ACTION_RIGHT)) != 0);
    uint32_t bits = 0;
    constexpr int vk[] = {90, 88, 16, 27, 38, 40, 37, 39, 17};
    constexpr uint32_t action[] = {ACTION_SHOT, ACTION_BOMB, ACTION_SLOW, ACTION_MENU_CANCEL,
        ACTION_UP, ACTION_DOWN, ACTION_LEFT, ACTION_RIGHT, 0x200};
    for (size_t i = 0; i < sizeof(vk) / sizeof(*vk); ++i)
        if (snapshot.keys[vk[i]]) bits |= action[i];
    return bits;
}

bool web_touch_velocity(int32_t& dx, int32_t& dy, bool focused) {
    if (!enabled || !snapshot.motion) return false;
    float x = (snapshot.x - g_player->x) * 128;
    float y = (snapshot.y - g_player->y) * 128;
    const float length = std::hypot(x, y);
    if (snapshot.motion == 1 && length > 0) {
        const float limit = float(focused ? g_player->speed_focus : g_player->speed_normal);
        const float scale = std::min(1.0f, limit / length);
        x *= scale; y *= scale;
    }
    const auto vx = static_cast<int32_t>(x);
    const auto vy = static_cast<int32_t>(y);
    if (vx == dx && vy == dy) return false;
    dx = vx; dy = vy;
    return true;
}

bool web_always_hitbox() { return always_hitbox; }
