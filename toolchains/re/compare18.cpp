#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <stdexcept>
#include <conio.h>
#include <xmmintrin.h>
#include "../../ports/th18/src/dev/compare_fields.h"
#include "th18_layout.h"
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "advapi32.lib")

namespace {
struct InputStep { uint32_t tick, bits; };
struct Options {
    std::wstring original, candidate, game, original_user, candidate_user, load, save;
    uint32_t seed = 0x1234, limit = 0;
    bool batch = false, observe = false, fast = false, live = false, offscreen = false;
    bool display_60hz = false;
    bool export_replay_frames = false;
    bool candidate_trace_only = false;
    bool candidate_thprac = false;
    std::vector<InputStep> steps;
};
struct Hook { uint32_t address; uint8_t byte; ComparePhase phase; };
constexpr uint32_t kFastPresentParameters = 0x473b98;
constexpr uint32_t kSchedulerChoice = 0x471a9e;
constexpr uint32_t kAfterGetAdapterDisplayMode = 0x473e41;
constexpr uint32_t kAfterGetDeviceCapsVrefresh = 0x473d27;
struct Original {
    PROCESS_INFORMATION process{};
    HWND window = nullptr;
    std::map<DWORD, HANDLE> threads;
    std::vector<Hook> hooks;
    DEBUG_EVENT pending{};
    Hook* stepping = nullptr;
    DWORD stepping_thread = 0;
    bool stepping_tf = false;
    DWORD held_thread = 0;
    std::vector<std::pair<Hook*, DWORD>> deferred;
    DWORD stage_loader = 0, ui_loader = 0;
    bool loader_parked = false, ui_loader_parked = false;
    bool upload_active = false, main_parked = false;
    CONTEXT upload_context{};
    std::vector<HANDLE> suspended;
    bool held = false, input_seen = false, started = false, exited = false;
    uint32_t tick = 0, bits = 0;
};
Options options;
Original original;
uint8_t saved_scheduler_choice[6];
PROCESS_INFORMATION candidate{};
HANDLE ready, resume, mapping;
CompareChannel* channel;
Snapshot previous_original{}, previous_candidate{}, current_original{}, current_candidate{};
bool have_previous;
int focus_shot = -1;
CompareHoming native_homing;
uint32_t native_homing_attack;
bool homing_armed;
constexpr uint32_t homing_sites[] = {0x45f893, 0x45f929, 0x45f98c, 0x45f996};
CompareVisualRng native_visual_rng;
bool visual_rng_armed, visual_rng_active;
uint32_t visual_rng_phase;
constexpr uint32_t visual_rng_sites[] = {0x402740, 0x4026d0, 0x4012e0};
CompareCancel native_cancel;
bool cancel_armed, cancel_active;
uint32_t cancel_source = 1;
constexpr uint32_t cancel_sites[] = {0x4290e0, 0x4212ec, 0x421333, 0x449010, 0x44907d};
void cancel_lines(uint32_t boundary);
struct NativeLaserBirth { CompareLaserBirth value; uint32_t seen; };
std::map<uint32_t, NativeLaserBirth> native_laser_births;
bool laser_birth_armed, laser_birth_active;
constexpr uint32_t laser_birth_site = 0x4490d0;
bool border_armed;
constexpr uint32_t border_sites[] = {
    0x43926c, 0x439270, 0x439279, 0x43928f, 0x439299, 0x4392e8, 0x4392ed
};
constexpr uint32_t border_spawn_2 = 0x43911b;
constexpr uint32_t border_spawn_3 = 0x43929b;
std::vector<CompareBorderSpawn> native_border_spawns, candidate_border_spawns;
struct BorderSpawnTotals {
    unsigned long long original, candidate, paired;
    unsigned long long count_frames, order, branch, xy, z;
    unsigned long long choices[2][2]; // [original far_selected][candidate far_selected]
} border_spawn_totals;
struct BorderGeometry {
    uint32_t tick, player, label;
    float origin[3], angle, near_xy[2], far_xy[2], direction[2];
    float xy, z_product, total, recomputed_xy, recomputed_total;
    float selected_xy[2], submitted_xy[2];
    char script[14];
    bool far_selected;
};
BorderGeometry border_geometry;
bool border_pending;
FILE* recording;
bool recorded_difference;
int process_result;
volatile LONG interrupted;

BOOL WINAPI interrupt(DWORD) { InterlockedExchange(&interrupted, 1); return TRUE; }
void read(uint32_t address, void* data, size_t size) {
    if (!ReadProcessMemory(original.process.hProcess, reinterpret_cast<void*>(address), data, size, nullptr))
        throw std::runtime_error("ReadProcessMemory address=" + std::to_string(address) + " error=" + std::to_string(GetLastError()));
}
uint32_t word(uint32_t address) { uint32_t result; read(address, &result, 4); return result; }
void capture_border_spawn(uint32_t address, const CONTEXT& ctx) {
    // PUSH has left COMISS's carry flag and the selected vector intact.
    auto& spawn = native_border_spawns.emplace_back();
    spawn.effect = address == border_spawn_2 ? 2 : 3;
    spawn.label = word(ctx.Ebx + 0x2c);
    spawn.far_selected = (ctx.EFlags & 1) == 0;
    std::memcpy(&spawn.x_bits, ctx.ExtendedRegisters + 160, 4);
    std::memcpy(&spawn.y_bits, ctx.ExtendedRegisters + 164, 4);
    spawn.z_bits = ctx.Esi;
}
void capture_border_geometry(uint32_t address, const CONTEXT& ctx) {
    auto& out = border_geometry;
    if (address == 0x43926c) {
        const uint32_t tick = original.tick + 1, label = word(ctx.Esi + 0x80);
        const uint32_t player = current_original.fields[FieldPlayer];
        border_pending = (tick == 66816 && player == 0 && label == 2) ||
                         (tick == 59337 && player == 2 && label == 66065);
        if (!border_pending) return;
        out = {};
        out.tick = tick; out.player = player; out.label = label;
        read(ctx.Esi + 0x54, out.origin, sizeof(out.origin));
        read(ctx.Esi + 0x6c, &out.angle, sizeof(out.angle));
        read(ctx.Esp + 0x28, out.near_xy, sizeof(out.near_xy));
        read(ctx.Esp + 0x1c, out.far_xy, sizeof(out.far_xy));
        read(ctx.Esp + 0x34, out.direction, sizeof(out.direction));
        // MULSS has completed. Observe its result, not either temporary Z operand.
        std::memcpy(&out.z_product, ctx.ExtendedRegisters + 160, 4);
        std::memcpy(&out.xy, ctx.ExtendedRegisters + 176, 4);
        uint32_t mxcsr;
        std::memcpy(&mxcsr, ctx.ExtendedRegisters + 24, 4);
        const uint32_t saved_mxcsr = _mm_getcsr();
        _mm_setcsr(mxcsr);
        const __m128 dx = _mm_sub_ss(_mm_load_ss(out.far_xy), _mm_load_ss(out.origin));
        const __m128 dy = _mm_sub_ss(_mm_load_ss(out.far_xy + 1), _mm_load_ss(out.origin + 1));
        const __m128 x = _mm_mul_ss(dx, _mm_load_ss(out.direction));
        const __m128 y = _mm_mul_ss(dy, _mm_load_ss(out.direction + 1));
        const __m128 xy = _mm_add_ss(y, x);
        _mm_store_ss(&out.recomputed_xy, xy);
        _mm_store_ss(&out.recomputed_total, _mm_add_ss(xy, _mm_load_ss(&out.z_product)));
        _mm_setcsr(saved_mxcsr);
    } else if (border_pending) {
        if (address == 0x439270) {
            std::memcpy(&out.total, ctx.ExtendedRegisters + 176, 4);
        } else if (address == 0x439279 || address == 0x43928f) {
            out.far_selected = address == 0x439279;
        } else if (address == 0x439299) {
            std::memcpy(out.selected_xy, ctx.ExtendedRegisters + 160, sizeof(out.selected_xy));
        } else if (address == 0x4392e8) {
            read(word(ctx.Esp), out.script, sizeof(out.script));
            read(word(ctx.Esp + 4), out.submitted_xy, sizeof(out.submitted_xy));
        } else if (address == 0x4392ed) {
            const uint32_t enemy = word(ctx.Eax + 0x6830);
            float enemy_xy[2]; read(ctx.Eax + 0x12b4, enemy_xy, sizeof(enemy_xy));
            std::printf("BORDER_GEOMETRY tick=%u player=%u laser=%u effect=3 origin=(%.9g,%.9g,%.9g) angle=%.9g near=(%.9g,%.9g) far=(%.9g,%.9g) direction=(%.9g,%.9g)\n",
                out.tick, out.player, out.label, out.origin[0], out.origin[1], out.origin[2], out.angle,
                out.near_xy[0], out.near_xy[1], out.far_xy[0], out.far_xy[1], out.direction[0], out.direction[1]);
            std::printf("BORDER_DOT tick=%u laser=%u xy=%.9g recomputed_xy=%.9g xy_equal=%s z_product=%.9g total=%.9g sum_with_observed_z=%.9g total_equal=%s xy_branch=%s actual_branch=%s\n",
                out.tick, out.label, out.xy, out.recomputed_xy,
                std::memcmp(&out.xy, &out.recomputed_xy, 4) == 0 ? "yes" : "no", out.z_product,
                out.total, out.recomputed_total, std::memcmp(&out.total, &out.recomputed_total, 4) == 0 ? "yes" : "no",
                out.xy >= 1.0f ? "far" : "near", out.far_selected ? "far" : "near");
            std::printf("BORDER_SPAWN tick=%u laser=%u selected=(%.9g,%.9g) submitted=(%.9g,%.9g) enemy=%u script=%.14s enemy_absolute=(%.9g,%.9g)\n",
                out.tick, out.label, out.selected_xy[0], out.selected_xy[1], out.submitted_xy[0], out.submitted_xy[1],
                enemy, out.script, enemy_xy[0], enemy_xy[1]);
            std::fflush(stdout);
            border_pending = false;
        }
    }
}
bool title_load_pending() {
    const uint32_t menu = word(kMenuPointer);
    if (!menu) return false;
    const uint32_t task = word(menu + 8);
    if (task && (word(task + 4) & 2)) return false;
    const uint32_t scene = word(kTitleScenePointer);
    // 464c30 waits for the real signature frames before publishing A8.
    return !scene || word(scene + 0x648) >= 180;
}
void laser_parameters(CompareLaserParameters& out, uint32_t args) {
    read(args, out.fields, 14 * sizeof(uint32_t));
    out.fields[14] = word(args + 0x458); out.fields[15] = word(args + 0x45c);
    for (uint32_t i = out.fields[12]; i < 24; ++i) {
        const uint32_t extra = args + 0x38 + i * 0x2c, type = word(extra + 0x20);
        if (!type) break;
        const uint32_t n = out.extra_count++;
        out.extra_index[n] = i; out.extra_type[n] = type; out.extra_async[n] = word(extra + 0x24);
        if (type == 0x10000 || type == 0x80000000 || type == 0x800) out.extra_i0[n] = word(extra + 0x10);
        if (type == 0x10000) out.extra_i1[n] = word(extra + 0x14);
    }
}
void laser_lines(Snapshot& out) {
    out.laser.active = 1;
    const uint32_t manager = word(0x4cf3f4);
    for (uint32_t object = word(manager + 0x14); object; object = word(object + 8)) {
        if (word(object) != 0x4b687c) continue; // LaserLineInf only.
        auto& line = out.laser.lines[out.laser.count++];
        line.label = word(object + 0x80); line.flags = word(object + 0xc); line.state = word(object + 0x10);
        read(object + 0x18, &line.wave_previous, 3 * sizeof(uint32_t));
        read(object + 0x54, line.motion, sizeof(line.motion));
        line.traveled = word(object + 0x7c); line.cursor = word(object + 0x744); line.effects = word(object + 0x748);
        line.timers[0] = word(object + 0x75c); line.timers[1] = word(object + 0x770);
        const float immune = float(int32_t(word(object + 0x77c)));
        std::memcpy(&line.timers[2], &immune, sizeof(immune));
        line.timers[3] = 0; line.timers[4] = word(object + 0x34); line.timers[5] = word(object + 0x48);
        laser_parameters(line.parameters, object + 0x788);
        if (auto it = native_laser_births.find(object); it != native_laser_births.end()) {
            line.birth_present = 1; line.birth = it->second.value; it->second.seen = out.tick;
        }
    }
    for (auto it = native_laser_births.begin(); it != native_laser_births.end();) {
        if (it->second.seen != out.tick) it = native_laser_births.erase(it); else ++it;
    }
}
void cancel_lines(uint32_t boundary) {
    auto& line = native_cancel.lines[native_cancel.line_count++];
    line.boundary = boundary; line.call = ++native_cancel.boundary_calls[boundary];
    line.label = 0x10014;
    const uint32_t manager = word(0x4cf3f4);
    for (uint32_t object = word(manager + 0x14); object; object = word(object + 8)) {
        if (word(object + 0x80) != 0x10014) continue;
        line.present = 1; line.flags = word(object + 0xc); line.state = word(object + 0x10);
        read(object + 0x54, line.motion, sizeof(line.motion));
        line.max_length = word(object + 0x798); line.immune = word(object + 0x77c);
        break;
    }
}
void visual_rng_boundary(int index) {
    auto* b = native_visual_rng.boundaries[index];
    const uint32_t random = native_visual_rng.tick == 16296 ? kRng : kCardRng;
    b[0] = word(random) & 0xffff; b[1] = word(random + 4);
    b[2] = word(kInput); b[3] = word(kInput + 0xc);
    b[4] = word(kBattleInput); b[5] = word(kBattleInput + 0xc);
    const uint32_t bomb = word(0x4cf2b8), gui = word(0x4cf2e0);
    b[6] = bomb && word(bomb + 0x30) != 0;
    b[7] = gui && word(gui + 0x1b0) != 0;
}
void write(uint32_t address, const void* data, size_t size) {
    if (!WriteProcessMemory(original.process.hProcess, reinterpret_cast<void*>(address), data, size, nullptr))
        throw std::runtime_error("WriteProcessMemory address=" + std::to_string(address) + " error=" + std::to_string(GetLastError()));
}
void put(uint32_t address, uint32_t value) { write(address, &value, 4); }
bool uploads_pending() {
    if (word(kAudioRequests)) return true;
    uint32_t resources[33];
    read(word(kAnmManagerPointer) + 0x312072c, resources, sizeof(resources));
    for (uint32_t resource : resources)
        if (resource && (word(resource + 0x128) || word(resource + 0x12c))) return true;
    return false;
}
void patch(Hook& hook, bool install) {
    const uint8_t byte = install ? 0xcc : hook.byte;
    write(hook.address, &byte, 1);
    FlushInstructionCache(original.process.hProcess, reinterpret_cast<void*>(hook.address), 1);
}
void use_title_deadline(bool enable) {
    // Fast mode creates the device with IMMEDIATE Present. Until MenuReady,
    // both games still owe each logic frame its 1/60-second QPC deadline.
    // Keep the detected raster flag intact for the native battle call path.
    if (enable) {
        const uint8_t jump_to_deadline[] = {0xe9, 0xb2, 0x01, 0, 0, 0x90}; // -> 471c55
        read(kSchedulerChoice, saved_scheduler_choice, sizeof(saved_scheduler_choice));
        write(kSchedulerChoice, jump_to_deadline, sizeof(jump_to_deadline));
    } else {
        write(kSchedulerChoice, saved_scheduler_choice, sizeof(saved_scheduler_choice));
    }
    FlushInstructionCache(original.process.hProcess, reinterpret_cast<void*>(kSchedulerChoice),
                          sizeof(saved_scheduler_choice));
}
void disable_original_pacing_waits() {
    // 472b50: skip only the fullscreen Sleep/GetRasterStatus wait, then retain
    // 4731b0, Present, its failure handling, and 4728a0 in their original order.
    const uint8_t raster_wait[] = {0xe9, 0x99, 0, 0, 0, 0x90, 0x90}; // 472c6b -> 472d09
    write(0x472c6b, raster_wait, sizeof(raster_wait));
    const uint8_t adaptive_sleep[] = {0xeb, 0x22}; // 472d8b -> 472daf, past the sleep budget.
    write(0x472d8b, adaptive_sleep, sizeof(adaptive_sleep));
    // 472dd0: skip Sleep(1) and the real-time deadline's no-A return. The
    // original 1/60 deadline increment and the single A/B pass remain intact.
    const uint8_t deadline_sleep[] = {0xeb, 0x18}; // 472e25 -> 472e3f
    write(0x472e25, deadline_sleep, sizeof(deadline_sleep));
    const uint8_t deadline_return[] = {0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
    write(0x472e43, deadline_return, sizeof(deadline_return));
    // 472fd0: skip only its pre-Present sleep, preserving the surrounding clocks.
    const uint8_t interval_sleep[] = {0xeb, 0x4e}; // 4730c5 -> 473115
    write(0x4730c5, interval_sleep, sizeof(interval_sleep));
    FlushInstructionCache(original.process.hProcess, nullptr, 0);
}
void seed_original() {
    const uint32_t state[2] = {options.seed & 0xffffu, 0};
    write(kRng, state, sizeof(state));
    write(kCardRng, state, sizeof(state));
}
void position_compare_windows() {
    static bool positioned[2]{};
    const DWORD pids[] = {original.process.dwProcessId, candidate.dwProcessId};
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int half = (work.right - work.left) / 2;
    // --offscreen: below every monitor, so nothing shows. The windows stay
    // restored on the interactive desktop; minimizing or another desktop is not used.
    const int screen_left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int below = GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN) + 64;
    for (int i = 0; i < 2; ++i) {
        if (positioned[i]) continue;
        struct Search { DWORD pid; HWND window; } search{pids[i], nullptr};
        EnumWindows([](HWND window, LPARAM context) -> BOOL {
            auto& search = *reinterpret_cast<Search*>(context);
            DWORD pid; GetWindowThreadProcessId(window, &pid);
            if (pid != search.pid || !IsWindowVisible(window) || GetWindow(window, GW_OWNER) ||
                !(GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION)) return TRUE;
            search.window = window;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&search));
        if (!search.window) continue; // Startup input can precede window visibility.
        if (i == 0) original.window = search.window;
        RECT rect; GetWindowRect(search.window, &rect);
        const int width = options.offscreen ? int(rect.right - rect.left)
                                            : std::min(half, int(rect.right - rect.left));
        const int height = options.offscreen ? int(rect.bottom - rect.top)
                                             : std::min(int(work.bottom - work.top), int(rect.bottom - rect.top));
        const int x = options.offscreen ? screen_left + 64 + i * (width + 64) : work.left + i * half;
        const int y = options.offscreen ? below : work.top;
        // Own windows only. Queue positioning without waiting on the original's
        // debugger-held main thread; its next message pump applies the move.
        SetWindowPos(search.window, nullptr, x, y, width, height,
            SWP_NOACTIVATE | SWP_NOZORDER | SWP_ASYNCWINDOWPOS);
        if (options.offscreen) std::printf("OFFSCREEN %s window queued at (%d,%d) %dx%d\n",
            i == 0 ? "original" : "candidate", x, y, width, height);
        positioned[i] = true;
    }
}
void capture(Snapshot& out, ComparePhase phase) {
    std::memset(&out, 0, sizeof(out));
    out.tick = original.tick + (phase != FrameEnd && phase != MenuReady);
    out.phase = phase;
    if (native_homing.tick == out.tick) out.homing = native_homing;
    if (native_visual_rng.tick == out.tick) out.visual_rng = native_visual_rng;
    if (native_cancel.tick == out.tick) out.cancel = native_cancel;
    auto* f = out.fields;
    if (phase == FrameEnd) {
        const uint32_t manager = word(0x4cf3f4);
        if (manager) f[FieldLaserIdCounter] = word(manager + 0x79c);
    }
    f[FieldState] = word(kAppState);
    f[FieldNextState] = word(kAppNextState);
    f[FieldStage] = word(kStatusCurrentStage);
    f[FieldStartStage] = word(kStatusStartStage);
    f[FieldPlayer] = word(kStatusPlayer);
    f[FieldShot] = word(kStatusShot);
    f[FieldDifficulty] = word(kStatusDifficulty);
    f[FieldInputHeld] = word(kInput);
    f[FieldInputPressed] = word(kInput + 0xc);
    f[FieldBattleHeld] = word(kBattleInput);
    f[FieldBattlePressed] = word(kBattleInput + 0xc);
    f[FieldRngState] = word(kRng) & 0xffff;
    f[FieldRngCounter] = word(kRng + 4);
    f[FieldCardRngState] = word(kCardRng) & 0xffff;
    f[FieldCardRngCounter] = word(kCardRng + 4);
    f[FieldScore] = word(kStatusScore);
    f[FieldGraze] = word(kStatus + 0x30);
    f[FieldGrazeTotal] = word(kStatus + 0x34);
    f[FieldMoney] = word(kStatusMoney);
    f[FieldPower] = word(kStatusPower);
    f[FieldLives] = word(kStatusLives);
    f[FieldLifePieces] = word(kStatus + 0x70);
    f[FieldBombs] = word(kStatus + 0x7c);
    f[FieldBombPieces] = word(kStatus + 0x80);
    uint32_t player = word(kPlayerPointer);
    f[FieldPlayerPresent] = player != 0;
    if (player) {
        f[FieldPlayerX] = word(player + kPlayerX);
        f[FieldPlayerY] = word(player + kPlayerY);
        f[FieldPlayerState] = word(player + kPlayerState);
        // 45de40/45be90: 1024 slots, stride 9c, starting at Player+20574.
        uint32_t shots[1024][0x9c / 4];
        read(player + 0x20574, shots, sizeof(shots));
        uint32_t attacks[512][0xf8 / 4];
        read(player + 0x1570, attacks, sizeof(attacks));
        struct Target { uint32_t id, xyz[3]; };
        std::vector<Target> targets;
        if (uint32_t manager = word(kEnemyManagerPointer)) {
            for (uint32_t node = word(manager + 0x18c); node;) {
                uint32_t link[2]; read(node, link, sizeof(link));
                Target target{word(link[0] + 0x6830), {}};
                read(link[0] + 0x1270, target.xyz, sizeof(target.xyz));
                targets.push_back(target);
                node = link[1];
            }
        }
        for (uint32_t i = 0; i < 1024; ++i) {
            const auto* s = shots[i];
            if (!(s[0] & 1u)) continue;
            auto& observed = out.shots[out.shot_count++];
            observed = {i, s[0], s[7], s[8], s[9], s[3], s[5], s[6],
                s[24], s[25], s[26], s[29], s[30], s[31], s[32], s[33], s[34], s[35], s[36], s[38]};
            if (observed.kind == 1 && attacks[observed.attack_id][0xec / 4] == 0x45f7c0) {
                observed.target_id = attacks[observed.attack_id][0x90 / 4];
                for (const auto& target : targets) if (target.id == observed.target_id) {
                    observed.target_present = 1;
                    observed.target_x = target.xyz[0]; observed.target_y = target.xyz[1]; observed.target_z = target.xyz[2];
                    break;
                }
            }
        }
    }
    uint32_t menu = word(kMenuPointer);
    f[FieldMenuState] = menu ? word(menu + 0x18) : 0xffffffffu;
    f[FieldMenuSubstate] = menu ? word(menu + 0x20) : 0xffffffffu;
    uint32_t session = word(kSessionPointer);
    f[FieldSessionFlags] = session ? word(session + 0xb0) : 0;
    uint32_t replay = word(kReplayPointer);
    if (replay && session) {
        f[FieldReplayFrame] = word(replay + 0x20c);
        out.replay_end_open = (word(replay + 0x218) & 2) != 0;
    }
    if (phase == FrameEnd && f[FieldStage] == 3 && f[FieldReplayFrame] >= kCompareLaserFirstFrame &&
        f[FieldReplayFrame] <= kCompareLaserLastFrame) laser_lines(out);
    if (f[FieldStage] == 2 && f[FieldReplayFrame] >= 6853 && f[FieldReplayFrame] <= 7217) {
        out.boss.active = 1;
        auto* b = out.boss.fields;
        const uint32_t enemies = word(kEnemyManagerPointer);
        for (uint32_t node = word(enemies + 0x18c); node; node = word(node + 4)) {
            const uint32_t enemy = word(node);
            if (word(enemy + 0x6830) != 0xa9) continue;
            b[0] = 1; b[1] = 0xa9;
            read(enemy + 0x6220, b + 2, 6 * sizeof(uint32_t));
            read(enemy + 0x14e8, b + 8, 3 * sizeof(uint32_t));
            b[11] = word(enemy + 0x635c); b[12] = word(enemy + 0x6238) & 3; b[13] = word(enemy + 0x6320);
            b[14] = word(enemy + 0x6358); b[27] = word(enemy + 0x1510);
            break;
        }
        const uint32_t spell = word(0x4cf2c0), bomb = word(0x4cf2b8);
        b[15] = word(spell + 0x74); b[16] = word(spell + 0x78) & 0x23;
        b[17] = word(spell + 0x7c); b[18] = word(spell + 0x80); b[19] = word(spell + 0x84);
        read(spell + 0x20, b + 20, 3 * sizeof(uint32_t)); b[23] = word(spell + 0x8c);
        b[24] = word(bomb + 0x30) != 0; b[25] = word(bomb + 0x38); b[26] = word(bomb + 0x68) != 0;
    }
    uint32_t manager = word(kCardManagerPointer);
    f[FieldSelectedCard] = 0xffffffffu;
    if (manager) {
        uint32_t selected = word(manager + 0x38);
        if (selected) f[FieldSelectedCard] = word(selected + 4);
        uint32_t node = word(manager + 0x1c);
        while (node) {
            uint32_t card = word(node);
            auto& c = out.cards[f[FieldCardCount]++];
            c = {word(card + 4), word(card + 0x38), word(card + 0x50),
                 word(card + 0x24), word(card + 0x28)};
            node = word(node + 4);
        }
    }
    if (uint32_t gui = word(0x4cf2e0)) {
        auto& clear = out.clear;
        clear.gui_present = 1;
        clear.gui_flags = word(gui + 0x194);
        clear.wave = word(gui + 0x19c);
        const uint32_t handle = word(gui + 0x108);
        uint32_t vm = 0;
        // 488b40: resolve the GUI's handle in the native pool or overflow lists.
        if (handle) {
            const uint32_t anm = word(kAnmManagerPointer);
            if ((handle & 0x7fff) == 0x7fff) {
                for (uint32_t list : {0x6f0u, 0x6f8u}) {
                    for (uint32_t node = word(anm + list); node; node = word(node + 4)) {
                        const uint32_t object = word(node);
                        if (word(object + 0x544) == handle) { vm = object; break; }
                    }
                    if (vm) break;
                }
            } else {
                const uint32_t entry = anm + (handle & 0x7fff) * 0x624;
                if ((word(entry + 0xd1c) & 255) && word(entry + 0xc44) == handle)
                    vm = entry + 0x700;
            }
        }
        if (vm) {
            uint32_t data[0x60c / 4]; read(vm, data, sizeof(data));
            clear.vm_present = 1;
            clear.script = data[0x28 / 4];
            clear.cursor = data[0x2c / 4];
            clear.time = data[0x550 / 4];
            clear.label = data[0x494 / 4];
            clear.alpha = data[0x524 / 4] >> 24;
            clear.layer = data[0x18 / 4];
            clear.flags2 = data[0x534 / 4];
            clear.flags3 = data[0x538 / 4];
            std::memcpy(clear.position, data + 0x30 / 4, sizeof(clear.position));
            std::memcpy(clear.corners, data + 0x4f0 / 4, sizeof(clear.corners));
        }
    }
    if (f[FieldStage] == 2 && (f[FieldReplayFrame] == 339 || f[FieldReplayFrame] == 340)) {
        std::vector<uint32_t> objects, parents, roots;
        const uint32_t manager = word(kAnmManagerPointer);
        for (uint32_t list : {0x6f0u, 0x6f8u}) {
            for (uint32_t node = word(manager + list); node; node = word(node + 4)) {
                const uint32_t vm = word(node), script = word(vm + 0x28);
                if (word(vm + 0x1c) != 8 || (script != 44 && script != 146 && script != 142 &&
                    script != 46 && script != 47)) continue;
                uint32_t data[0x60c / 4]; read(vm, data, sizeof(data));
                objects.push_back(vm);
                parents.push_back(data[0x5c0 / 4]);
                roots.push_back(data[0x5bc / 4]);
                auto& wave = out.breakwaves[out.breakwave_count++];
                wave.script = script;
                wave.sprite = data[0x24 / 4];
                wave.time = data[0x550 / 4];
                wave.cursor = data[0x2c / 4];
                wave.layer = data[0x18 / 4];
                wave.flags2 = data[0x534 / 4];
                wave.flags3 = data[0x538 / 4];
                std::memcpy(wave.position, data + 0x30 / 4, sizeof(wave.position));
                std::memcpy(wave.rotation, data + 0x3c / 4, sizeof(wave.rotation));
                std::memcpy(wave.angular, data + 0x48 / 4, sizeof(wave.angular));
                std::memcpy(wave.extra, data + 0x5f0 / 4, sizeof(wave.extra));
                std::memcpy(wave.offset, data + 0x4e4 / 4, sizeof(wave.offset));
                std::memcpy(wave.variables, data + 0x4b4 / 4, 4 * sizeof(float));
                std::memcpy(wave.variables + 4, data + 0x4c4 / 4, 3 * sizeof(float));
                if (script == 47)
                    std::memcpy(wave.position_interp, data + 0x90 / 4, sizeof(wave.position_interp));
            }
        }
        for (size_t i = 0; i < objects.size(); ++i) {
            auto index = [&](uint32_t object) -> int32_t {
                const auto found = std::find(objects.begin(), objects.end(), object);
                return found == objects.end() ? -1 : int32_t(found - objects.begin());
            };
            out.breakwaves[i].parent = index(parents[i]);
            out.breakwaves[i].root = index(roots[i]);
        }
    }
}

std::wstring fullpath(const std::wstring& path) {
    wchar_t result[1024]; GetFullPathNameW(path.c_str(), 1024, result, nullptr); return result;
}
std::wstring parent(const std::wstring& path) { return path.substr(0, path.find_last_of(L"\\/")); }
std::vector<wchar_t> environment() {
    std::vector<wchar_t> result;
    wchar_t* env = GetEnvironmentStringsW();
    for (const wchar_t* p = env; *p; p += wcslen(p) + 1) {
        if (_wcsnicmp(p, L"_NO_DEBUG_HEAP=", 15) != 0)
            result.insert(result.end(), p, p + wcslen(p) + 1);
    }
    FreeEnvironmentStringsW(env);
    const wchar_t item[] = L"_NO_DEBUG_HEAP=1";
    result.insert(result.end(), item, item + _countof(item));
    result.push_back(0);
    return result;
}
void launch(PROCESS_INFORMATION& process, const std::wstring& exe,
            std::wstring arguments, bool debug) {
    std::wstring command = L"\"" + exe + L"\" " + arguments;
    STARTUPINFOW si{sizeof(si)};
    auto env = environment();
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE,
        CREATE_UNICODE_ENVIRONMENT | (debug ? DEBUG_ONLY_THIS_PROCESS : 0),
        env.data(), options.game.c_str(), &si, &process))
        throw std::runtime_error("CreateProcess error=" + std::to_string(GetLastError()));
}
void add_hook(uint32_t address, ComparePhase phase = FrameEnd) {
    Hook hook{address, 0, phase};
    read(address, &hook.byte, 1);
    original.hooks.push_back(hook);
    patch(original.hooks.back(), true);
}
void execute_hook(Hook& hook, DEBUG_EVENT& event, CONTEXT& context, DWORD thread_id) {
    // These TH18 sites each have one calling thread (main or a loading worker).
    // A different site can trap concurrently; defer only that trapped thread.
    patch(hook, false);
    context.Eip = hook.address;
    context.EFlags |= 0x100;
    SetThreadContext(original.threads.at(thread_id), &context);
    original.stepping = &hook;
    original.stepping_thread = thread_id;
    original.stepping_tf = true;
    ContinueDebugEvent(event.dwProcessId, event.dwThreadId, DBG_CONTINUE);
}
void release_original() {
    auto& e = original.pending;
    CONTEXT ctx{}; ctx.ContextFlags = CONTEXT_CONTROL;
    GetThreadContext(original.threads.at(original.held_thread), &ctx);
    auto& hook = *original.stepping;
    execute_hook(hook, e, ctx, original.held_thread);
    original.held = false;
}

bool handle_hook(Hook* hook, DEBUG_EVENT& e, DWORD thread_id) {
    const uint32_t address = hook->address;
    CONTEXT ctx{}; ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER | CONTEXT_DEBUG_REGISTERS;
    const bool homing_site = std::find(std::begin(homing_sites), std::end(homing_sites), address) != std::end(homing_sites);
    const bool border_site = std::find(std::begin(border_sites), std::end(border_sites), address) != std::end(border_sites);
    const bool border_spawn_site = address == border_spawn_2 || address == border_spawn_3;
    if (homing_site || border_site || border_spawn_site) ctx.ContextFlags |= CONTEXT_EXTENDED_REGISTERS;
    GetThreadContext(original.threads.at(thread_id), &ctx);
    bool stop = false;
    ComparePhase phase = hook->phase;
    const bool visual_site = std::find(std::begin(visual_rng_sites), std::end(visual_rng_sites), address) != std::end(visual_rng_sites);
    const bool cancel_site = std::find(std::begin(cancel_sites), std::end(cancel_sites), address) != std::end(cancel_sites);
    if (border_site) {
        capture_border_geometry(address, ctx);
    } else if (border_spawn_site) {
        if (original.started) capture_border_spawn(address, ctx);
    } else if (address == laser_birth_site) {
        if (laser_birth_active) {
            auto& birth = native_laser_births[ctx.Ecx];
            birth = {}; birth.value.tick = original.tick + 1;
            laser_parameters(birth.value.parameters, word(ctx.Esp + 4));
        }
    } else if (cancel_site) {
        if (cancel_active) {
            if (address == 0x4290e0) {
                auto& point = native_cancel.points[native_cancel.count++];
                point = {word(ctx.Esp), ctx.Edx, word(ctx.Ecx), word(ctx.Ecx + 4),
                    cancel_source, native_cancel.boundary_calls[cancel_source]};
            } else if (address == 0x421333) {
                cancel_source = 1;
            } else {
                const uint32_t boundary = address == 0x4212ec ? 0 : address == 0x449010 ? 1 : 2;
                if (boundary != 2) cancel_source = boundary;
                cancel_lines(boundary);
            }
        }
    } else if (visual_site) {
        if (visual_rng_active && address == 0x4012e0) {
            visual_rng_phase = 1;
            visual_rng_boundary(1);
        } else if (visual_rng_active && ctx.Ecx == (native_visual_rng.tick == 16296 ? kRng : kCardRng)) {
            const uint32_t bits = address == 0x4026d0 ? 16 : 32;
            uint32_t caller = word(ctx.Esp), source = 0;
            if (bits == 32 && (caller == 0x4027dc || caller == 0x40281c || caller == 0x40285c)) {
                source = caller == 0x4027dc ? 4 : caller == 0x40281c ? 5 : 6;
                caller = word(ctx.Esp + 0xc);
                if (caller == 0x405b99) { source = 7; caller = word(ctx.Esp + 0x18); }
            }
            uint32_t i = 0;
            for (; i < native_visual_rng.count; ++i) {
                auto& c = native_visual_rng.calls[i];
                if (c.phase == visual_rng_phase && c.source == source && c.caller == caller && c.bits == bits) {
                    ++c.count; break;
                }
            }
            if (i == native_visual_rng.count)
                native_visual_rng.calls[native_visual_rng.count++] = {visual_rng_phase, source, caller, bits, 1};
        }
    } else if (homing_site) {
        if (address == 0x45f893 && ctx.Esi == word(kPlayerPointer) + 0x1570 + 36 * 0xf8 &&
            word(ctx.Esi + 0x90) == 0x72) {
            native_homing = {};
            native_homing.present = 1;
            native_homing.tick = original.tick + 1;
            native_homing_attack = ctx.Esi;
            read(ctx.Esi + 0x48, native_homing.attack_xyz, sizeof(native_homing.attack_xyz));
            read(ctx.Eax + 0x1270, native_homing.target_xy, sizeof(native_homing.target_xy));
            read(ctx.Eax + 0x1270, native_homing.target_motion, sizeof(native_homing.target_motion));
            read(ctx.Eax + 0x1624, native_homing.target_speed_interp, sizeof(native_homing.target_speed_interp));
            native_homing.angle = word(ctx.Esi + 0x64);
            native_homing.speed = word(ctx.Esi + 0x60);
            native_homing.life = word(ctx.Esi + 0x10);
        } else if (native_homing.present && ctx.Esi == native_homing_attack) {
            if (address == 0x45f929) {
                native_homing.target_angle = word(ctx.Esp + 8);
                std::memcpy(&native_homing.delta, ctx.ExtendedRegisters + 160 + 2 * 16, 4);
            } else if (address == 0x45f98c) {
                std::memcpy(&native_homing.step, ctx.ExtendedRegisters + 160 + 2 * 16, 4);
            } else if (address == 0x45f996) {
                native_homing.angle_after = word(ctx.Esp + 8);
            }
        }
    } else if (address == kAfterGetAdapterDisplayMode) {
        // The D3DDISPLAYMODE starts at EBP-14h. Keep the driver's HRESULT in EAX.
        const uint32_t refresh_address = ctx.Ebp - 0xc;
        std::printf("DISPLAY_REFRESH source=GetAdapterDisplayMode physical=%u supplied=60\n", word(refresh_address));
        put(refresh_address, 60);
    } else if (address == kAfterGetDeviceCapsVrefresh) {
        std::printf("DISPLAY_REFRESH source=GetDeviceCaps(VREFRESH) physical=%lu supplied=60\n", ctx.Eax);
        ctx.Eax = 60;
    } else if (address == kFastPresentParameters) {
        // 473b20: the local parameter block is complete, before every
        // CreateDevice/Reset attempt. Success copies it back for direct Reset.
        // Keep the native raster/QPC selection. It determines the A-queue
        // call stack as well as presentation timing; ECL637 reuses its locals.
        put(ctx.Ebp - 0xc, 0x80000000u); // D3DPRESENT_INTERVAL_IMMEDIATE
    } else if (address == 0x471c86) {
        std::printf("ORIGINAL_DEVICE_REBUILD after_tick=%u cooperative=%08x platform_flags=%08x app_flags=%08x\n",
            original.tick, ctx.Eax, word(0x56ac70), word(0x4cd624));
        std::fflush(stdout);
    } else if (address == kConfigLoad) {
        char path[1024];
        WideCharToMultiByte(CP_ACP, 0, options.original_user.c_str(), -1, path, sizeof(path), nullptr, nullptr);
        write(kUserPath, path, strlen(path) + 1);
    } else if (address == kStageLoaderEntry) {
        original.stage_loader = thread_id;
    } else if (address == kTitleLoaderEntry && original.started) {
        original.ui_loader = thread_id;
    } else if (address == kResourcePollBegin) {
        const uint32_t session = word(kSessionPointer);
        const uint32_t ending_owner = word(0x4cf2cc);
        // 42bb30 passes the owner's +14 interpreter to 42be70.
        const uint32_t ending = ending_owner ? word(ending_owner + 0x14) : 0;
        const bool ending_pending = ending && (word(ending + 0x74) & 4);
        const bool title_pending = original.started && title_load_pending();
        if (!original.upload_active && original.started &&
            ((session && (word(session + 0xb0) & 4)) || title_pending || ending_pending)) {
            // 464cb0 publishes this ID before the following A1, including
            // when the new worker has not reached its entry hook yet.
            if (title_pending) original.ui_loader = word(word(kMenuPointer) + 0x5d84);
            // Ending opcode 7 publishes its AppWorker at +d0 before this A1.
            if (ending_pending) original.ui_loader = word(ending + 0xd8);
            original.upload_active = true;
            original.upload_context = ctx;
            original.upload_context.Eip = kResourcePollBegin;
            original.upload_context.EFlags &= ~0x10100u; // debugger TF/RF are not loop inputs
            if (original.loader_parked) {
                ResumeThread(original.threads.at(original.stage_loader));
                original.loader_parked = false;
            }
            if (original.ui_loader_parked) {
                ResumeThread(original.threads.at(original.ui_loader));
                original.ui_loader_parked = false;
            }
        }
    } else if (address == kResourcePollEnd && original.upload_active) {
        // Session loading bit 4 survives a real failure (which also sets bit 8).
        // AppWorker::working covers creation before the entry hook; its thread
        // ID keeps the service active until the worker has actually exited.
        if (original.stage_loader || original.ui_loader || word(0x4cd894) != 0) {
            // 486880 waits for this main-thread upload loop.
            // 4424e0 also waits at 443166 for the BGM request queue to drain.
            // Run its native processor only with a pending request, returning
            // on the existing stack to the resource loop, without another
            // input sample, ANM pass or gameplay callback.
            CONTEXT upload = original.upload_context;
            if (word(kAudioRequests)) {
                upload.Esp -= 4;
                put(upload.Esp, kResourcePollBegin);
                upload.Eip = kSoundUpdate;
            }
            SetThreadContext(original.threads.at(thread_id), &upload);
            if (!uploads_pending()) {
                // Let decompression/score I/O run without an empty breakpoint
                // loop repeatedly stopping every process thread.
                SuspendThread(original.threads.at(thread_id));
                original.main_parked = true;
            }
            ContinueDebugEvent(e.dwProcessId, e.dwThreadId, DBG_CONTINUE);
            return false;
        }
        original.upload_active = false;
    } else if (address == kInputUpdate && ctx.Ecx == kInput) {
        if (!original.started) position_compare_windows();
        // 401c50 has copied the prior held -> prev and sampled the new held.
        if (options.live && original.started && !original.input_seen) {
            // Read the original's configured keyboard/XInput/DI action mask,
            // before 404e90 derives pressed/repeat. The candidate still waits
            // at the preceding frame boundary, so it consumes this same frame.
            const uint32_t bits = word(kInput);
            if (recording && (original.tick == 0 || bits != original.bits)) {
                std::fprintf(recording, "at %u %08x\n", original.tick + 1, bits);
                std::fflush(recording);
            }
            original.bits = channel->input = bits;
            SetEvent(resume);
        } else {
            // A replay A0x23 rescan can sample A1 again within this logic
            // frame. Keep its first sample and release the candidate only once.
            put(kInput, original.bits);
        }
        original.input_seen = true;
    } else if (address == kSchedulerReturn && original.input_seen) {
        original.input_seen = false;
        uint32_t menu = word(kMenuPointer);
        if (!original.started && menu && word(kAppState) == 4 &&
            word(menu + 0x18) == 1 && word(menu + 0x20) == 2) {
            if (options.fast) use_title_deadline(false);
            original.started = true;
            phase = MenuReady;
            stop = true;
        } else if (original.started) {
            ++original.tick;
            if ((options.display_60hz && original.tick == 1) || original.tick == border_geometry.tick)
                std::printf("ORIGINAL_SCHEDULER tick=%u caller_return=%08x esp_mod16=%lu raster=%u\n",
                    original.tick, word(ctx.Ebp + 4), ctx.Esp & 15u, (word(0x56ac70) >> 7) & 1u);
            if (cancel_active && original.tick == 33922) {
                cancel_active = false;
                for (auto& h : original.hooks)
                    if (std::find(std::begin(cancel_sites), std::end(cancel_sites), h.address) != std::end(cancel_sites)) patch(h, false);
            }
            if (visual_rng_active && original.tick == native_visual_rng.tick) {
                visual_rng_boundary(2);
                visual_rng_active = false;
                for (auto& h : original.hooks)
                    if (std::find(std::begin(visual_rng_sites), std::end(visual_rng_sites), h.address) != std::end(visual_rng_sites)) patch(h, false);
            }
            if (homing_armed && original.tick == 14526)
                for (auto& h : original.hooks)
                    if (std::find(std::begin(homing_sites), std::end(homing_sites), h.address) != std::end(homing_sites)) patch(h, false);
            stop = true;
        }
    } else if (hook->phase != FrameEnd && original.started) {
        stop = true;
    }
    if (stop) {
        original.pending = e;
        original.stepping = hook;
        original.held_thread = thread_id;
        original.held = true;
        capture(current_original, phase);
        return true;
    }
    execute_hook(*hook, e, ctx, thread_id);
    return false;
}

// Returns with the debug event outstanding: every thread is stopped.
bool next_original() {
    DEBUG_EVENT e;
    while (!interrupted) {
        if (!WaitForDebugEvent(&e, 100)) {
            if (original.main_parked && uploads_pending()) {
                ResumeThread(original.threads.at(original.process.dwThreadId));
                original.main_parked = false;
            }
            if (WaitForSingleObject(candidate.hProcess, 0) == WAIT_OBJECT_0) {
                DWORD code; GetExitCodeProcess(candidate.hProcess, &code);
                std::printf("CANDIDATE_EXIT code=%08lx while waiting for original\n", code);
                process_result = code ? 2 : 0;
                return false;
            }
            continue;
        }
        DWORD status = DBG_CONTINUE;
        if (e.dwDebugEventCode == CREATE_PROCESS_DEBUG_EVENT) {
            original.threads[e.dwThreadId] = e.u.CreateProcessInfo.hThread;
            CloseHandle(e.u.CreateProcessInfo.hFile);
            if (options.fast) use_title_deadline(true);
            // Preserve held Hook pointers while adding the one-frame diagnostics.
            original.hooks.reserve(29 + _countof(border_sites));
            add_hook(kInputUpdate);
            add_hook(kSchedulerReturn);
            add_hook(kConfigLoad);
            add_hook(kReplayStageCards, StageCards);
            add_hook(kReplayStageStart, StageStart);
            add_hook(kReplayShopResult, ShopResult);
            add_hook(kStageLoaderEntry);
            add_hook(kTitleLoaderEntry);
            add_hook(kResourcePollBegin);
            add_hook(kResourcePollEnd);
            add_hook(0x471c86);
            add_hook(border_spawn_2);
            add_hook(border_spawn_3);
            if (options.display_60hz) {
                add_hook(kAfterGetAdapterDisplayMode);
                add_hook(kAfterGetDeviceCapsVrefresh);
            }
            if (options.fast) {
                add_hook(kFastPresentParameters);
            }
        } else if (e.dwDebugEventCode == CREATE_THREAD_DEBUG_EVENT) {
            original.threads[e.dwThreadId] = e.u.CreateThread.hThread;
        } else if (e.dwDebugEventCode == EXIT_THREAD_DEBUG_EVENT) {
            if (e.dwThreadId == original.stage_loader || e.dwThreadId == original.ui_loader) {
                if (e.dwThreadId == original.stage_loader) original.stage_loader = 0;
                if (e.dwThreadId == original.ui_loader) original.ui_loader = 0;
                if (original.main_parked) {
                    ResumeThread(original.threads.at(original.process.dwThreadId));
                    original.main_parked = false;
                }
            }
            CloseHandle(original.threads.at(e.dwThreadId));
            original.threads.erase(e.dwThreadId);
        } else if (e.dwDebugEventCode == LOAD_DLL_DEBUG_EVENT) {
            if (e.u.LoadDll.hFile) CloseHandle(e.u.LoadDll.hFile);
        } else if (e.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT) {
            std::printf("ORIGINAL_EXIT code=%lu tick=%u\n", e.u.ExitProcess.dwExitCode, original.tick);
            ContinueDebugEvent(e.dwProcessId, e.dwThreadId, DBG_CONTINUE);
            original.exited = true;
            process_result = e.u.ExitProcess.dwExitCode ? 2 : 0;
            return false;
        } else if (e.dwDebugEventCode == EXCEPTION_DEBUG_EVENT) {
            const DWORD code = e.u.Exception.ExceptionRecord.ExceptionCode;
            Hook* hook = nullptr;
            DWORD thread_id = e.dwThreadId;
            if (code == EXCEPTION_SINGLE_STEP) {
                CONTEXT ctx{}; ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER | CONTEXT_DEBUG_REGISTERS;
                GetThreadContext(original.threads.at(thread_id), &ctx);
                // This WOW64 reports ordinary TF completion with DR6 == 0.
                // Track the TF actually issued by execute_hook.
                const bool completed_hook = original.stepping_tf && thread_id == original.stepping_thread;
                if (completed_hook) {
                    ctx.Dr6 = 0;
                    ctx.EFlags &= ~0x100u;
                    SetThreadContext(original.threads.at(thread_id), &ctx);
                } else {
                    std::printf("ORIGINAL_DEBUG_STEP code=%08lx after_eip=%08lx flags=%08lx dr6=%08lx thread=%lu stepping_thread=%lu hook=%08x\n",
                        code, ctx.Eip, ctx.EFlags, ctx.Dr6, thread_id, original.stepping_thread,
                        original.stepping ? original.stepping->address : 0);
                    std::fflush(stdout);
                    status = DBG_EXCEPTION_NOT_HANDLED;
                }
                if (completed_hook) {
                    const uint32_t completed = original.stepping->address;
                    patch(*original.stepping, true);
                    original.stepping = nullptr;
                    original.stepping_tf = false;
                    for (HANDLE thread : original.suspended) ResumeThread(thread);
                    original.suspended.clear();
                    if (completed == kStageLoaderEntry && !original.upload_active) {
                        SuspendThread(original.threads.at(thread_id));
                        original.loader_parked = true;
                    } else if (completed == kTitleLoaderEntry && original.started && !original.upload_active) {
                        SuspendThread(original.threads.at(thread_id));
                        original.ui_loader_parked = true;
                    }
                    // Another thread may already have trapped before SuspendThread
                    // took effect. Its event was continued while that thread stayed
                    // suspended. Drain it under this still-outstanding debug event.
                    if (!original.deferred.empty()) {
                        hook = original.deferred.front().first;
                        thread_id = original.deferred.front().second;
                        original.deferred.erase(original.deferred.begin());
                    }
                }
            } else if (code == EXCEPTION_BREAKPOINT) {
                const uint32_t address = reinterpret_cast<uint32_t>(e.u.Exception.ExceptionRecord.ExceptionAddress);
                for (auto& h : original.hooks) if (h.address == address) hook = &h;
                if (hook && original.stepping) {
                    original.deferred.emplace_back(hook, thread_id);
                    HANDLE thread = original.threads.at(thread_id);
                    if (std::find(original.suspended.begin(), original.suspended.end(), thread) == original.suspended.end()) {
                        SuspendThread(thread);
                        original.suspended.push_back(thread);
                    }
                    ContinueDebugEvent(e.dwProcessId, e.dwThreadId, DBG_CONTINUE);
                    continue;
                }
            } else {
                std::printf("ORIGINAL_EXCEPTION code=%08lx address=%p first=%lu tick=%u\n", code,
                    e.u.Exception.ExceptionRecord.ExceptionAddress, e.u.Exception.dwFirstChance, original.tick);
                if (code == EXCEPTION_ACCESS_VIOLATION) {
                    CONTEXT ctx{}; ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
                    GetThreadContext(original.threads.at(thread_id), &ctx);
                    const auto& fault = e.u.Exception.ExceptionRecord;
                    std::printf("ORIGINAL_EXCEPTION_AV thread=%lu operation=%lu access=%08lx "
                        "eip=%08lx eax=%08lx ebx=%08lx ecx=%08lx edx=%08lx "
                        "esi=%08lx edi=%08lx esp=%08lx ebp=%08lx flags=%08lx\n",
                        thread_id, static_cast<DWORD>(fault.ExceptionInformation[0]),
                        static_cast<DWORD>(fault.ExceptionInformation[1]), ctx.Eip,
                        ctx.Eax, ctx.Ebx, ctx.Ecx, ctx.Edx, ctx.Esi, ctx.Edi, ctx.Esp, ctx.Ebp, ctx.EFlags);
                    // Raw stack words, including possible return addresses; no unwinding.
                    uint32_t stack[16]{}; SIZE_T stack_bytes = 0;
                    ReadProcessMemory(original.process.hProcess, reinterpret_cast<void*>(ctx.Esp),
                        stack, sizeof(stack), &stack_bytes);
                    std::printf("ORIGINAL_EXCEPTION_STACK esp=%08lx bytes=%zu", ctx.Esp, stack_bytes);
                    for (SIZE_T i = 0; i < stack_bytes / sizeof(stack[0]); ++i)
                        std::printf(" %08x", stack[i]);
                    std::putchar('\n');
                    std::fflush(stdout);
                }
                status = DBG_EXCEPTION_NOT_HANDLED;
            }
            if (hook) {
                if (handle_hook(hook, e, thread_id)) return true;
                continue;
            }
        }
        ContinueDebugEvent(e.dwProcessId, e.dwThreadId, status);
    }
    return false;
}
bool next_candidate() {
    HANDLE waits[] = {ready, candidate.hProcess};
    while (!interrupted) {
        DWORD result = WaitForMultipleObjects(2, waits, FALSE, 100);
        if (result == WAIT_OBJECT_0) { current_candidate = channel->current; return true; }
        if (result == WAIT_OBJECT_0 + 1) {
            DWORD code; GetExitCodeProcess(candidate.hProcess, &code);
            std::printf("CANDIDATE_EXIT code=%lu\n", code);
            process_result = code ? 2 : 0;
            return false;
        }
    }
    return false;
}
void compare_border_spawns() {
    // The candidate is still inside FrameEnd's Ready/Resume handshake.
    const uint32_t a_count = uint32_t(native_border_spawns.size());
    const uint32_t b_count = channel->border_spawn_count;
    if (!a_count && !b_count) return;
    candidate_border_spawns.resize(b_count);
    if (b_count && !ReadProcessMemory(candidate.hProcess,
            reinterpret_cast<const void*>(uintptr_t(channel->border_spawn_address)),
            candidate_border_spawns.data(), b_count * sizeof(CompareBorderSpawn), nullptr))
        throw std::runtime_error("ReadProcessMemory candidate border spawns error=" + std::to_string(GetLastError()));

    const uint32_t tick = current_original.tick;
    auto& totals = border_spawn_totals;
    totals.original += a_count;
    totals.candidate += b_count;
    if (a_count != b_count && totals.count_frames++ == 0)
        std::printf("BORDER_COUNT_DIFF tick=%u original=%u candidate=%u\n", tick, a_count, b_count);
    for (uint32_t i = 0; i < std::min(a_count, b_count); ++i) {
        const auto& a = native_border_spawns[i];
        const auto& b = candidate_border_spawns[i];
        if (a.effect != b.effect || a.label != b.label) {
            if (totals.order++ == 0)
                std::printf("BORDER_ORDER_DIFF tick=%u index=%u original=(effect=%u laser=%u) candidate=(effect=%u laser=%u)\n",
                    tick, i, a.effect, a.label, b.effect, b.label);
            continue;
        }
        ++totals.paired;
        ++totals.choices[a.far_selected][b.far_selected];
        if (a.far_selected != b.far_selected && totals.branch++ == 0)
            std::printf("BORDER_BRANCH_DIFF tick=%u index=%u effect=%u laser=%u original=%s candidate=%s\n",
                tick, i, a.effect, a.label, a.far_selected ? "far" : "near", b.far_selected ? "far" : "near");
        if ((a.x_bits != b.x_bits || a.y_bits != b.y_bits) && totals.xy++ == 0)
            std::printf("BORDER_XY_DIFF tick=%u index=%u effect=%u laser=%u original=(%08x,%08x) candidate=(%08x,%08x)\n",
                tick, i, a.effect, a.label, a.x_bits, a.y_bits, b.x_bits, b.y_bits);
        if (a.z_bits != b.z_bits && totals.z++ == 0)
            std::printf("BORDER_Z_DIFF tick=%u index=%u effect=%u laser=%u original=%08x candidate=%08x\n",
                tick, i, a.effect, a.label, a.z_bits, b.z_bits);
    }
}
void print_laser_parameters(const char* name, const CompareLaserParameters& parameters) {
    std::printf("      %s:", name);
    for (uint32_t i = 0; i < 16; ++i) std::printf(" %s=%08x", kCompareLaserParameterNames[i], parameters.fields[i]);
    std::puts("");
    for (uint32_t i = 0; i < parameters.extra_count; ++i)
        std::printf("        ET[%u] type=%08x async=%u i0=%08x i1=%08x\n", parameters.extra_index[i],
            parameters.extra_type[i], parameters.extra_async[i], parameters.extra_i0[i], parameters.extra_i1[i]);
}
void print_pair(const Snapshot& a, const Snapshot& b) {
    std::printf("tick=%u/%u phase=%s/%s\n", a.tick, b.tick,
        kComparePhaseNames[a.phase], kComparePhaseNames[b.phase]);
    for (size_t i = 0; i < kCompareFieldCount; ++i)
        std::printf("  %-25s %08x  %08x%s\n", kCompareFieldNames[i], a.fields[i], b.fields[i],
            a.fields[i] == b.fields[i] ? "" : " *");
    for (const auto* snapshot : {&a, &b}) {
        const auto& frame = snapshot->laser;
        if (!frame.active) continue;
        std::printf("  finite G11 Lines %s count=%u\n", snapshot == &a ? "original" : "candidate", frame.count);
        for (uint32_t i = 0; i < frame.count; ++i) {
            const auto& line = frame.lines[i];
            std::printf("    label=%08x birth_present=%u birth_tick=%u\n", line.label, line.birth_present, line.birth.tick);
            const auto* values = &line.label;
            for (uint32_t j = 1; j < sizeof(kCompareLaserLineNames) / sizeof(*kCompareLaserLineNames); ++j)
                std::printf("      %s=%08x\n", kCompareLaserLineNames[j], values[j]);
            if (line.birth_present) print_laser_parameters("birth", line.birth.parameters);
            print_laser_parameters("parameters", line.parameters);
        }
    }
    if (a.boss.active || b.boss.active) {
        std::printf("  finite Boss0xa9 active=%u/%u\n", a.boss.active, b.boss.active);
        for (size_t i = 0; i < kCompareBossFieldCount; ++i)
            std::printf("    %-27s %08x  %08x%s\n", kCompareBossNames[i], a.boss.fields[i], b.boss.fields[i],
                a.boss.fields[i] == b.boss.fields[i] ? "" : " *");
    }
    for (const auto* snapshot : {&a, &b}) {
        const auto& h = snapshot->homing;
        if (!h.present) continue;
        std::printf("  homing attack36/target0x72 %s: callback XYZ=%08x/%08x/%08x targetXY=%08x/%08x angle=%08x speed=%08x life=%u atan=%08x delta=%08x step=%08x after=%08x\n",
            snapshot == &a ? "original" : "candidate", h.attack_xyz[0], h.attack_xyz[1], h.attack_xyz[2],
            h.target_xy[0], h.target_xy[1], h.angle, h.speed, h.life, h.target_angle, h.delta, h.step, h.angle_after);
        for (int block = 0; block < 3; ++block) {
            std::printf("    target motion +%04x:", 0x1270 + block * 0x44);
            for (uint32_t value : h.target_motion[block]) std::printf(" %08x", value);
            std::puts("");
        }
        std::printf("    target speed interp +1624:");
        for (uint32_t value : h.target_speed_interp) std::printf(" %08x", value);
        std::puts("");
    }
    for (const auto* snapshot : {&a, &b}) {
        const auto& c = snapshot->cancel;
        if (!c.tick) continue;
        std::printf("  cancellation window %s tick=%u points=%u boundary_calls=%u/%u/%u lines=%u\n",
            snapshot == &a ? "original" : "candidate", c.tick, c.count,
            c.boundary_calls[0], c.boundary_calls[1], c.boundary_calls[2], c.line_count);
        for (uint32_t i = 0; i < c.count; ++i) {
            const auto& p = c.points[i];
            std::printf("    point[%u] source=%u call=%u kind=%u xy=%08x/%08x caller=%08x\n", i, p.source, p.call, p.kind, p.x, p.y, p.caller);
        }
        for (uint32_t i = 0; i < c.line_count; ++i) {
            const auto& l = c.lines[i];
            std::printf("    line boundary=%u call=%u present=%u label=%d flags=%08x state=%u motion:",
                l.boundary, l.call, l.present, int(l.label), l.flags, l.state);
            for (uint32_t value : l.motion) std::printf(" %08x", value);
            std::printf(" max_length=%08x immune=%08x\n", l.max_length, l.immune);
        }
    }
    if (a.cancel.tick && b.cancel.tick) {
        uint32_t i = 0;
        for (; i < std::min(a.cancel.count, b.cancel.count); ++i) {
            const auto& x = a.cancel.points[i]; const auto& y = b.cancel.points[i];
            if (x.kind != y.kind || x.x != y.x || x.y != y.y || x.source != y.source || x.call != y.call) {
                std::printf("  first cancellation point difference index=%u: original source=%u call=%u kind=%u xy=%08x/%08x; candidate source=%u call=%u kind=%u xy=%08x/%08x\n",
                    i, x.source, x.call, x.kind, x.x, x.y, y.source, y.call, y.kind, y.x, y.y);
                break;
            }
        }
        if (i == std::min(a.cancel.count, b.cancel.count) && a.cancel.count != b.cancel.count)
            std::printf("  cancellation point count difference after common prefix=%u: original=%u candidate=%u\n", i, a.cancel.count, b.cancel.count);
        const char* names[] = {"boundary", "call", "present", "label", "flags", "state",
            "x", "y", "z", "vx", "vy", "vz", "angle", "length", "width", "speed", "max_length", "immune"};
        bool found = false;
        for (i = 0; i < std::min(a.cancel.line_count, b.cancel.line_count) && !found; ++i) {
            const auto* x = reinterpret_cast<const uint32_t*>(&a.cancel.lines[i]);
            const auto* y = reinterpret_cast<const uint32_t*>(&b.cancel.lines[i]);
            for (uint32_t j = 0; j < sizeof(CompareCancelLine) / 4; ++j) if (x[j] != y[j]) {
                std::printf("  first cancellation Line difference index=%u boundary=%u call=%u field=%s original=%08x candidate=%08x\n",
                    i, x[0], x[1], names[j], x[j], y[j]);
                found = true; break;
            }
        }
        if (!found && a.cancel.line_count != b.cancel.line_count)
            std::printf("  cancellation Line record count difference original=%u candidate=%u\n", a.cancel.line_count, b.cancel.line_count);
    }
    for (const auto* snapshot : {&a, &b}) {
        const auto& r = snapshot->visual_rng;
        if (!r.tick) continue;
        std::printf("  RNG window %s tick=%u sources=%u (0 native integer, 1 ANM integer, 2 shop integer, 3 ANM float, 4 native float01, 5 native pm1, 6 native angle, 7 native pm1*pi, 8 gameplay integer)\n",
            snapshot == &a ? "original" : "candidate", r.tick, r.count);
        for (int boundary = 0; boundary < 3; ++boundary) {
            const auto* b = r.boundaries[boundary];
            std::printf("    boundary %d state=%04x counter=%u input=%08x/%08x battle=%08x/%08x bomb=%u msg=%u\n",
                boundary, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
        }
        for (uint32_t phase = 0; phase < 2; ++phase) {
            uint32_t calls16 = 0, calls32 = 0;
            for (uint32_t i = 0; i < r.count; ++i) {
                const auto& c = r.calls[i];
                if (c.phase != phase) continue;
                if (c.bits == 16) calls16 += c.count; else calls32 += c.count;
                std::printf("    %s source=%u caller=%08x bits=%u calls=%u\n",
                    phase ? "logic" : "render", c.source, c.caller, c.bits, c.count);
            }
            std::printf("    %s totals: 32-bit calls=%u 16-bit calls=%u counter consumption=%u\n",
                phase ? "logic" : "render", calls32, calls16, calls32 * 2 + calls16);
        }
    }
    for (const auto* snapshot : {&a, &b}) {
        const auto& c = snapshot->clear;
        std::printf("  clear %s: gui=%u flags=%08x wave=%d vm=%u\n",
            snapshot == &a ? "original" : "candidate", c.gui_present, c.gui_flags, int(c.wave), c.vm_present);
        if (!c.vm_present) continue;
        std::printf("    script=%u cursor=%d time=%d label=%d alpha=%u layer=%u flags=%08x/%08x pos=(%.6g,%.6g,%.6g)\n",
            c.script, int(c.cursor), int(c.time), int(c.label), c.alpha, c.layer, c.flags2, c.flags3,
            c.position[0], c.position[1], c.position[2]);
        std::printf("    last-drawn native corners:");
        for (const auto& corner : c.corners)
            std::printf(" (%.6g,%.6g,%.6g)", corner[0], corner[1], corner[2]);
        std::puts("");
    }
    for (const auto* snapshot : {&a, &b}) {
        if (snapshot->fields[FieldStage] != 2 || (snapshot->fields[FieldReplayFrame] != 339 &&
            snapshot->fields[FieldReplayFrame] != 340)) continue;
        std::printf("  breakwave %s: matching VMs=%u (effect scripts 44/146/142/46/47, queue order)\n",
            snapshot == &a ? "original" : "candidate", snapshot->breakwave_count);
        for (uint32_t i = 0; i < snapshot->breakwave_count; ++i) {
            const auto& w = snapshot->breakwaves[i];
            std::printf("    [%u] script=%u sprite=%u time=%d cursor=%d layer=%u parent=%d root=%d flags=%08x/%08x\n",
                i, w.script, w.sprite, int(w.time), int(w.cursor), w.layer, w.parent, w.root, w.flags2, w.flags3);
            std::printf("      pos=(%.6g,%.6g,%.6g) rot=(%.6g,%.6g,%.6g) angular=(%.6g,%.6g,%.6g)\n",
                w.position[0], w.position[1], w.position[2], w.rotation[0], w.rotation[1], w.rotation[2],
                w.angular[0], w.angular[1], w.angular[2]);
            std::printf("      extra=(%.6g,%.6g,%.6g) offset=(%.6g,%.6g,%.6g) vars=(%.6g,%.6g,%.6g,%.6g; %.6g,%.6g,%.6g)\n",
                w.extra[0], w.extra[1], w.extra[2], w.offset[0], w.offset[1], w.offset[2],
                w.variables[0], w.variables[1], w.variables[2], w.variables[3],
                w.variables[4], w.variables[5], w.variables[6]);
            if (w.script == 47) {
                const auto* p = w.position_interp;
                std::printf("      interp90 start=%08x/%08x/%08x target=%08x/%08x/%08x clock(prev/current/float)=%d/%d/%08x duration=%d type=%d\n",
                    p[0], p[1], p[2], p[3], p[4], p[5], int(p[15]), int(p[16]), p[17], int(p[20]), int(p[21]));
                std::printf("        tangentA=%08x/%08x/%08x tangentB=%08x/%08x/%08x current=%08x/%08x/%08x reset=%08x flags=%08x\n",
                    p[6], p[7], p[8], p[9], p[10], p[11], p[12], p[13], p[14], p[18], p[19]);
            }
        }
    }
    for (uint32_t i = 0; i < a.fields[FieldCardCount] || i < b.fields[FieldCardCount]; ++i) {
        const auto& x = a.cards[i]; const auto& y = b.cards[i];
        std::printf("  card[%u] id/value/flags/timer/float: %u/%u/%x/%u/%08x | %u/%u/%x/%u/%08x\n",
            i, x.id,x.value,x.flags,x.timer,x.timer_float,y.id,y.value,y.flags,y.timer,y.timer_float);
    }
    std::printf("  player_shots.count        %u  %u\n", a.shot_count, b.shot_count);
    for (uint32_t i = 0; i < a.shot_count || i < b.shot_count; ++i) {
        const auto& x = a.shots[i]; const auto& y = b.shots[i];
        if (!std::memcmp(&x, &y, sizeof(x)) && int(x.slot) != focus_shot) continue;
        uint32_t av[25], bv[25];
        std::memcpy(av, &x, sizeof(x)); std::memcpy(bv, &y, sizeof(y));
        std::printf("  player_shot slots=%u/%u (original/candidate)\n", x.slot, y.slot);
        for (size_t j = 1; j < 25; ++j)
            std::printf("    %-23s %08x  %08x%s\n", kCompareShotNames[j], av[j], bv[j], av[j] == bv[j] ? "" : " *");
    }
}
bool laser_parameter_difference(const CompareLaserParameters& a, const CompareLaserParameters& b,
                                 std::string& field, uint32_t& x, uint32_t& y) {
    for (uint32_t i = 0; i < 16; ++i) if (a.fields[i] != b.fields[i]) {
        field = kCompareLaserParameterNames[i]; x = a.fields[i]; y = b.fields[i]; return true;
    }
    if (a.extra_count != b.extra_count) {
        field = "ET.count"; x = a.extra_count; y = b.extra_count; return true;
    }
    for (uint32_t i = 0; i < a.extra_count; ++i) {
        const uint32_t av[] = {a.extra_index[i], a.extra_type[i], a.extra_async[i], a.extra_i0[i], a.extra_i1[i]};
        const uint32_t bv[] = {b.extra_index[i], b.extra_type[i], b.extra_async[i], b.extra_i0[i], b.extra_i1[i]};
        const char* names[] = {"index", "type", "async", "i0", "i1"};
        for (uint32_t j = 0; j < 5; ++j) if (av[j] != bv[j]) {
            field = "ET[" + std::to_string(a.extra_index[i]) + "]." + names[j];
            x = av[j]; y = bv[j]; return true;
        }
    }
    return false;
}
const CompareLaserLine* laser_label(const CompareLaser& frame, uint32_t label) {
    for (uint32_t i = 0; i < frame.count; ++i) if (frame.lines[i].label == label) return &frame.lines[i];
    return nullptr;
}
bool compare(bool report = true) {
    const auto& a = current_original; const auto& b = current_candidate;
    const char* name = nullptr;
    uint32_t x = 0, y = 0;
    focus_shot = -1;
    std::string card_name;
    if (a.tick != b.tick) { name = "alignment.tick"; x = a.tick; y = b.tick; }
    else if (a.phase != b.phase) { name = "alignment.phase"; x = a.phase; y = b.phase; }
    else for (size_t i = 0; i < kCompareFieldCount; ++i) {
        if (a.fields[i] != b.fields[i]) { name = kCompareFieldNames[i]; x = a.fields[i]; y = b.fields[i]; break; }
    }
    if (!name) {
        const char* names[] = {"id", "value", "flags", "timer", "timer_float_bits"};
        for (uint32_t i = 0; !name && i < a.fields[FieldCardCount]; ++i) {
            const uint32_t* av = &a.cards[i].id; const uint32_t* bv = &b.cards[i].id;
            for (size_t j = 0; j < 5; ++j) if (av[j] != bv[j]) {
                card_name = "cards[" + std::to_string(i) + "]." + names[j];
                name = card_name.c_str(); x = av[j]; y = bv[j]; break;
            }
        }
    }
    if (!name && a.shot_count != b.shot_count) {
        name = "player_shots.count"; x = a.shot_count; y = b.shot_count;
    }
    for (uint32_t i = 0; i < a.shot_count || i < b.shot_count; ++i) {
        uint32_t av[25], bv[25];
        std::memcpy(av, &a.shots[i], sizeof(av)); std::memcpy(bv, &b.shots[i], sizeof(bv));
        if (!std::memcmp(av, bv, sizeof(av))) continue;
        focus_shot = i < a.shot_count ? a.shots[i].slot : b.shots[i].slot;
        if (!name) for (size_t j = 0; j < 25; ++j) if (av[j] != bv[j]) {
            card_name = "player_shots[" + std::to_string(focus_shot) + "]." + kCompareShotNames[j];
            name = card_name.c_str(); x = av[j]; y = bv[j]; break;
        }
        break;
    }
    if (!name && a.boss.active && b.boss.active) {
        for (size_t i = 0; i < kCompareBossFieldCount; ++i) if (a.boss.fields[i] != b.boss.fields[i]) {
            card_name = "finite_boss0xa9." + std::string(kCompareBossNames[i]);
            name = card_name.c_str(); x = a.boss.fields[i]; y = b.boss.fields[i]; break;
        }
    }
    if (!name && (a.laser.active || b.laser.active)) {
        if (a.laser.active != b.laser.active) {
            name = "finite_G11_Line.window"; x = a.laser.active; y = b.laser.active;
        }
        for (uint32_t i = 0; !name && i < a.laser.count; ++i) {
            const auto& av = a.laser.lines[i]; const auto* bv = laser_label(b.laser, av.label);
            const std::string prefix = "finite_G11_Line[" + std::to_string(av.label) + "].";
            std::string field;
            if (!bv) { field = "present"; x = 1; y = 0; }
            else if (av.birth_present != bv->birth_present) {
                field = "birth.present"; x = av.birth_present; y = bv->birth_present;
            } else if (av.birth_present && av.birth.tick != bv->birth.tick) {
                field = "birth.tick"; x = av.birth.tick; y = bv->birth.tick;
            } else if (av.birth_present && laser_parameter_difference(av.birth.parameters, bv->birth.parameters, field, x, y)) {
                field = "birth." + field;
            }
            if (bv && field.empty()) {
                const auto* ap = &av.label; const auto* bp = &bv->label;
                for (uint32_t j = 0; j < sizeof(kCompareLaserLineNames) / sizeof(*kCompareLaserLineNames); ++j)
                    if (ap[j] != bp[j]) { field = kCompareLaserLineNames[j]; x = ap[j]; y = bp[j]; break; }
                if (field.empty() && laser_parameter_difference(av.parameters, bv->parameters, field, x, y)) field = "parameters." + field;
            }
            if (!field.empty()) { card_name = prefix + field; name = card_name.c_str(); }
        }
        for (uint32_t i = 0; !name && i < b.laser.count; ++i) if (!laser_label(a.laser, b.laser.lines[i].label)) {
            card_name = "finite_G11_Line[" + std::to_string(b.laser.lines[i].label) + "].present";
            name = card_name.c_str(); x = 0; y = 1;
        }
    }
    if (!name) return true;
    if (!report) return false;
    std::printf("FIRST_DIFF tick=%u stage=%u replay_frame=%u phase=%s field=%s original=%08x (%u) candidate=%08x (%u)\n",
        a.tick, a.fields[FieldStage], a.fields[FieldReplayFrame], kComparePhaseNames[a.phase], name, x, x, y, y);
    if (recording && !recorded_difference) {
        std::fprintf(recording, "# FIRST_DIFF tick=%u stage=%u replay_frame=%u phase=%s field=%s original=%08x candidate=%08x\n",
            a.tick, a.fields[FieldStage], a.fields[FieldReplayFrame], kComparePhaseNames[a.phase], name, x, y);
        std::fflush(recording);
        recorded_difference = true;
    }
    if (have_previous) { std::puts("PREVIOUS FRAME"); print_pair(previous_original, previous_candidate); }
    std::puts("CURRENT"); print_pair(a, b);
    return false;
}

auto first_input_after(uint32_t tick) {
    return std::upper_bound(options.steps.begin(), options.steps.end(), tick,
        [](uint32_t time, const InputStep& step) { return time < step.tick; });
}

uint32_t scheduled_input(uint32_t tick) {
    const auto next = first_input_after(tick);
    return next == options.steps.begin() ? 0 : (next - 1)->bits;
}
bool commands(uint32_t& stop_tick) {
    char line[160];
    for (;;) {
        std::printf("compare18 [s / c / n FRAMES / u HEX / p / q]> "); std::fflush(stdout);
        if (!std::fgets(line, sizeof(line), stdin)) return false;
        if (line[0] == 'q') return false;
        if (line[0] == 'p') {
            if (have_previous) { std::puts("PREVIOUS FRAME"); print_pair(previous_original, previous_candidate); }
            print_pair(current_original, current_candidate);
        } else if (line[0] == 'u') {
            if (options.live) { std::puts("LIVE input comes from the original window; u is inactive."); continue; }
            unsigned value; if (sscanf_s(line + 1, "%x", &value) == 1) {
                // At an intra-frame checkpoint, current.tick is already N
                // although original.tick (completed frames) is still N-1.
                const uint32_t tick = current_original.tick + 1;
                options.steps.insert(first_input_after(tick), {tick, value});
                if (recording) { std::fprintf(recording, "at %u %08x\n", tick, value); std::fflush(recording); }
                std::printf("INPUT tick=%u bits=%08x\n", tick, value);
            }
        } else if (line[0] == 's') { stop_tick = original.tick + 1; return true; }
        else if (line[0] == 'c') { stop_tick = 0; return true; }
        else if (line[0] == 'n') {
            unsigned count; if (sscanf_s(line + 1, "%u", &count) == 1) { stop_tick = original.tick + count; return true; }
        }
    }
}
void cleanup() {
    // Release the IPC waiter on normal exit; quit is consumed without a logic tick.
    if (channel) { channel->quit = 1; SetEvent(resume); }
    if (candidate.hProcess) {
        if (WaitForSingleObject(candidate.hProcess, 3000) == WAIT_TIMEOUT) TerminateProcess(candidate.hProcess, 0);
        CloseHandle(candidate.hThread); CloseHandle(candidate.hProcess);
    }
    // The original may be held inside a callback with other threads stopped.
    // End this owned debuggee rather than letting it run unobserved on exit.
    if (original.process.hProcess) {
        if (!original.exited) {
            TerminateProcess(original.process.hProcess, 0);
            if (original.held) {
                ContinueDebugEvent(original.pending.dwProcessId, original.pending.dwThreadId, DBG_CONTINUE);
                original.held = false;
            }
            DEBUG_EVENT e;
            while (WaitForDebugEvent(&e, 1000)) {
                ContinueDebugEvent(e.dwProcessId, e.dwThreadId, DBG_CONTINUE);
                if (e.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT) break;
            }
        }
        for (auto& entry : original.threads) CloseHandle(entry.second);
        CloseHandle(original.process.hProcess); CloseHandle(original.process.hThread);
    }
    if (recording) std::fclose(recording);
    if (channel) UnmapViewOfFile(channel);
    if (mapping) CloseHandle(mapping);
    if (ready) CloseHandle(ready);
    if (resume) CloseHandle(resume);
}
void load_inputs() {
    if (options.load.empty()) return;
    FILE* file; _wfopen_s(&file, options.load.c_str(), L"r");
    if (!file) throw std::runtime_error("cannot open input recipe");
    char line[256]; unsigned tick, bits;
    while (std::fgets(line, sizeof(line), file)) {
        if (sscanf_s(line, "seed %x", &bits) == 1) options.seed = bits;
        else if (!options.live && sscanf_s(line, "at %u %x", &tick, &bits) == 2) options.steps.push_back({tick, bits});
    }
    std::stable_sort(options.steps.begin(), options.steps.end(),
        [](const InputStep& a, const InputStep& b) { return a.tick < b.tick; });
    std::fclose(file);
}
void trace_bytes(const void* data, size_t size) {
    static constexpr char hex[] = "0123456789abcdef";
    static std::string encoded;
    const auto* bytes = static_cast<const uint8_t*>(data);
    encoded.resize(size * 2);
    for (size_t i = 0; i < size; ++i) {
        encoded[2*i] = hex[bytes[i] >> 4];
        encoded[2*i+1] = hex[bytes[i] & 15];
    }
    std::fwrite(encoded.data(), 1, encoded.size(), stdout);
}
void export_frame(const char* side, const Snapshot& frame) {
    std::printf("TRACE18 %s %u %u", side, frame.tick, frame.replay_end_open);
    for (const auto word : frame.fields) std::printf(" %u", word);
    std::printf(" %u ", frame.shot_count);
    trace_bytes(frame.cards, frame.fields[FieldCardCount] * sizeof(CompareCard));
    std::putchar(' ');
    trace_bytes(frame.shots, frame.shot_count * sizeof(CompareShot));
    std::putchar('\n');
}
void export_field_names() {
    std::fputs("TRACE18-FIELDS", stdout);
    for (const char* name : kCompareFieldNames) std::printf(" %s", name);
    std::putchar('\n');
}
int run_candidate_trace() {
    export_field_names();
    for (;;) {
        const auto& frame = current_candidate;
        if (frame.phase == StageStart) std::printf("TRACE18-STAGE candidate %u\n", frame.fields[FieldStage]);
        if (frame.phase == FrameEnd) {
            export_frame("candidate", frame);
            if (frame.replay_end_open || (options.limit && frame.tick >= options.limit)) return 0;
        }
        if (frame.phase == MenuReady || frame.phase == FrameEnd)
            channel->input = scheduled_input(frame.tick + 1);
        SetEvent(resume);
        if (!next_candidate()) return process_result;
    }
}
int run() {
    options.original = fullpath(options.original); options.candidate = fullpath(options.candidate);
    options.game = options.game.empty() ? parent(options.original) : fullpath(options.game);
    options.original_user = fullpath(options.original_user);
    options.candidate_user = fullpath(options.candidate_user);
    if (!options.candidate_trace_only) {
        SHCreateDirectoryExW(nullptr, options.original_user.c_str(), nullptr);
        SHCreateDirectoryExW(nullptr, (options.original_user + L"\\replay").c_str(), nullptr);
    }
    SHCreateDirectoryExW(nullptr, options.candidate_user.c_str(), nullptr);
    load_inputs();
    if (!options.save.empty()) {
        _wfopen_s(&recording, options.save.c_str(), L"w");
        if (!recording) throw std::runtime_error("cannot create input recipe");
        std::fprintf(recording, "seed %04x\n", options.seed);
        for (auto& s : options.steps) std::fprintf(recording, "at %u %08x\n", s.tick, s.bits);
        std::fflush(recording);
    }
    wchar_t name[100]; DWORD pid = GetCurrentProcessId();
    swprintf_s(name, L"Local\\TH18Compare-%lu-Ready", pid);
    ready = CreateEventW(nullptr, FALSE, FALSE, name);
    swprintf_s(name, L"Local\\TH18Compare-%lu-Resume", pid);
    resume = CreateEventW(nullptr, FALSE, FALSE, name);
    swprintf_s(name, L"Local\\TH18Compare-%lu-State", pid);
    mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(CompareChannel), name);
    channel = static_cast<CompareChannel*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(CompareChannel)));
    std::memset(channel, 0, sizeof(*channel));
    if (!options.candidate_trace_only) launch(original.process, options.original, L"", true);
    launch(candidate, options.candidate, L"--compare-ipc " + std::to_wstring(pid) +
        (options.display_60hz ? L" --display-60hz" : L"") +
        (options.candidate_thprac ? L" --thprac" : L"") +
        L" --game-dir \"" + options.game + L"\" --user-dir \"" + options.candidate_user + L"\"", false);
    if (options.candidate_trace_only)
        std::printf("START candidate_pid=%lu; waiting for title input readiness\n", candidate.dwProcessId);
    else std::printf("START original_pid=%lu candidate_pid=%lu; waiting for title input readiness\n",
        original.process.dwProcessId, candidate.dwProcessId);
    std::fflush(stdout);
    if ((!options.candidate_trace_only && !next_original()) || !next_candidate()) return process_result;
    if (!options.candidate_trace_only) seed_original();
    channel->seed = options.seed; channel->initialize = 1;
    SetEvent(resume);
    if (!next_candidate()) return process_result;
    channel->initialize = 0;
    if (options.candidate_trace_only) return run_candidate_trace();
    if (options.fast) {
        // Both processes are still held at MenuReady after seed synchronization.
        disable_original_pacing_waits();
        std::puts("FAST original pacing waits disabled; Present=IMMEDIATE; A/B and strict comparisons retained");
        std::fflush(stdout);
    }
    capture(current_original, MenuReady);
    previous_original = current_original;
    previous_candidate = current_candidate;
    have_previous = true;
    std::printf("ALIGNED menu-ready tick=0 seed=%04x fields=%u\n", options.seed, kCompareFieldCount);
    if (options.export_replay_frames) export_field_names();
    if (options.live) {
        std::puts("LIVE: operate the ORIGINAL window (left); configured keyboard/XInput/DI input is mirrored.\n"
            "Running now. Ctrl+C, console q, or closing either game ends both. --observe keeps running after differences.");
        SetForegroundWindow(original.window);
    } else std::puts("c=continue s=step q=quit");
    bool matched = compare();
    bool difference_seen = !matched;
    if (!matched && options.batch && !options.observe) return 1;
    if (matched) std::puts("MATCH tick=0 phase=menu-ready");
    uint32_t stop_tick = 0;
    bool pause = (!options.batch && !options.live) || (!matched && !options.observe);
    for (;;) {
        if (pause && !commands(stop_tick)) break;
        if (interrupted || (options.live && _kbhit() && _getch() == 'q')) break;
        const bool original_boundary = current_original.phase == FrameEnd || current_original.phase == MenuReady;
        const bool candidate_boundary = current_candidate.phase == FrameEnd || current_candidate.phase == MenuReady;
        const bool frame_boundary = original_boundary && candidate_boundary;
        // After a divergent branch, only a side still inside this logic frame
        // advances. A side already at FrameEnd cannot sample the next input
        // until both have completed the current frame.
        const bool advance_original = frame_boundary || !original_boundary;
        const bool advance_candidate = frame_boundary || !candidate_boundary;
        const uint32_t bits = frame_boundary && !options.live ? scheduled_input(current_original.tick + 1) : original.bits;
        if (current_original.phase == FrameEnd && current_candidate.phase == FrameEnd) {
            previous_original = current_original; previous_candidate = current_candidate; have_previous = true;
        }
        original.bits = channel->input = bits;
        const uint32_t border_tick = current_original.fields[FieldPlayer] == 0 ? 66816 :
                                     current_original.fields[FieldPlayer] == 2 ? 59337 : 0;
        if (!border_armed && border_tick && frame_boundary && current_original.phase == FrameEnd &&
            current_original.tick + 1 == border_tick && current_original.fields[FieldStage] == 7) {
            for (uint32_t site : border_sites) add_hook(site);
            border_armed = true;
        }
        if (border_armed && frame_boundary && current_original.phase == FrameEnd && current_original.tick == border_tick) {
            for (auto& h : original.hooks)
                if (std::find(std::begin(border_sites), std::end(border_sites), h.address) != std::end(border_sites)) patch(h, false);
        }
        if (!laser_birth_armed && frame_boundary && current_original.phase == FrameEnd && current_original.fields[FieldStage] == 3 &&
            current_original.fields[FieldReplayFrame] == kCompareLaserFirstFrame - 1) {
            native_laser_births.clear();
            add_hook(laser_birth_site);
            laser_birth_armed = laser_birth_active = true;
        }
        if (laser_birth_active && frame_boundary && current_original.phase == FrameEnd && current_original.fields[FieldStage] == 3 &&
            current_original.fields[FieldReplayFrame] == kCompareLaserLastFrame) {
            laser_birth_active = false;
            for (auto& h : original.hooks) if (h.address == laser_birth_site) patch(h, false);
        }
        if (!cancel_armed && frame_boundary && current_original.phase == FrameEnd && current_original.tick == 33921 &&
            current_original.fields[FieldStage] == 3 && current_original.fields[FieldReplayFrame] == 13481) {
            native_cancel = {};
            native_cancel.tick = 33922;
            cancel_source = 1;
            for (uint32_t site : cancel_sites) add_hook(site);
            cancel_armed = cancel_active = true;
        }
        if (!homing_armed && frame_boundary && current_original.phase == FrameEnd && current_original.tick == 14525 &&
            current_original.fields[FieldStage] == 2 && current_original.fields[FieldReplayFrame] == 4564) {
            for (uint32_t site : homing_sites) add_hook(site);
            homing_armed = true;
        }
        if (!visual_rng_armed && frame_boundary && current_original.phase == FrameEnd &&
            ((current_original.tick == 15840 && current_original.fields[FieldStage] == 2 && current_original.fields[FieldReplayFrame] == 5879) ||
             (current_original.tick == 16295 && current_original.fields[FieldStage] == 7 && current_original.fields[FieldReplayFrame] == 16112))) {
            native_visual_rng = {};
            native_visual_rng.tick = current_original.tick + 1;
            visual_rng_phase = 0;
            visual_rng_boundary(0);
            for (uint32_t site : visual_rng_sites) add_hook(site);
            visual_rng_armed = visual_rng_active = true;
        }
        if (advance_original) {
            if (original_boundary) native_border_spawns.clear();
            release_original();
        }
        // In live mode the original's next hardware sample releases the
        // candidate. Intra-frame checkpoints retain the already sampled input.
        if (advance_candidate && (!options.live || !frame_boundary)) SetEvent(resume);
        if ((advance_original && !next_original()) || (advance_candidate && !next_candidate()))
            return process_result ? process_result : difference_seen ? 1 : 0;
        channel->initialize = 0;
        if (options.export_replay_frames) {
            // The status already names the next stage during the outgoing
            // shop transition. StageStart precedes the replay clock reset.
            if (advance_original && current_original.phase == StageStart)
                std::printf("TRACE18-STAGE original %u\n", current_original.fields[FieldStage]);
            if (advance_candidate && current_candidate.phase == StageStart)
                std::printf("TRACE18-STAGE candidate %u\n", current_candidate.fields[FieldStage]);
        }
        if (current_original.phase == FrameEnd && current_candidate.phase == FrameEnd &&
            current_original.tick == current_candidate.tick)
            compare_border_spawns();
        matched = compare(!options.observe || !difference_seen);
        difference_seen |= !matched;
        if (current_original.phase == FrameEnd && current_candidate.phase == FrameEnd) {
            if (options.export_replay_frames) {
                export_frame("original", current_original);
                export_frame("candidate", current_candidate);
                if (current_original.replay_end_open && current_candidate.replay_end_open)
                    return difference_seen ? 1 : 0;
            }
            if (options.observe &&
                ((current_original.replay_end_open && !previous_original.replay_end_open) ||
                 (current_candidate.replay_end_open && !previous_candidate.replay_end_open)))
                std::printf("%s tick=%u original=%u candidate=%u original_frame=%u candidate_frame=%u "
                    "score_div10=%u/%u graze=%u/%u graze_total=%u/%u\n",
                    border_spawn_totals.original || border_spawn_totals.candidate ? "BORDER_REPLAY_END" : "REPLAY_END",
                    original.tick, current_original.replay_end_open, current_candidate.replay_end_open,
                    current_original.fields[FieldReplayFrame], current_candidate.fields[FieldReplayFrame],
                    current_original.fields[FieldScore], current_candidate.fields[FieldScore],
                    current_original.fields[FieldGraze], current_candidate.fields[FieldGraze],
                    current_original.fields[FieldGrazeTotal], current_candidate.fields[FieldGrazeTotal]);
            if (options.observe && (original.tick % 300 == 0 || original.tick == 1 ||
                    current_original.fields[FieldLives] != previous_original.fields[FieldLives] ||
                    current_candidate.fields[FieldLives] != previous_candidate.fields[FieldLives] ||
                    current_original.fields[FieldPlayerState] != previous_original.fields[FieldPlayerState] ||
                    current_candidate.fields[FieldPlayerState] != previous_candidate.fields[FieldPlayerState])) {
                const auto* a = current_original.fields; const auto* b = current_candidate.fields;
                std::printf("OBSERVE tick=%u/%u stage=%u/%u replay_frame=%u/%u app=%u/%u player_state=%u/%u lives=%d/%d bombs=%d/%d score=%u/%u exact=%s\n",
                    current_original.tick, current_candidate.tick, a[FieldStage], b[FieldStage],
                    a[FieldReplayFrame], b[FieldReplayFrame], a[FieldState], b[FieldState],
                    a[FieldPlayerState], b[FieldPlayerState], int(a[FieldLives]), int(b[FieldLives]),
                    int(a[FieldBombs]), int(b[FieldBombs]), a[FieldScore], b[FieldScore], matched ? "yes" : "no");
            }
            if (!options.observe && matched && (original.tick % 300 == 0 || original.tick == 1 ||
                    current_original.fields[FieldLives] != previous_original.fields[FieldLives] ||
                    current_original.fields[FieldPlayerState] != previous_original.fields[FieldPlayerState]))
                std::printf("MATCH tick=%u stage=%u replay_frame=%u player_state=%u lives=%d bombs=%d\n", original.tick,
                    current_original.fields[FieldStage], current_original.fields[FieldReplayFrame],
                    current_original.fields[FieldPlayerState], int(current_original.fields[FieldLives]),
                    int(current_original.fields[FieldBombs]));
            if (options.limit && original.tick >= options.limit) {
                std::printf("LIMIT tick=%u stage=%u replay_frame=%u matched=%s\n", original.tick,
                    current_original.fields[FieldStage], current_original.fields[FieldReplayFrame], matched ? "yes" : "no");
                std::printf("LIMIT_STATE app=%u/%u menu=%d/%d substate=%d/%d replay_end=%u/%u\n",
                    current_original.fields[FieldState], current_candidate.fields[FieldState],
                    int(current_original.fields[FieldMenuState]), int(current_candidate.fields[FieldMenuState]),
                    int(current_original.fields[FieldMenuSubstate]), int(current_candidate.fields[FieldMenuSubstate]),
                    current_original.replay_end_open, current_candidate.replay_end_open);
                return (options.observe ? difference_seen : !matched) ? 1 : 0;
            }
            pause = (!matched && !options.observe) || (stop_tick && original.tick >= stop_tick);
        } else {
            if (options.observe) { std::puts("OBSERVE BEFORE REPLAY RESTORE"); print_pair(current_original, current_candidate); }
            pause = !matched && !options.observe;
        }
        std::fflush(stdout);
        if (!matched && options.batch && !options.observe) return 1;
    }
    return (options.observe ? difference_seen : !matched) ? 1 : 0;
}
}
int wmain(int argc, wchar_t** argv) {
    wchar_t exe[1024]; GetModuleFileNameW(nullptr, exe, 1024);
    const auto root = fullpath(parent(exe) + L"\\..\\..\\..\\..");
    options.original = root + L"\\toolchains\\game18\\th18.exe";
    options.candidate = root + L"\\ports\\th18\\build\\native\\th18.exe";
    options.original_user = parent(options.candidate) + L"\\compare-original";
    options.candidate_user = parent(options.candidate) + L"\\compare-candidate";
    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (arg == L"--help") {
            std::puts("compare18 [--original EXE] [--candidate EXE]\n"
                "  [--original-user-dir DIR] [--candidate-user-dir DIR]\n"
                "  [--compare-load INPUT] [--compare-save INPUT] [--compare-seed N]\n"
                "  [--limit FRAMES] [--batch] [--observe] [--fast] [--live] [--offscreen] [--display-60hz]\n"
                "Defaults: toolchains/game18/th18.exe and ports/th18/build/native/th18.exe;\n"
                "separate compare-original/compare-candidate profiles beneath build/native.\n"
                "Commands: s=one frame, c=continue until next difference, n N=run N frames,\n"
                "u HEX=set input from next frame, p=current/previous, q=close both processes.\n"
                "Input recipe: seed HEX; at TICK HEX (tick 1 follows title readiness).\n"
                "--batch exits on first difference; default mode keeps both stopped.\n"
                "--live starts immediately: operate the original window (left), using its configured keyboard/XInput/DI.\n"
                "The first hardware sample of each logic frame supplies both games; u and recipe actions are inactive.\n"
                "Use --live --observe --compare-save INPUT to keep playing and save action changes plus the first difference.\n"
                "Live keeps normal original pacing unless --fast is explicitly selected. Ctrl+C or closing a game ends both.\n"
                "--fast removes original pacing waits and forces immediate Present without skipping A/B or comparisons.\n"
                "--display-60hz supplies 60 Hz for the D3D9 and GDI refresh queries in both Win32 games.\n"
                "--offscreen places both game windows below every monitor instead of side by side; they stay restored.\n"
                "--export-replay-frames streams decoded FrameEnd rows to the replay-verifier until ReplayEnd.\n"
                "--candidate-trace-only --game-dir DIR captures only the reconstructed game's existing IPC stream.\n"
                "--candidate-thprac enables thprac in the reconstructed game.\n"
                "--observe continues after differences, printing the first raw difference and paired progress;\n"
                "exact fields and pre-restore observations are retained. Exit 1 means a raw difference occurred.");
            return 0;
        }
        if (arg == L"--original") options.original = argv[++i];
        else if (arg == L"--candidate") options.candidate = argv[++i];
        else if (arg == L"--original-user-dir") options.original_user = argv[++i];
        else if (arg == L"--candidate-user-dir") options.candidate_user = argv[++i];
        else if (arg == L"--compare-load") options.load = argv[++i];
        else if (arg == L"--compare-save") options.save = argv[++i];
        else if (arg == L"--compare-seed") options.seed = wcstoul(argv[++i], nullptr, 0);
        else if (arg == L"--limit") options.limit = wcstoul(argv[++i], nullptr, 10);
        else if (arg == L"--batch") options.batch = true;
        else if (arg == L"--observe") options.observe = true;
        else if (arg == L"--fast") options.fast = true;
        else if (arg == L"--live") options.live = true;
        else if (arg == L"--offscreen") options.offscreen = true;
        else if (arg == L"--display-60hz") options.display_60hz = true;
        else if (arg == L"--export-replay-frames") options.export_replay_frames = true;
        else if (arg == L"--candidate-trace-only") options.candidate_trace_only = true;
        else if (arg == L"--candidate-thprac") options.candidate_thprac = true;
        else if (arg == L"--game-dir") options.game = argv[++i];
    }
    if (options.original.empty() || options.candidate.empty() || options.original_user.empty() || options.candidate_user.empty()) {
        std::puts("compare18 --original EXE --candidate EXE --original-user-dir DIR --candidate-user-dir DIR\n"
                  "  [--compare-load INPUT] [--compare-save INPUT] [--compare-seed N] [--limit FRAMES] [--batch] [--observe] [--fast] [--live] [--offscreen] [--display-60hz]");
        return 2;
    }
    SetConsoleCtrlHandler(interrupt, TRUE);
    // Either the launcher or the executable's file label can lower this process.
    // A worktree's build directory can itself inherit Low; rebuilding there
    // preserves that label even when the executable is launched from Explorer.
    HANDLE token; OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token);
    DWORD size = 0; GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &size);
    std::vector<uint8_t> token_data(size);
    GetTokenInformation(token, TokenIntegrityLevel, token_data.data(), size, &size);
    auto* label = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(token_data.data());
    DWORD integrity = *GetSidSubAuthority(label->Label.Sid, *GetSidSubAuthorityCount(label->Label.Sid) - 1);
    CloseHandle(token);
    if (integrity < SECURITY_MANDATORY_MEDIUM_RID) {
        std::fprintf(stderr, "compare18: controller process is Low integrity (RID=%lu).\n"
            "The launcher or executable has a Low integrity label; original-game inspection requires Medium.\n"
            "Check this EXE and its build directory with icacls. Rebuilding inside a Low-labelled directory\n"
            "keeps that label; correct it before launching from a normal desktop terminal.\n", integrity);
        return 2;
    }
    int result;
    try { result = run(); }
    catch (const std::exception& e) { std::fprintf(stderr, "compare18: %s\n", e.what()); result = 2; }
    const auto& border = border_spawn_totals;
    if (border.original || border.candidate) {
        std::printf("BORDER_TOTALS original=%llu candidate=%llu paired=%llu count_diff_frames=%llu order_diffs=%llu branch_diffs=%llu xy_diffs=%llu z_diffs=%llu\n",
            border.original, border.candidate, border.paired, border.count_frames, border.order, border.branch, border.xy, border.z);
        std::printf("BORDER_CHOICES near_near=%llu near_far=%llu far_near=%llu far_far=%llu\n",
            border.choices[0][0], border.choices[0][1], border.choices[1][0], border.choices[1][1]);
    }
    cleanup();
    return result;
}
