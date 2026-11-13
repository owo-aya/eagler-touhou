#include "stage/stage.h"

#include <cstdlib>
#include <cstring>
#include <algorithm>
#ifdef TH18_SDL
#include <SDL3/SDL_timer.h>
#else
#include <windows.h>
#endif
#include <chrono>

#include "core/app.h"
#include "dev/compare.h"
#include "presentation/title.h"
#include "storage/storage.h"
#include "presentation/msg.h"
#include "presentation/sound.h"
#include "gameplay/score_data.h"
#include "gameplay/shop.h"
#include "gameplay/spell.h"
#include "gameplay/pickups.h"
#include "replay/replay.h"
#include "core/input.h"
#include "core/rng.h"
#include "core/x87.h"
#include "platform/win32_app.h"
#include "platform/gfx.h"
#include "presentation/anm.h"
#include "presentation/text.h"
#include "player/player.h"
#include "player/bomb.h"
#include "cards/card_manager.h"
#include "cards/card_profile.h"
#include "presentation/trophy.h"
#include "core/game_session.h"
#include "projectiles/laser.h"
#include "resources/dat.h"
#include "stage/enemy.h"
#include "stage/session.h"
#include "stage/ecl_format.h"
#include "stage/ecl_vm.h"
#include "stage/hud.h"
#include "stage/background.h"
#include "storage/storage.h"

static void draw_clear_bonus();
static volatile bool g_stage_loaded;
static bool g_stage_started;
static uint32_t g_stage_load_flags; // DAT_004cccc8 masks 0x1/0x2/0x8: restart/transfer/continue.

namespace stage {
static Shop* active_shop;
static Thread* shop_task;
bool shop_active() {return active_shop!=nullptr;}

Stage* g_stage = nullptr;
static void* g_cached_msg; // DAT_00570918, retained by 43b350 when load flags &9.
uint32_t g_hud_high_score;
int32_t g_hud_high_score_continues;
float g_speed_scale = 1.0f;

static void set_pause_tree_visible(AnmVm* vm, bool visible) {
    if(visible)vm->flags2|=2u;else vm->flags2&=~2u;
    for(AnmVm* child=vm->child_head;child;child=child->sibling_next)
        set_pause_tree_visible(child,visible);
}

void stage_set_pause_vm_visible(bool visible) {
    if(g_stage->vm114)set_pause_tree_visible(g_stage->vm114,visible);
}

// .data 0x4c93f0 资源名表：每关 std/ecl/msg a-d/logo.anm 这些文件名。
// 同区 0x4c9410 另有一张 9 项表（含旧版 anm 名 th18_03/th17_04），运行时是否使用未确认。
const StageResources& stage_resources(StageId id) {
    static const StageResources kStages[] = {
        {"st01.std", "st01.ecl", "st01a.msg", "st01b.msg", "st01c.msg", "st01d.msg", "st01logo.anm"},
        {"st02.std", "st02.ecl", "st02a.msg", "st02b.msg", "st02c.msg", "st02d.msg", "st02logo.anm"},
        {"st03.std", "st03.ecl", "st03a.msg", "st03b.msg", "st03c.msg", "st03d.msg", "st03logo.anm"},
        {"st04.std", "st04.ecl", "st04a.msg", "st04b.msg", "st04c.msg", "st04d.msg", "st04logo.anm"},
        {"st05.std", "st05.ecl", "st05a.msg", "st05b.msg", "st05c.msg", "st05d.msg", "st05logo.anm"},
        {"st06.std", "st06.ecl", "st06a.msg", "st06b.msg", "st06c.msg", "st06d.msg", "st06logo.anm"},
        {"st07.std", "st07.ecl", "st07a.msg", "st07b.msg", "st07c.msg", "st07d.msg", "st07logo.anm"},
    };
    return kStages[static_cast<int32_t>(id) - 1];
}

// 0x0048d9d0：解析单个 .ecl 文件数据。
//   文件头 0x24 字节；include 区长度 header.include_size 从 +0x24 起；
//   子程序偏移表紧随其后（u32 × sub_count，相对文件起点）；
//   之后是 sub_count 个 NUL 结尾的子程序名；名字按序对应偏移表。
//   每个子程序数据 = 文件起点 + offset（"ECLH" 头 +0x10 之后是指令流）。
int32_t parse_ecl_file(void* ecl_resource, const void* file_data) {
    auto* res = static_cast<ecl::EclResource*>(ecl_resource);
    const auto* data = static_cast<const uint8_t*>(file_data);
    const auto* header = static_cast<const ecl::FileHeader*>(file_data);

    const int32_t file_subs = static_cast<int32_t>(header->sub_count);
    const auto* offsets = reinterpret_cast<const uint32_t*>(data + ecl::kHeaderSize + header->include_size);
    const char* name = reinterpret_cast<const char*>(
        data + (header->sub_count + 9) * 4 + header->include_size);

    // 本文件的子程序表（名字已按文件内顺序给出，按名字插入到全局升序表）。
    auto* file_entries = new ecl::SubEntry[file_subs];
    for (int32_t i = 0; i < file_subs; ++i) {
        file_entries[i].name = name;
        file_entries[i].data = data + offsets[i];
        name += std::strlen(name) + 1;
    }

    const int32_t old_count = res->sub_count;
    auto* merged = new ecl::SubEntry[old_count + file_subs];
    int32_t old_i = 0;
    int32_t new_i = 0;
    int32_t out_i = 0;
    while (old_i < old_count && new_i < file_subs) {
        if (std::strcmp(res->subs[old_i].name, file_entries[new_i].name) < 0) {
            merged[out_i++] = res->subs[old_i++];
        } else {
            merged[out_i++] = file_entries[new_i++];
        }
    }
    while (old_i < old_count) merged[out_i++] = res->subs[old_i++];
    while (new_i < file_subs) merged[out_i++] = file_entries[new_i++];

    delete[] res->subs;
    delete[] file_entries;
    res->subs = merged;
    res->sub_count = old_count + file_subs;

    // +0xc 记录已加载文件的数据指针（同名/包含链的递归加载按文件序号追加）。
    auto** files = new void*[res->file_index + 1];
    for (int32_t i = 0; i < res->file_index; ++i) files[i] = res->files[i];
    files[res->file_index] = const_cast<void*>(file_data);
    delete[] res->files;
    res->files = files;
    ++res->file_index;

    load_ecl_includes(res, const_cast<uint8_t*>(data) + ecl::kHeaderSize);
    return 0;
}

// 0x0042da90：处理 include 区。布局见 ecl_format.h 的 AnimList/EclIncludeList。
// ANIM 项由 ANM 运行时加载（0x004867e0）；ECLI 项递归走 load_ecl_file（vtable[0]）。
void load_ecl_includes(void* ecl_resource, void* include_block) {
    auto* res = static_cast<ecl::EclResource*>(ecl_resource);
    auto* block = static_cast<uint8_t*>(include_block);
    auto* anim_list = reinterpret_cast<const ecl::AnimList*>(block);
    const char* name = reinterpret_cast<const char*>(block) + 8;
    for (uint32_t i = 0; i < anim_list->count; ++i) {
        res->animations[i] = anm_get(10 + i, name);
        if (res->animation_count < i + 1) res->animation_count = i + 1;
        name += std::strlen(name) + 1;
    }

    uintptr_t ecl_list_addr = reinterpret_cast<uintptr_t>(name);
    ecl_list_addr = (ecl_list_addr + 3) & ~static_cast<uintptr_t>(3);
    auto* ecl_list = reinterpret_cast<const ecl::EclIncludeList*>(ecl_list_addr);
    const char* ecl_name = reinterpret_cast<const char*>(ecl_list_addr) + 8;
    for (uint32_t i = 0; i < ecl_list->count; ++i) {
        load_ecl_file(ecl_resource, ecl_name);
        ecl_name += std::strlen(ecl_name) + 1;
    }
}

// 0x0042d3e0：从 th18.dat 读入 .ecl 后解析。
int32_t load_ecl_file(void* ecl_resource, const char* name) {
    size_t size = 0;
    void* data = dat_read(name, &size);
    return parse_ecl_file(ecl_resource, data);
}

// 0x0042dc20 的端口组合版本：EclResourceInf 构造（0x1098 字节）+ 按名字加载。
void* ecl_resource_create(const char* name) {
    auto* res = new ecl::EclResource{};
    res->vtable = nullptr;
    res->file_index = 0;
    res->sub_count = 0;
    res->files = nullptr;
    res->subs = nullptr;
    load_ecl_file(res, name);
    return res;
}

// 0x0042d210 的端口版本：释放 EclResourceInf 里 parse 分配的数组与文件数据。
void ecl_resource_destroy(void* ecl_resource) {
    if (ecl_resource == nullptr) return;
    auto* res = static_cast<ecl::EclResource*>(ecl_resource);
    for(uint32_t i=0;i<8;++i)anm_release_resource(10+i);
    for (int32_t i = 0; i < res->file_index; ++i) free(res->files[i]);
    delete[] res->files;
    delete[] res->subs;
    delete res;
}

// 0x0043a730：关卡数据载入。原版顺序：
//   1) ANM 0x00486880(6, DAT_004cf428[9]) → stage+0x160（st0Nlogo.anm，A 队 ANM 运行时）
//   2) 对话 .msg：DAT_004cf428[5 + (DAT_004cccf8 + DAT_004cccf4)] 读入 → stage+0x1b4
//   3) 置 stage+0x14c bit0；仅旧 bit0 为 0 时清 +0x148；+0x140/+0x144 = 0；+0x13c = -1；
//      +0x158 = DAT_004cccfc；+0x1b8 / +0x1c0 = -1。
// 端口：msg 名按角色编号在 msg_a..d 里选（原版用 DAT_004cccf4/cccf8 两个索引相加）。
int32_t stage_load_data(Stage& stage) {
    const StageResources& res = stage_resources(static_cast<StageId>(session().stage));
    stage.logo_anm = anm_get(6, res.logo_anm);
    if(stage.logo_anm==nullptr)return -1;
    stage.msg_data=g_cached_msg;g_cached_msg=nullptr;
    if(stage.msg_data==nullptr) {
        size_t msg_size=0;
        const char* msg_name=(&res.msg_a)[session().player];
        stage.msg_data=file_read(msg_name,&msg_size,false);
        if(stage.msg_data==nullptr)return -1;
    }
    stage.field13c = -1;
    stage.field140 = 0;
    stage.field144 = 0;
    if((stage.flags14c&1u)==0)stage.field148=0;
    stage.flags14c |= 1u;
    stage.displayed_score = g_status.score;
    stage.field1b8 = -1;
    stage.field1c0 = -1;

    return 0;
}

// 43b350: release per-stage GUI data while preserving the GUI owner on transfers.
static void stage_unload_data(Stage& stage) {
    if((g_stage_load_flags&9)==0)anm_release_resource(6);
    else anm_mark_resource_vms(6);
    stage.logo_anm=nullptr;
    msg_unload();stage.dialog_active=0;
    if((g_stage_load_flags&9)==0) {free(stage.msg_data);stage.msg_data=nullptr;}
    g_cached_msg=stage.msg_data;
    if(stage.task_logic)stage.task_logic->flags&=~2u;
    stage.flags|=0xe0u;
}

// 0x0043b800：关卡对象构造。原版顺序：分配 0x2cc + *flags0 |= 2 → 等资源 →
// 0x00486880(5, "fronttr.anm") → +0x2c0 → 0x0043a730 载入数据 → 挂三线程。
Stage* stage_create() {
    auto* stage = new Stage{};
    stage->flags0 = 2;
    g_stage = stage;
    title_wait_foreground(); // 43b800 waits for 43a870 before using slot 5.
    stage->front_anm=anm_get(5,"fronttr.anm");
    if(stage->front_anm==nullptr || stage_load_data(*stage)!=0) {
        stage_destroy(stage);
        return nullptr;
    }
    msg_load(stage->msg_data,static_cast<AnmResource*>(stage->logo_anm));

    stage->task_logic = thread_create(stage_logic);
    stage->task_logic->flags &= ~2u;
    thread_set_priority(stage->task_logic, 0x21);
    thread_set_ctx(stage->task_logic, stage);
    thread_enqueue_logic(stage->task_logic);

    stage->task_bg = thread_create(stage_bg_task);
    stage->task_bg->flags &= ~2u;
    thread_set_priority(stage->task_bg, 0x35);
    thread_enqueue_render(stage->task_bg);

    stage->task_hud = thread_create(stage_hud_render);
    stage->task_hud->flags &= ~2u;
    thread_set_priority(stage->task_hud, 0x31);
    thread_set_ctx(stage->task_hud, stage);
    thread_enqueue_render(stage->task_hud);
    return stage;
}

// 0x0043b560：关卡对象析构（线程 + ANM/表现句柄 + msg 数据）。
void stage_destroy(Stage* stage) {
    stage_unload_data(*stage);
    hud_destroy(); // 43b350 owns the GUI VMs, before Player and slot9 are destroyed.
    thread_remove(stage->task_logic);
    thread_remove(stage->task_bg);
    thread_remove(stage->task_hud);
    if (stage->clear_vm) anm_vm_free(stage->clear_vm);
    if (stage->clear_secondary_vm) anm_vm_free(stage->clear_secondary_vm);
    anm_mark_resource_vms(5);
    g_stage = nullptr;
    delete stage;
}

// 0x0043bb70：关卡逻辑线程（A 队 0x21）。已确认的每帧部分：
//   flags bit0x100 时清 +0x1a4 并推进清关计时；新会话开战前仍然推进。
//   计时按全局速度缩放 g_speed_scale（DAT_004ccbf0）推进：0.99 < s < 1.01 时
//   wave_current += 1 且 wave_frac += 1.0，否则 wave_frac += s、wave_current = (int)wave_frac；
//   flags bit0x1800 时再推进一次；达到 +0x1ac 的 wave_target 时切 0x800/0x1000 位并清计数。
// 场景计时器、BGM/音效、Boss 血条等其余分支待 P1 后续片。
ThreadStatus stage_logic(void* ctx) {
    auto& stage = *static_cast<Stage*>(ctx);
    const float speed = g_speed_scale;
    if ((stage.flags & 0x100) != 0) {
        stage.field1a4 = 0;
        stage.wave_prev = stage.wave_current;
        if (speed > 0.99f && speed < 1.01f) {
            stage.wave_current += 1;
            stage.wave_frac += 1.0f;
        } else {
            stage.wave_frac += speed;
            stage.wave_current = static_cast<int32_t>(stage.wave_frac);
        }
    }

    if ((stage.flags & 0x1800) != 0) {
        stage.wave_prev = stage.wave_current;
        if (speed > 0.99f && speed < 1.01f) {
            stage.wave_current += 1;
            stage.wave_frac += 1.0f;
        } else {
            stage.wave_frac += speed;
            stage.wave_current = static_cast<int32_t>(stage.wave_frac);
        }
    }

    if ((stage.flags&0x1800)!=0 && stage.wave_target <= stage.wave_current) {
        stage.flags ^= 0x1800;
        stage.wave_current = 0;
        stage.wave_frac = 0.0f;
        stage.wave_prev = 0;
    }
    if(!stage_session_started())return THREAD_CONTINUE;
    static int logic_calls = 0;
    if (logic_calls < 8) { storage_log("stage_logic #%d", logic_calls); ++logic_calls; }
    ++session().logic_frame;
    g_status.score=session().score;
    hud_update();
    // 43bb70: Boss HUD/name precedes MSG (43c8aa), then ANM runs at A0x22.
    msg_update();
    stage.dialog_active=msg_active();
    hud_update_boss_marker(); // 43c93b: follows MSG, before the first ANM queue.
    return THREAD_CONTINUE;
}

// 0x0043cd00：B 队 0x31；清关数字沿 +0x108 的 alpha 绘制，直到 VM 被删除。
ThreadStatus stage_hud_render(void* ctx) {
    hud_render();
    draw_clear_bonus();
    return THREAD_CONTINUE;
}

// 0x0043d700：B 队 0x35 的空任务，恒返回 1。
ThreadStatus stage_bg_task(void* ctx) {
    return THREAD_CONTINUE;
}

}  // namespace stage

// 关卡会话（原版全局 DAT_004cf2e4，0xd8 字节对象，FUN_004437b0 创建、0x4424e0 初始化）。
// 原版会话对象本身不存关卡/管理器指针（那些在 DAT_004cf2e0/0x2d0/0x3f4/0x40c 全局），
// 端口同样用全局，字段偏移按原版：+0x004 A 队任务、+0x008 B 队任务、+0x010 事件计时、
// +0xb0 位标志、+0xb4 结束倒计时、+0xb8 结束等待、+0xd0 创建参数、+0xd4 重试计数。
struct StageSession {
    uint32_t field000;       // +0x000
    Thread* task_logic;      // +0x004 A 队会话任务（0x00443d70 → 0x00443860）
    Thread* task_render;     // +0x008 B 队会话任务（0x00443d80）
    uint32_t field00c;       // +0x00c
    int32_t event_timer;     // +0x010 道具/事件计时（0/0x1e/5 分支）
    uint8_t pad014[0x24 - 0x14];
    int32_t wave;            // +0x024 ECL524
    uint8_t pad028[0xb0 - 0x28];
    volatile uint32_t flags; // +0xb0 位标志（4/8/0x10/0x4000/0x10000 等）
    int32_t ending_frame;    // +0xb4 结束序列帧计数
    int32_t ending_wait;     // +0xb8 结束等待帧数（创建时 0x3c）
    uint8_t pad0bc[0xd0 - 0xbc];
    uint32_t param;          // +0xd0 会话创建参数（0=实际游玩，1=录像播放）
    int32_t retry_counter;   // +0xd4
};
static_assert(sizeof(StageSession) == 0xd8);

static StageSession* g_stage_session = nullptr;
static Thread* g_input_dispatcher;
static Thread* g_clear_fade_logic;
static Thread* g_clear_fade_render;
static float g_clear_fade_time;
static uint32_t g_clear_fade_alpha;
static int64_t g_play_time_frequency;
static int64_t g_play_time_origin;
static double g_play_time_started; // Original GameStatus +0x120 (004ccde0).

static double play_time_seconds() {
#ifdef TH18_SDL
    const int64_t counter=static_cast<int64_t>(SDL_GetPerformanceCounter());
#else
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    const int64_t counter=now.QuadPart;
#endif
    return double(counter-g_play_time_origin)/double(g_play_time_frequency);
}

// 443dc0: only the live session's explicit settlement sites count time.
// Menu time is excluded by replacing the start clock when play resumes.
static void record_play_time() {
    if (g_stage_session->param != 0 || app_context()->next_state == uint32_t(-1) ||
        app_context()->next_state == 3)
        return;
    const double elapsed = play_time_seconds() - g_play_time_started;
    if (elapsed >= 0.0)
        score_add_play_time(session().player, static_cast<uint64_t>(elapsed * 100.0));
    g_play_time_started = play_time_seconds();
}

struct ScreenShake {
    ScreenShake* next;
    Thread* task;
    float time;
    int duration;
    int from;
    int to;
};
static ScreenShake* g_screen_shakes;

// 475c70: A14, two 402740 calls on 4cf280; camera1's negative-X case stays positive.
static ThreadStatus screen_shake_update(void* context) {
    auto* shake = static_cast<ScreenShake*>(context);
    const float speed = stage::g_speed_scale;
    shake->time += speed > 0.99f && speed < 1.01f ? 1.0f : speed;
    if (static_cast<int>(shake->time) < shake->duration) {
        const float amplitude = (shake->to - shake->from) * shake->time / shake->duration + shake->from;
        const uint32_t x = rng_next(card_rng()) % 3;
        const uint32_t y = rng_next(card_rng()) % 3;
        const float offset_x = x == 0 ? 0.0f : x == 1 ? amplitude : -amplitude;
        const float offset_y = y == 0 ? 0.0f : y == 1 ? amplitude : -amplitude;
        gfx_set_camera_shake(1, x == 0 ? 0.0f : amplitude, offset_y);
        gfx_set_camera_shake(3, offset_x, offset_y);
        return THREAD_CONTINUE;
    }
    ScreenShake** link = &g_screen_shakes;
    while (*link != shake) link = &(*link)->next;
    *link = shake->next;
    delete shake;
    return THREAD_DONE;
}

void stage_screen_shake(int duration, int from, int to) {
    auto* shake = new ScreenShake{g_screen_shakes, thread_create(screen_shake_update), 0, duration, from, to};
    g_screen_shakes = shake;
    thread_set_ctx(shake->task, shake);
    thread_set_priority(shake->task, 0x14);
    thread_set_enabled(shake->task, true);
    thread_enqueue_logic(shake->task);
}

struct BombShake {
    BombShake* next;
    Thread* task;
    float time;
    int amplitude, rise, hold, fall;
};
static BombShake* g_bomb_shakes;

// 475e40: shared rise/hold/fall shake, drawing from gameplay RNG (4cf288).
static ThreadStatus bomb_shake_update(void* context) {
    auto* shake = static_cast<BombShake*>(context);
    if (stage_session() == nullptr || (stage_session_flags() & 0x77u) != 0)
        return THREAD_CONTINUE;
    const float speed = stage::g_speed_scale;
    shake->time += speed > 0.99f && speed < 1.01f ? 1.0f : speed;
    const int tick = static_cast<int>(shake->time);
    const int fall_start = shake->rise + shake->hold;
    const int end = fall_start + shake->fall;
    if (tick < end) {
        const float fraction = tick < shake->rise ? shake->time / shake->rise :
            tick < fall_start ? 1.0f : (end - shake->time) / shake->fall;
        const float amplitude = shake->amplitude * fraction;
        const uint32_t x = rng_next() % 3;
        const uint32_t y = rng_next() % 3;
        const float offset_x = x == 0 ? 0.0f : x == 1 ? amplitude : -amplitude;
        const float offset_y = y == 0 ? 0.0f : y == 1 ? amplitude : -amplitude;
        gfx_set_camera_shake(1, offset_x, offset_y);
        gfx_set_camera_shake(3, offset_x, offset_y);
        return THREAD_CONTINUE;
    }
    BombShake** link = &g_bomb_shakes;
    while (*link != shake) link = &(*link)->next;
    *link = shake->next;
    delete shake;
    return THREAD_DONE;
}

void stage_bomb_shake(int amplitude, int rise, int hold, int fall) {
    auto* shake = new BombShake{g_bomb_shakes,
        thread_create(bomb_shake_update), 0, amplitude, rise, hold, fall};
    g_bomb_shakes = shake;
    thread_set_ctx(shake->task, shake);
    thread_set_priority(shake->task, 0x14);
    thread_set_enabled(shake->task, true);
    thread_enqueue_logic(shake->task);
}

// 43cd00: the award follows front111's alpha at the original (224,200).
static void draw_clear_bonus() {
    const auto& st = *stage::g_stage;
    if (st.clear_vm == nullptr) return;
    text_set_group(2);
    text_set_style(4);
    text_set_life(0);
    text_set_size(1, 1);
    text_set_alignment(0, 0);
    text_set_color((st.clear_vm->color & 0xff000000u) | 0xffffffu);
    const TextPos pos{448, 400, 0};
    text_draw_number(text_manager(), &pos, st.clear_bonus);
    text_set_color(0xffffffffu);
    text_set_alignment(1, 1);
    text_set_style(0);
    text_set_group(0);
}

// 475820 / 475750, effect kind 5: 200 scaled frames from clear tick 180.
static ThreadStatus clear_fade_update(void*) {
    const float duration = app_context()->demo_playback ? 60.0f : 200.0f;
    g_clear_fade_alpha = g_clear_fade_time < duration ?
        static_cast<uint32_t>(g_clear_fade_time * 255.0f / duration) : 255u;
    g_clear_fade_time += stage::g_speed_scale;
    return THREAD_CONTINUE;
}

static ThreadStatus clear_fade_render(void*) {
    gfx_select_camera(2);
    struct Vertex { float x, y, z, rhw; uint32_t color; };
    const uint32_t color = g_clear_fade_alpha << 24;
    const float width = 640*gfx_render_scale(), height = 480*gfx_render_scale();
    const Vertex vertices[] = {{0,0,0,1,color}, {width,0,0,1,color},
                              {0,height,0,1,color}, {width,height,0,1,color}};
    gfx_set_texture(nullptr);
    gfx_set_render_state(D3DRS_ZENABLE, FALSE);
    gfx_set_render_state(D3DRS_ALPHATESTENABLE, FALSE);
    gfx_set_render_state(D3DRS_ALPHABLENDENABLE, TRUE);
    gfx_set_render_state(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    gfx_set_render_state(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    gfx_set_render_state(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    gfx_set_render_state(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    gfx_set_texture_stage(D3DTSS_COLOROP, D3DTOP_SELECTARG2);
    gfx_set_texture_stage(D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    gfx_set_texture_stage(D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
    gfx_set_texture_stage(D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    gfx_set_vertex_format(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    gfx_draw_vertices(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(Vertex));
    return THREAD_CONTINUE;
}

StageSession* stage_session() {
    return g_stage_session;
}
bool stage_session_logic_enabled() {
    // 408640 checks A10 enabled, not completion of the Clear entry wait.
    return g_stage_session != nullptr && g_stage_session->task_logic != nullptr &&
        (g_stage_session->task_logic->flags & 2u) != 0;
}
uint32_t stage_load_flags(){return g_stage_load_flags;}
uint32_t stage_session_flags(){return g_stage_session->flags;}
void stage_session_fps_window_end() {
    if(g_stage_session!=nullptr)g_stage_session->flags&=~0x80u;
}
bool stage_session_started(){return g_stage_started;}
bool stage_session_can_pause() {
    return !app_context()->demo_playback && (g_stage_session->task_logic->flags&2)!=0 && (g_stage_session->flags&0x10000)==0 && g_stage_session->event_timer>29;
}
void stage_session_set_paused(bool paused) {
    // 458680 / 458a30 / 458bd0 settle before opening Pause or either result.
    if (paused) record_play_time();
    if(paused)g_stage_session->flags|=0x10;else g_stage_session->flags&=~0x10u;
    if(paused && stage::active_shop)shop_set_paused(stage::active_shop,true);
}

void stage_session_reset_play_time() {
    if (g_stage_session->param == 0) g_play_time_started = play_time_seconds();
}

void stage_session_resume_shop() {
    if(stage::active_shop)shop_set_paused(stage::active_shop,false);
}

void stage_session_set_wave(int wave) {
    g_status.unk_008 = wave;
    g_stage_session->wave = wave;
}

void stage_session_request_shop() {
    g_stage_session->flags |= 0x20000u;
}

// 0x00443d80：B 队会话任务。清 game_data 的 +0xc0/+0xc4/+0xc8/+0xcc（本帧色调/闪烁状态），
// 返回 THREAD_CONTINUE。
ThreadStatus session_render(void* ctx) {
    auto* data = reinterpret_cast<uint8_t*>(game_data());
    *reinterpret_cast<uint32_t*>(data + 0xc0) = 0;
    *reinterpret_cast<uint32_t*>(data + 0xc4) = 0;
    *reinterpret_cast<uint32_t*>(data + 0xc8) = 0;
    *reinterpret_cast<uint32_t*>(data + 0xcc) = 0;
    return THREAD_CONTINUE;
}

// 00444650: shared MSG/ECL stage completion, including the final-stage award.
void stage_finish() {
    StageSession* s = g_stage_session;
    auto& st = *stage::g_stage;
    const int stage = session().stage;
    const int difficulty = static_cast<int>(session().difficulty);
    const bool playback = replay_mode() == ReplayMode::Playback;
    const bool spell_practice = session().mode == GameMode::SpellPractice ||
        (playback && (replay_info().mode_flags & 2) != 0);
    const bool practice = session().mode == GameMode::Practice ||
        (playback && (replay_info().mode_flags & 1) != 0);
    if (playback && (stage == 7 || !replay_has_stage(stage + 1))) {
        laser::open_replay_end();
        return;
    }
    if (!spell_practice) {
        auto* front = anm_get(5, "front.anm");
        AnmVm* clear_vm = anm_vm_alloc(front);
        // 4446cc..444722: copy 407420's initialized template before the
        // caller flags and the first 478580 execution, as for the other GUI VMs.
        anm_vm_bind_script(clear_vm, front, 0x6f);
        clear_vm->flags3 |= 0x1000;
        anm_vm_update(clear_vm);
        anm_queue_add(clear_vm);
        anm_manage_vm(clear_vm, &st.clear_vm);
        // 44474d..444781: publish the running VM before either award field.
        st.clear_bonus = uint32_t(stage) * 1000000u;
        const uint32_t score = g_status.score + st.clear_bonus / 10u;
        g_status.score = std::min(score, 999999999u);
        session().score = g_status.score;
        st.flags |= 0x100;
        st.wave_current = 0;
        st.wave_frac = 0;
        st.wave_prev = -1;
    }
    player_set_shop_active(true);
    if (bomb_active()) bomb_on_stage_end();
    if (practice || spell_practice) {
        if (playback) {
            laser::open_replay_end();
        } else {
            if (spell_practice)
                score_record_spell_practice(session().player, g_status.spell_id, g_status.score);
            else
                // 444650 marks the clear now; 458e40 records the best score
                // after the result menu's opening, for both clear and failure.
                score_data().character[session().player][0x12ef4 + (difficulty * 9 + stage) * 8] = 1;
            laser::open_practice_clear();
        }
        return;
    }
    if (stage < 6) {
        if (!playback)
            score_data().character[session().player][0x12ef4 + (difficulty * 9 + stage) * 8] = 1;
        // 444650 updates the stage before the following MSG 22 selects its fade.
        session().stage = g_status.current_stage = stage + 1;
        app_advance_stage(stage + 1);
        return;
    }
    const bool continued = g_status.continues != 0;
    if (stage == 6) {
        // 4448d1..4448ec: normal clear settles time before the final award.
        s->flags |= 0x4000;
        s->retry_counter = 0;
        st.flags |= 0x10;
        record_play_time();
        const bool has_blank = card_manager_owned(Blank);
        app_context()->ending_index = continued ? session().player + 8 :
            session().player * 2 + (has_blank ? 0 : 1);
        const uint64_t acquired = card_profile_record_clear(session().player, difficulty,
            false, continued, has_blank, g_status.miss);
        for (int id = 0; id < 56; ++id)
            if ((acquired & (uint64_t{1} << id)) != 0)
                trophy_notify(static_cast<CardId>(id), 1);
    } else {
        st.flags |= 0x10;
        // 444b97: only Extra's ending viewer skips the remaining-life award.
        if (app_context()->extra_ending_view >= 0) {
            app_context()->extra_ending_view = -1;
            app_context()->next_state = 4;
            return;
        }
        // 444bd3: Mukade is acquired before Extra's final award.
        if (card_profile_mark_acquired(Mukade)) trophy_notify(Mukade, 1);
    }
    // 444ae5 / 444c0c: both paths publish the same 32-bit award before
    // playback exits; only normal clear gates the bonus by difficulty.
    const uint32_t remaining_bonus = (stage == 7 || unsigned(difficulty) <= 3u) ?
        (uint32_t(g_status.unk_07c) + uint32_t(g_status.lives) * 5u) * 1000000u : 0u;
    const uint32_t score = g_status.score + remaining_bonus / 10u;
    g_status.score = std::min(score, 999999999u);
    session().score = g_status.score;
    st.clear_bonus += remaining_bonus;
    if (stage == 7) {
        score_mark_achievement(session().player + 0xc);
        if (g_status.miss == 0) score_mark_achievement(0x1b);
    }
    if (!playback) score_record_clear(session().player, difficulty, continued);
    if (stage == 7) {
        // 444cc4..444cd5: Extra settles time and ends after the final score.
        record_play_time();
        s->flags |= 0x4000;
        s->retry_counter = 0;
    }
    if (playback) return;
    if (stage == 7) {
        app_context()->ending_index = continued ? session().player + 8 :
            session().player * 2 + (card_manager_owned(Blank) ? 0 : 1);
    }
    app_context()->run_cleared = true;
    replay_finish_run(true);
}

// 00418c20 / 00417880: Shop runs before the pause controller and Session.
static ThreadStatus shop_dispatch(void*) {
    if (!shop_update(stage::active_shop)) return THREAD_CONTINUE;
    replay_shop_result();
    card_manager_shop_exit();
    player_set_shop_active(false);
    player_refresh_power_options();player_refresh_power_options();
    stage::hud_refresh_lives();stage::hud_refresh_bombs();
    shop_destroy(stage::active_shop);
    stage::active_shop = nullptr;
    stage::shop_task = nullptr;
    return THREAD_DONE;
}

// 00443860: session A0x10, including the 120/180/380-frame clear sequence.
ThreadStatus session_update(void* ctx) {
    auto* s = static_cast<StageSession*>(ctx);
    stage::Stage* st = stage::g_stage;
    if ((s->flags & 0x4000) != 0) {
        if ((s->flags & 0x10) != 0) return THREAD_QUIT;
        ++s->retry_counter;
        if (s->param != 0) {
            if (s->retry_counter == 120) laser::open_replay_end();
        } else {
            if (s->retry_counter == 180) {
                g_clear_fade_time = 0;
                g_clear_fade_alpha = 0;
                g_clear_fade_logic = thread_create(clear_fade_update);
                g_clear_fade_logic->flags |= 2;
                thread_set_priority(g_clear_fade_logic, 0x14);
                thread_enqueue_logic(g_clear_fade_logic);
                g_clear_fade_render = thread_create(clear_fade_render);
                thread_set_priority(g_clear_fade_render, 0x59);
                thread_enqueue_render(g_clear_fade_render);
            }
            if (s->retry_counter > 379) {
                // 443902..44393d: hide before restoring the selected saved deck.
                stage::hud_hide_cards();
                card_manager_restore_deck(card_manager()->deck_bank);
                app_context()->next_state = (app_context()->runtime_flags & 0x800u) != 0 ?
                    2 : app_context()->difficulty == 4 ? 0x10 : 0xf;
            }
        }
    }

    // 原版：stage+0x194 bit0x100（Boss 已击破的收尾）且 wave 计数 < 0x78 时先不推进。
    if ((st->flags & 0x100) != 0 && st->wave_current < 0x78 && (s->flags & 0x10) == 0) {
        return THREAD_CONTINUE;
    }

    // The initial/transfer time-zero and time-30 entries run in session_dispatch.
    // An already started final-stage session keeps its separate ending clock.

    if(s->event_timer==5)platform_set_frame_wait_slot(2); // 443a89

    // bit2（重开/退出中的淡出）→ 置 bit7 后继续跑一帧。
    if ((s->flags & 4) != 0) {
        s->flags |= 0x80;
        return THREAD_CONTINUE;
    }

    // 443b05: physical input interrupts Demo; battle input remains replay-fed.
    if (app_context()->demo_playback) {
        if ((input_state().held & 0x80103u) != 0 || (s->flags & 0x70u) != 0)
            app_context()->next_state = 4;
        if (s->event_timer == 0xdd4) {
            g_clear_fade_time = 0;
            g_clear_fade_alpha = 0;
            g_clear_fade_logic = thread_create(clear_fade_update);
            g_clear_fade_logic->flags |= 2;
            thread_set_priority(g_clear_fade_logic, 0x14);
            thread_enqueue_logic(g_clear_fade_logic);
            g_clear_fade_render = thread_create(clear_fade_render);
            thread_set_priority(g_clear_fade_render, 0x5b);
            thread_enqueue_render(g_clear_fade_render);
        } else if (s->event_timer == 0xe10) app_context()->next_state = 4;
    }

    // 443a61..443aff: Session A0x10 advances the visible score before
    // later Player/Enemy/Item tasks can add to the real score this frame.
    const uint32_t actual_score=g_status.score;
    int32_t& shown=st->displayed_score;
    if(actual_score!=uint32_t(shown)) {
        uint32_t step=(actual_score-uint32_t(shown))>>5;
        if(step>=0x8d55e)step=0x8d55e;
        else if(step==0)step=1;
        if(st->score_step<int32_t(step))st->score_step=int32_t(step);
        else step=uint32_t(st->score_step);
        const uint32_t remaining=actual_score-uint32_t(shown);
        if(int32_t(remaining)<int32_t(step)) {
            st->score_step=int32_t(remaining);
            step=remaining;
        }
        shown=int32_t(uint32_t(shown)+step);
        if(int32_t(actual_score)<=shown)st->score_step=0;
    }
    if(int32_t(stage::g_hud_high_score)<shown) {
        stage::g_hud_high_score=uint32_t(shown);
        stage::g_hud_high_score_continues=g_status.continues;
    }

    // 443b05..443c17: consume MSG36 after the entry/bit4 gates, before 0x70.
    if ((s->flags & 0x20000u) != 0) {
        player_set_shop_active(true); // 443bfa: Player enters before 4171b0.
        stage::active_shop = shop_create(session().stage);
        stage::shop_task = thread_create(shop_dispatch);
        stage::shop_task->flags |= 2;
        thread_set_priority(stage::shop_task, 0x0c);
        thread_enqueue_logic(stage::shop_task);
        s->flags &= ~0x20000u;
    }

    // 退出流程：bit4..6 任一置位 → 原版返回 3（THREAD_QUIT）结束会话任务。
    if ((s->flags & 0x70) != 0) return THREAD_QUIT;

    // 结束等待（+0xb0 bit0x10000）：+0xb4 帧计数递增，到 +0xb8 后原版播 BGM/清标志。
    if ((s->flags & 0x10000) != 0) {
        if (s->ending_frame == 0) {
            // 原版此处置 BGM/停止音效，端口等 sound 接口。
        }
        ++s->ending_frame;
        if (s->ending_frame >= s->ending_wait) {
            s->flags &= ~0x10000u;
            s->ending_frame = 0;
        }
    }
    ++g_status.counter_00c;++g_status.counter_010;++g_status.counter_014;
    *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(g_player)+0x47984)=*reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(g_player->sht)+0x28);
    s->field00c=s->event_timer;
    float& event_time=*reinterpret_cast<float*>(s->pad014);event_time+=stage::g_speed_scale;s->event_timer=int32_t(event_time);
    return THREAD_CONTINUE;
}

static ThreadStatus session_dispatch(void* context) {
    auto* s=static_cast<StageSession*>(context);
    if((g_stage_loaded || (s->flags&8)!=0) && !g_stage_started) {
        auto& st=*stage::g_stage;
        // 443860: the retained GUI clock gates the new session's time-zero entry.
        if((st.flags&0x100)!=0 && st.wave_current<120 && (s->flags&0x10)==0)
            return THREAD_CONTINUE;
        if(s->event_timer==0) {
            // 443e8e/443e9b: release both waiting scripts; their alpha still draws.
            if(st.clear_vm)anm_set_label(st.clear_vm,1);
            if(st.clear_secondary_vm)anm_set_label(st.clear_secondary_vm,1);
            st.flags&=~0x100u;
            st.wave_prev=-1;st.wave_current=0;st.wave_frac=0;
            if(s->flags&8) {
                // 443e60's failed-load entry joins the worker and requests
                // state 3 normally, or state 2 when runtime bit800 is set.
                app_join_worker();
                app_context()->next_state=((~app_context()->runtime_flags>>11)&1u)|2u;
                return THREAD_CONTINUE;
            }
            stage_background_create_depth();
            stage_background_initialize_quads();
            if(stage_background_has_previous()) {
                stage_background_begin_transition();
                s->flags|=0x800;
            }
        }
        if((s->flags&0x800)!=0 && s->event_timer<30) {
            // 443e60 returns 0 during transition; 443973 continues the ordinary Session body.
            return session_update(s);
        }
        stage_session_start(s);
    }
    return g_stage_started?session_update(s):THREAD_CONTINUE;
}
static ThreadStatus battle_input_dispatch(void*) {
    // 462940 / 462a50 survive session replacement. The old replay cursor
    // remains live until 462d20 prepares the next stage.
    if(!g_stage_session)return THREAD_CONTINUE;
    if(replay_mode()==ReplayMode::Playback) {
        if(replay_end_menu_opened())return THREAD_CONTINUE; // 462a60, before any input write.
        if(!replay_stage_ready()) {
            input_battle_clear();
            return THREAD_CONTINUE;
        }
        if(stage::active_shop)return THREAD_CONTINUE;
        uint32_t held;
        if(replay_next_input(held))input_battle_update(held);
        else {
            input_battle_clear();
            // 462b07..462b2a: the explicit FFFF frame opens 4588f0 at A0x11.
            if (replay_finished()) laser::open_replay_end();
        }
    } else {
        input_battle_update(input_state().held&0xffffu);
        if(!stage::active_shop)replay_record_input(input_battle_frame(),platform_frame_fps());
    }
    return THREAD_CONTINUE;
}
void stage_dispatchers_init() {
#ifdef TH18_SDL
    g_play_time_frequency=static_cast<int64_t>(SDL_GetPerformanceFrequency());
    g_play_time_origin=static_cast<int64_t>(SDL_GetPerformanceCounter());
#else
    LARGE_INTEGER frequency,origin;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&origin);
    g_play_time_frequency=frequency.QuadPart;
    g_play_time_origin=origin.QuadPart;
#endif
}
void stage_dispatchers_shutdown() {stage_replay_input_destroy();}

void stage_replay_input_create() {
    Thread* task=thread_create(battle_input_dispatch);task->flags&=~2u;
    thread_set_priority(task,0x11);thread_enqueue_logic(task);
    g_input_dispatcher=task;
}
void stage_replay_input_destroy() {
    thread_remove(g_input_dispatcher);g_input_dispatcher=nullptr;
}
void stage_replay_input_start() {if(g_input_dispatcher)g_input_dispatcher->flags|=2;}

// 4437b0 publishes an empty session. Its 4424e0 worker registers A10/B2
// before constructing or reusing the per-stage managers. Stage IDs are 1..7.
static unsigned stage_loader(void* context) {
    int32_t result=0;
    if (compare_load_enter()) result=stage_session_load(static_cast<StageSession*>(context));
    compare_load_leave();
    return static_cast<unsigned>(result);
}
StageSession* stage_session_create(uint32_t stage_index,uint32_t flags) {
    auto* s=new StageSession{};g_stage_loaded=false;g_stage_started=false;
    platform_set_frame_wait_slot(0); // 4437df
    session().stage=int32_t(stage_index);s->flags=4;g_stage_session=s;s->param=flags;
    // 4437b0 publishes the empty session and starts its worker. The old A11
    // remains enabled on transfers; 442a81 creates the new A10/B2 later.
    app_start_worker(stage_loader, s);
    return s;
}
int32_t stage_session_load(StageSession* s) {
    x87_reset(); // 44252b/44252c, on the loading worker before resource waits.
    do {
    bool stopped=false;
    while(anm_copy_pending()) {
        if(app_context()->runtime_flags&0x180u) {stopped=true;break;} // 44254a.
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if(stopped)break;
    if(app_context()->game_flag==0)std::this_thread::sleep_for(std::chrono::milliseconds(60)); // 44255f/442568: ordinary cross-stage loading wait.
    const uint32_t stage_index=uint32_t(session().stage);
    stage::g_speed_scale=1.0f;
    g_status.counter_00c=g_status.counter_010=g_status.counter_014=0; // 4425ca/4425d4/4425de.
    while (card_manager()->resources_ready == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1)); // 4425e8..4425fe, manager +c60.
    const bool new_run=(g_stage_load_flags&2)==0;
    if (new_run) app_context()->run_cleared = false;

    session().stage = static_cast<int32_t>(stage_index);
    session().difficulty = static_cast<::Difficulty>(app_context()->difficulty);
    session().player = app_context()->selected_player;
    session().logic_frame = 0;
    session().score = 0;
    if(replay_mode()==ReplayMode::Playback)session().mode=GameMode::Replay;
    if (s->param == 0)
        score_data().character[session().player][0x12ef5 + (app_context()->difficulty * 9 + stage_index) * 8] = 1;
    stage::g_difficulty = app_context()->difficulty;
    if(new_run && replay_mode()==ReplayMode::Playback)card_manager_begin_playback();
    if(!player_system_init(app_context()->difficulty,stage_index,g_stage_load_flags))break;
    session().score=g_status.score;
    g_status.spell_id = replay_mode() == ReplayMode::Playback ?
        replay_info().spell_id : app_context()->selected_spell;
    // 442647..442a7b: new runs/retries load the selected saved record;
    // continuation preserves both high-score fields, then raises only its score.
    if(new_run) {
        const auto* cr=score_data().character[session().player];
        const bool playback=replay_mode()==ReplayMode::Playback;
        if(session().mode==GameMode::SpellPractice || (playback && (replay_info().mode_flags&2))) {
            stage::g_hud_high_score=*reinterpret_cast<const uint32_t*>(cr+0x9a8+g_status.spell_id*0xdc);
            stage::g_hud_high_score_continues=0;
        } else if(session().mode==GameMode::Practice || (playback && (replay_info().mode_flags&1))) {
            stage::g_hud_high_score=*reinterpret_cast<const uint32_t*>(cr+0x12ef0+(app_context()->difficulty*9+stage_index)*8);
            stage::g_hud_high_score_continues=0;
        } else {
            const uint8_t* record=cr+0x10+app_context()->difficulty*0x140;
            stage::g_hud_high_score=*reinterpret_cast<const uint32_t*>(record);
            stage::g_hud_high_score_continues=int8_t(record[5]);
        }
    }
    if(stage::g_hud_high_score<g_status.score)stage::g_hud_high_score=g_status.score;
    if(new_run) {
        // 4424e0: Extra's default Magatama2 is added before the replay card
        // checkpoint, before playback replaces the title's equipped deck.
        if (stage_index == 7 && !card_manager_owned(Magatama2)) {
            card_manager_acquire(Magatama2, 0);
            stage::hud_hide_cards(); // 442a57: newly created icons wait hidden for stage entry.
        }
    }
    // 442a81..442ac4: construct disabled, enqueue, then publish each handle.
    Thread* logic=thread_create(session_dispatch);logic->flags&=~2u;
    thread_set_ctx(logic,s);thread_set_priority(logic,0x10);thread_enqueue_logic(logic);
    s->task_logic=logic;
    Thread* render=thread_create(session_render);render->flags&=~2u;
    thread_set_ctx(render,s);thread_set_priority(render,2);thread_enqueue_render(render);
    s->task_render=render;
    if(replay_mode()!=ReplayMode::Playback && new_run)replay_begin_record(storage_config());
    if(!replay_begin_stage(stage_index,new_run))break;
    g_status.spell_id = replay_mode() == ReplayMode::Playback ?
        replay_info().spell_id : app_context()->selected_spell;
    replay_prepare_stage_cards();
    bomb_begin_run(app_context()->selected_player);
    storage_log("session create: stage_create");
    storage_log("session: stage_create begin");
    const stage::StageResources& res = stage::stage_resources(static_cast<stage::StageId>(stage_index));
    if(new_run) {
        if(!stage_background_create(res.std))break; // 442c18, before GUI and bullet owners.
        if(stage::stage_create()==nullptr)break;
        if(!stage::create_enemy_bullet_manager())break; // 442c32: retained on stage transfers.
        stage::pickups_create(); // 442c30 -> 445820, also retained on transfers.
        // 442c6f/442da3: construct these before card stage callbacks.
        // 4cf3f4 owns the real laser chain; 4cf40c is the Pause/HUD controller.
        if(laser::create_manager()==nullptr)break; // 442cae: failed manager has destroyed itself.
        laser::create_laser_manager();
    } else {
        // 4424e0 -> 43a730: keep the GUI, its clear state, and its VM owner slots.
        stage::stage_load_data(*stage::g_stage);
        msg_load(stage::g_stage->msg_data,static_cast<AnmResource*>(stage::g_stage->logo_anm));
        if(!stage_background_create(res.std))break; // 442f78; 442f63 ignores GUI reload's return.
    }
    storage_log("session: stage_create ok");
    storage_log("session create: resources");
    card_manager_stage_start();
    storage_log("session create: enemy manager");
    storage_log("session: enemy mgr begin ecl=%s", res.ecl);
    if(g_stage_load_flags&9)stage::prepare_retained_enemy_manager();
    else stage::create_enemy_manager(res.ecl);
    spell_create();
    storage_log("session: enemy mgr ok");
    // 443103..44316d: Demo skips music setup; spell practice skips only
    // the ordinary stop, then both native resource slots are registered.
    if(!app_context()->demo_playback) {
        const bool spell_practice=session().mode==GameMode::SpellPractice ||
            (replay_mode()==ReplayMode::Playback && (replay_info().mode_flags&2)!=0);
        if(!spell_practice)bgm_stop();
        const int music=stage_index==7?15:(int(stage_index)-1)*2+1;
        bgm_prepare_slot(0,music);bgm_prepare_slot(1,music+1);
    }
    replay_reset_slow_rate(); // 44313a, also on cross-stage continuation.
    bgm_wait_requests(); // 443153: worker waits; A1 consumes the requests.
    stage::effect_manager_wait();
    storage_log("session create: threads");

    // 44319d -> 45d5e0: refresh after replay/card/resource loading, rather
    // than constructing new options before the 462d20 card boundary.
    player_refresh_power_options();
    s->ending_wait=0x3c; // 4431a8, after Player's final loading refresh.
    g_stage_loaded=true;s->flags&=~4u;g_stage_load_flags&=~0xbu;
    app_finish_worker();
    // 44327e: every successful live load, including cross-stage/retry, starts
    // a fresh interval. 4432c0 saves accumulated time without settling it.
    if (s->param == 0) g_play_time_started = play_time_seconds();
    s->task_logic->flags |= 2;
    s->task_render->flags |= 2; // 44328d -> 42a9a0, after 44327e stores the clock.
    return 0;
    } while(false);
    // 442b63/442bd6..442be8: loading remains set; failure activates only
    // the Session tasks that were actually registered before the failure.
    s->flags|=8;
    app_finish_worker();
    if(s->task_logic)s->task_logic->flags|=2;
    if(s->task_render)s->task_render->flags|=2;
    return -1;
}
void stage_session_start(StageSession* s) {
    // 444198 / 4443fa: clear the transfer flag before Player/card callbacks
    // and the 462ea0 replay restoration boundary.
    const bool music_transition=(s->flags&0x800u)!=0;
    s->flags&=~0x800u;
    stage::reset_enemy_bullets(); // 4441ba / 444404, before Player/replay restoration.
    player_stage_start();
    // 4441e5..444203 / 44442f..44444d: both entry branches reset these
    // clocks before 462ea0 restores the replay's recorded starting status.
    g_status.counter_00c = g_status.counter_010 = g_status.counter_014 = 0;
    replay_start_stage();stage::SpawnArgs main_args{};stage::create_enemy("main",main_args);
    stage::hud_create(app_context()->difficulty,app_context()->selected_player);
    // 443e60 still enters "main"; ECL -9907 routes to the chosen spell.
    g_stage_started=true;
    laser::laser_manager->task_logic->flags |= 2;
    laser::laser_manager->task_render->flags |= 2;
    s->task_logic->flags|=2;static_cast<Thread*>(g_player->thread_logic)->flags|=2;
    static_cast<Thread*>(g_player->thread_render)->flags |= 2;
    // 443e60 / 4444b2 refresh again after replay restoration and main creation.
    player_refresh_power_options();
    stage::bullet_manager_start();
    stage::g_enemy_manager->task_logic->flags|=2;
    stage::g_enemy_manager->task_render->flags |= 2;
    stage::pickups_start();
    laser::manager->task_logic->flags |= 2;
    laser::manager->task_render->flags |= 2;
    stage::pickup_popups_start();
    spell_manager()->logic->flags |= 2;
    spell_manager()->render->flags |= 2;
    stage::hud_start_cards(); // 443e60/4443c0: player -> replay -> main -> HUD (407f10).
    s->event_timer=0;*reinterpret_cast<float*>(s->pad014)=0;
    text_loading_stop();app_finish_stage_loading();
    if(g_status.spell_id<0 && !app_context()->demo_playback) {
        if(music_transition)bgm_stop(); // 4445b9, unlike the first-entry 444398 path.
        bgm_play_registered(0);
    }
}

// 0x004432c0 的端口子集：停会话任务、销毁对象管理器/敌机管理器/关卡对象与会话对象。
void stage_session_destroy(StageSession* s) {
    platform_set_frame_wait_slot(0); // 443830, including a null session
    if (s == nullptr) return;
    app_join_worker();
    // 4432c0 clears bits 1/2, then chooses the destructor's real mode.
    g_stage_load_flags&=~3u;
    stage::g_speed_scale=1.0f;
    switch(app_context()->next_state) {
    case 0xa:
    case 0xb:
        card_manager_reset_initial(); // 4433e2 -> 4080e0 preserves the initial instances.
        if(app_context()->start_stage==app_context()->current_stage)g_stage_load_flags|=1;
        break;
    case 2:
    case 4:
    case 0x10:
        stage::hud_end_cards(); // 443381/4433db -> 408020 only retires presentation.
        break;
    case 0xc:
        g_stage_load_flags|=2;
        break;
    case 0xe:
        if(app_context()->start_stage!=app_context()->current_stage) {
            if(g_status.continues<9)++g_status.continues;
            g_stage_load_flags|=8;
        }
        g_stage_load_flags|=1;
        break;
    }
    const bool carry=(g_stage_load_flags&2)!=0;
    const bool spell_practice=session().mode==GameMode::SpellPractice ||
        (replay_mode()==ReplayMode::Playback && (replay_info().mode_flags&2)!=0);
    const bool stop_music=!app_context()->demo_playback && !carry &&
        (!spell_practice || (g_stage_load_flags&1)==0); // 44372x: !(flags&42) and (mode!=20 || !bit1).
    // 443415: a transfer preserves Replay. Ending/return-title retain it for
    // the result UI; other exits remove all three tasks with the old owner.
    if(!carry && app_context()->next_state!=0xf && app_context()->next_state!=0x10)
        replay_release_tasks();
    while (g_bomb_shakes != nullptr) {
        BombShake* shake = g_bomb_shakes;
        g_bomb_shakes = shake->next;
        thread_remove(shake->task);
        delete shake;
    }
    while (g_screen_shakes != nullptr) {
        ScreenShake* shake = g_screen_shakes;
        g_screen_shakes = shake->next;
        thread_remove(shake->task);
        delete shake;
    }
    gfx_set_camera_shake(1, 0, 0);
    gfx_set_camera_shake(3, 0, 0);
    if (g_clear_fade_logic != nullptr) {
        thread_remove(g_clear_fade_logic);
        thread_remove(g_clear_fade_render);
        g_clear_fade_logic = g_clear_fade_render = nullptr;
    }
    if(stage::active_shop) {
        thread_remove(stage::shop_task);stage::shop_task=nullptr;
        shop_destroy(stage::active_shop);stage::active_shop=nullptr;
    }
    score_save();
    if(!carry) {
        // 443415..4434ad applies the same owner checks to a complete session
        // and one whose loading worker reached a real failure return.
        stage_background_destroy();
        laser::destroy_laser_manager(laser::laser_manager);
        if(stage::g_stage)stage::stage_destroy(stage::g_stage);
    }
    bomb_end_run();
    // 443415 selects the retained Player branch for next_state 0xc.
    // Bomb/Enemy/ECL have separate per-stage destruction below.
    if(!carry)player_system_shutdown(g_stage_load_flags);
    if(!carry)stage::destroy_enemy_bullet_manager(); // 4434d3, before item/laser/enemy teardown.
    if(!carry)stage::pickups_destroy();
    if(carry) {
        // 44355x clears only the dialog/logo/MSG. A21 and the GUI clear clock
        // remain enabled; this is not the full 43b350 unload operation.
        msg_unload();stage::g_stage->dialog_active=0;
        if((g_stage_load_flags&9)==0) {
            anm_release_resource(6);stage::g_stage->logo_anm=nullptr;
            free(stage::g_stage->msg_data);stage::g_stage->msg_data=nullptr;
        }
        stage_background_retain_current();
        // 4435ac..4435f9: retain the laser pool, Pause owner and old A11; disable
        // only the pause/HUD controller, bullets, Replay speed and FPS tasks.
        laser::laser_manager->task_logic->flags&=~2u;
        laser::laser_manager->task_render->flags&=~2u;
        stage::bullet_manager_stop();
        replay_suspend_stage_tasks();
        stage::pickups_reset(); // 4435fd -> 42aa30 clears the retained item pool.
    } else {
        if(laser::manager)laser::destroy_manager(laser::manager);
    }
    if(g_stage_load_flags&9)stage::retain_enemy_manager();
    else stage::destroy_enemy_manager(stage::g_enemy_manager);
    anm_mark_resource_vms(8); // 44362b..443646, after Enemy cleanup.
    anm_mark_resource_vms(7);
    spell_destroy();
    thread_remove(s->task_logic);thread_remove(s->task_render);
    if (g_stage_session == s) g_stage_session = nullptr;
    // 44372x/443762: Demo/transfers and the spell-practice retain branch keep music.
    if(stop_music){bgm_stop();bgm_clear_stream_name();}
    delete s;g_stage_loaded=g_stage_started=false;
}
