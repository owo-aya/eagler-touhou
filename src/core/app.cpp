#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

#include "core/app.h"
#include "core/rng.h"
#include "practice/practice.h"
#include "core/x87.h"
#include "core/game_session.h"
#include "gameplay/score_data.h"
#include "cards/card_manager.h"
#include "core/input.h"
#include "presentation/title.h"
#include "presentation/achievement_menu.h"
#include "presentation/ending.h"
#include "presentation/sound.h"
#include "presentation/trophy.h"
#include "presentation/anm.h"
#include "presentation/text.h"
#include "resources/dat.h"
#include "platform/gfx.h"
#include "platform/app.h"
#include "stage/background.h"
#include "stage/session.h"
#include "storage/storage.h"

static AppContext g_app;
// Only reset the context before workers start or after all of them have joined.
static void reset_app_context() {
    std::destroy_at(&g_app);
    std::construct_at(&g_app);
}
static AppWorker g_worker;
static AppWorker g_snapshot_worker;
static std::recursive_mutex g_worker_lock;

namespace {
struct ScreenSnapshot {
    char path[600];
    uint32_t width,height;
    std::vector<uint32_t> pixels;
};

unsigned write_snapshot(void* context) {
    std::unique_ptr<ScreenSnapshot> shot(static_cast<ScreenSnapshot*>(context));
    const uint32_t width=shot->width,height=shot->height;
    const uint32_t row_bytes=width*3,padding=(4-row_bytes%4)%4;
    std::vector<uint8_t> bmp(54+row_bytes*height+padding);
    auto put=[&](size_t offset,auto value) {std::memcpy(bmp.data()+offset,&value,sizeof(value));};
    bmp[0]='B';bmp[1]='M';
    // 453f40 counts a spare byte per row in bfSize. 454190 writes only BGR pixels.
    put(2,uint32_t(54+(row_bytes+padding+1)*height));
    put(10,uint32_t(54));put(14,uint32_t(40));
    put(18,width);put(22,height);put(26,uint16_t(1));put(28,uint16_t(24));
    uint8_t* out=bmp.data()+54;
    for(uint32_t y=height;y>0;--y) {
        const uint32_t* row=shot->pixels.data()+(y-1)*width;
        for(uint32_t x=0;x<width;++x,out+=3)std::memcpy(out,&row[x],3);
    }
    file_write(shot->path,bmp.data(),bmp.size());
    return 0;
}
}

void app_save_requested_snapshot() {
    if(!(input_state().pressed&ACTION_SNAPSHOT))return;
    storage_create_snapshot_directory();
    auto shot=std::make_unique<ScreenSnapshot>();
    for(unsigned slot=0;slot<10000;++slot) {
        char name[40];
        std::snprintf(name,sizeof(name),"snapshot/th18_%03u.bmp",slot);
        storage_user_path(shot->path,sizeof(shot->path),name);
        if(file_exists(shot->path))continue;
        // 473360 chooses the name before 453f40 waits for the preceding writer.
        app_join_worker(g_snapshot_worker);
        shot->width=uint32_t(640*gfx_render_scale());
        shot->height=uint32_t(480*gfx_render_scale());
        shot->pixels.resize(size_t(shot->width)*shot->height);
        if(gfx_read_scene(shot->pixels.data(),shot->width,shot->height)==0)
            app_start_worker(g_snapshot_worker,write_snapshot,shot.release());
        return;
    }
}

void app_join_worker(AppWorker& worker) {
    if (worker.thread.joinable()) {
        worker.done = 1;
        worker.working = 0;
        // All consumers observe these flags, then wait for the actual thread
        // exit. No caller reads the old 200 ms polling interval or thread ID.
        worker.thread.join();
        worker.entry = nullptr;
    }
}
void app_start_worker(AppWorker& worker,unsigned (*entry)(void*),void* context) {
    app_join_worker(worker);
    worker.entry=entry;
    worker.working=1;
    worker.done=0;
    worker.exited=false;
    worker.thread=std::thread([&worker,entry,context] {
        x87_set_control(0x027f); // Original _beginthreadex CRT environment.
        entry(context);
        worker.exited=true;
    });
}
void app_start_worker(unsigned (*entry)(void*),void* context) {
    std::lock_guard<std::recursive_mutex> lock(g_worker_lock);
    app_start_worker(g_worker,entry,context);
}
void app_join_worker() { app_join_worker(g_worker); }
bool app_worker_busy() {
    if (g_worker.thread.joinable() && g_worker.exited) {
        g_worker.working = 0;
        g_worker.done = 1;
    }
    return g_worker.working != 0;
}
void app_finish_worker() { g_worker.working = 0; g_worker.done = 1; }

static GameData* g_game_data = nullptr;

namespace {
// 406ad0: five VMs and three words in the root VM's draw buffer.
struct LoadingTransition {
    AnmVm panels[4];
    AnmVm pattern;
    int32_t mode;
    int32_t frames;
    int32_t closing;
};
uint32_t g_loading_transition;

LoadingTransition& loading_transition(AnmVm* root) {
    return *static_cast<LoadingTransition*>(root->draw_buffer);
}

void center_loading_panels(LoadingTransition& transition) {
    for (auto& panel : transition.panels) {
        panel.extra_x = 320.0f;
        panel.extra_y = 240.0f;
        panel.extra_z = 0;
    }
}

void clear_loading_alpha(int mode) {
    anm_flush_batch(); // 406d2f/406f20: finish drawing before changing the blend.
    const auto& viewport = gfx_anm_camera().main_viewport;
    const float left = mode == 2 ? 128.0f : float(viewport.X);
    const float top = mode == 2 ? 16.0f : float(viewport.Y);
    const float right = mode == 2 ? 512.0f : left + viewport.Width;
    const float bottom = mode == 2 ? 464.0f : top + viewport.Height;
    struct Vertex { float x, y, z, rhw; uint32_t color; };
    const Vertex vertices[] = {{left,top,0,1,0},{right,top,0,1,0},
                               {left,bottom,0,1,0},{right,bottom,0,1,0}};
    gfx_set_render_state(GfxAlphaTest, false);
    gfx_set_render_state(GfxSourceBlend, GfxBlendZero);
    gfx_set_render_state(GfxDestinationBlend, GfxBlendOne);
    gfx_set_render_state(GfxBlendOperation, GfxBlendAdd);
    gfx_set_render_state(GfxSeparateAlphaBlend, true);
    gfx_set_render_state(GfxSourceAlphaBlend, GfxBlendOne);
    gfx_set_render_state(GfxDestinationAlphaBlend, GfxBlendZero);
    gfx_set_render_state(GfxAlphaBlendOperation, GfxBlendAdd);
    gfx_set_texture_stage(GfxColorOperation, GfxSelectArgument1);
    gfx_set_texture_stage(GfxColorArgument1, GfxDiffuse);
    gfx_set_texture_stage(GfxAlphaOperation, GfxSelectArgument1);
    gfx_set_texture_stage(GfxAlphaArgument1, GfxDiffuse);
    gfx_set_vertex_format(GfxScreenPosition | GfxVertexColor);
    gfx_draw_vertices(GfxTriangleStrip, 2, vertices, sizeof(Vertex));
    gfx_set_render_state(GfxAlphaTest, true);
    gfx_set_texture_stage(GfxColorOperation, GfxModulate);
    gfx_set_texture_stage(GfxColorArgument1, GfxTexture);
    gfx_set_texture_stage(GfxAlphaOperation, GfxModulate);
    gfx_set_texture_stage(GfxAlphaArgument1, GfxTexture);
    gfx_set_render_state(GfxSourceAlphaBlend, GfxSourceAlpha);
    gfx_set_render_state(GfxDestinationAlphaBlend, GfxBlendOne);
    anm_reset_blend_cache(); // 4071cd: the next ANM applies its own blend.
}
}

bool app_update_loading_transition(AnmVm* root) {
    auto& transition = loading_transition(root);
    int finished = 0;
    for (auto& panel : transition.panels)
        finished += anm_vm_update_self(&panel);
    // 406cb7: finishing all four skips both the pattern and its frame counter.
    if (finished == 4) return true;
    anm_vm_update_self(&transition.pattern);
    ++transition.frames;
    return transition.closing && transition.frames >= 60;
}

void app_draw_loading_transition(AnmVm* root) {
    auto& transition = loading_transition(root);
    // 406d1a/406f0d: only these paths clear alpha and composite script 194.
    const bool use_mask = transition.mode == 2 ||
                          (transition.mode == 0 && kGfxSceneColorFormat == GfxArgb8888);
    if (use_mask) clear_loading_alpha(transition.mode);
    for (auto& panel : transition.panels) anm_draw_vm(&panel);
    if (use_mask) {
        gfx_set_render_state(GfxSeparateAlphaBlend, true);
        anm_draw_vm(&transition.pattern);
        anm_flush_batch(); // 40727e
    }
}

void app_label_loading_transition(AnmVm* root, int label) {
    auto& transition = loading_transition(root);
    if (label == 1) {
        AnmResource* resource = anm_manager()->resources[8];
        for (int i = 0; i < 4; ++i) {
            // 4072e2 preserves the panel origin through the template copy.
            anm_vm_bind_script(&transition.panels[i], resource, 7 + i);
            anm_vm_update_self(&transition.panels[i]);
        }
        transition.closing = 1;
        transition.frames = 0;
        return;
    }
    // 40732b..4073ee: the label changes both the composite and the draw layer.
    switch (label) {
    case 7: transition.mode = 0; anm_set_draw_layer(root, 0x1f); break;
    case 8: transition.mode = 1; anm_set_draw_layer(root, 0x17); break;
    case 9: transition.mode = 0; anm_set_draw_layer(root, 0x25); break;
    case 10: transition.mode = 3; anm_set_draw_layer(root, 0x1f); break;
    default: return;
    }
    root->flags3 = (root->flags3 & (label == 8 ? 0xfe6fffffu : 0xfe4fffffu)) |
                   (label == 8 ? 0x600000u : 0x400000u);
    center_loading_panels(transition);
}

void app_begin_stage_loading() {
    text_loading_start(480.0f, 392.0f);
    app_begin_loading_transition();
}

void app_begin_loading_transition() {
    AnmResource* resource = anm_get(8, "effect.anm");
    anm_lock();
    // 416a10: first execute effect script 0, then publish in the second queue.
    AnmVm* root = anm_vm_alloc(resource);
    anm_vm_bind_script(root, resource, 0);
    root->flags3 |= 0x1000u;
    anm_vm_update_self(root);
    root->node_flags = 4;
    const uint32_t handle = anm_queue_add(root);
    root->flags3 &= ~0x30000u;
    anm_manage_vm(root, nullptr);
    anm_unlock();

    // 406ad0: these five VMs live in the root's buffer and never enter a queue.
    root = anm_vm_from_handle(handle); // 42b0a0 resolves the published handle.
    root->draw_buffer_size = sizeof(LoadingTransition);
    root->draw_buffer = std::calloc(1, sizeof(LoadingTransition));
    auto& transition = loading_transition(root);
    anm_set_draw_layer(root, 0);
    root->flags3 &= ~0x300000u;
    for (int i = 0; i < 4; ++i) {
        auto& panel = transition.panels[i];
        anm_vm_bind_script(&panel, resource, 3 + i);
        anm_vm_update_self(&panel);
        panel.extra_x = 320.0f;
        panel.extra_y = 240.0f;
    }
    anm_set_draw_layer(root, 0x2b);
    root->flags3 = (root->flags3 & 0xfe4fffffu) | 0x400000u;
    anm_vm_bind_script(&transition.pattern, resource, 194);
    anm_vm_update_self(&transition.pattern);
    root->callback_index = kLoadingTransitionCallback;
    g_loading_transition = handle;
    anm_set_label(anm_vm_from_handle(handle), 7);
}

void app_finish_stage_loading() {
    anm_set_label(anm_vm_from_handle(g_loading_transition), 1);
}

AppContext* app_context() {
    return &g_app;
}

void app_context_init() {
    anm_manager();
    reset_app_context();
    rng_seed_from_clock(); // 453640 seeds both generators before the first game tick.
    // 原版 FUN_00453db0 启动时把当前状态置 0xfffffffe，首帧请求状态 0 触发 case 0 建标题。
    g_app.state = 0xfffffffeu;
}

static void destroy_stage_session(AppContext* app) {
    if (app->stage_session != nullptr) {
        stage_session_destroy(static_cast<StageSession*>(app->stage_session));
        app->stage_session = nullptr;
    }
}

static void create_stage_session(AppContext* app, uint32_t stage, uint32_t param) {
    app->stage_param = param;
    app->stage_session = stage_session_create(stage, param);
}

static void destroy_title_menu(AppContext* app) {
    if (app->title_menu != nullptr) {
        title_menu_destroy(static_cast<TitleMenu*>(app->title_menu));
        app->title_menu = nullptr;
    }
}

static void destroy_title(AppContext* app) {
    destroy_title_menu(app);
    if (app->title_obj != nullptr) {
        title_scene_destroy(static_cast<TitleScene*>(app->title_obj));
        app->title_obj = nullptr;
    }
}

void app_context_shutdown() {
    if ((g_app.runtime_flags & 0x180) == 0) g_app.runtime_flags |= 0x80;
    app_join_worker();
    app_join_worker(g_snapshot_worker);
    platform_set_frame_wait_slot(0); // 453c70
    g_app.next_state = 0x11;
    achievement_notice_shutdown(); // 453c70: notice owner outlives individual title menus.
    if (g_app.state == 0xf) ending_destroy();
    destroy_stage_session(&g_app);
    destroy_title(&g_app);
    ending_finish_fade_shutdown();
    trophy_shutdown();
    card_manager_shutdown();
    score_save(); // 452f80/4530e8, after the global owners finish updating ScoreData.
    reset_app_context();
}

void app_advance_stage(int32_t next_stage) {
    g_app.current_stage = static_cast<uint32_t>(next_stage);
    g_app.next_state = 0xc;
}

// 原版 FUN_00455040：按 +0x7f4（当前状态）与 +0x7f8（请求状态）切换场景。
// 返回值：1=继续（同一帧内不切换时），4=结束（app 线程以 STOP_ZERO 返回），
// 5=退出（app 线程以 STOP_NEG 返回）。
// 状态含义（取自反编译 + 各 case 行为）：
//   0  = 创建标题场景 FUN_004531b0，成功后请求状态 1
//   1  = 标题加载中（标题 A 队任务把请求状态置 4）
//   3  = 清理标题并结束
//   4  = 创建标题菜单 FUN_00464cb0（仅从标题 1/2 或游戏 7/0xf 进入时创建）
//   7  = 直接创建关卡会话 FUN_004437b0(0)
//   0xa = 开始普通游戏（关卡取 DAT_004ccce0），请求 7
//   0xb = 重开录像（会话参数 1），请求 7
//   0xc = 转入 current_stage（保留会话 +0xd0；444650 递增关卡后使用），请求 7
//   0xd = 进入录像播放（会话参数 1），请求 7
//   0xe = 直接以参数 0 创建会话，请求 7
//   0xf = 结局流程（FUN_0042bab0）
//   0x10 = 返回标题：销毁会话、请求 4
//   0x11 = 退出游戏
//   0x13 = 从菜单进入 Extra（会话参数 0、extra 标记）
static uint32_t app_state_machine(AppContext* app) {
    if (app->state == app->next_state) {
        return 1;
    }

    const uint32_t prev = app->state;
    app->prev_state = prev;
    app->fade_color = 0xff000000;

    switch (app->next_state) {
    case 0:
        app->next_state = 1;
        app->title_obj = title_scene_create();
        storage_log("state 0: title scene=%p", app->title_obj);
        if (app->title_obj == nullptr) {
            app->next_state = 3;
            goto case_3;
        }
        break;

    case 3:
    case_3:
        destroy_stage_session(app);
        destroy_title(app);
        trophy_shutdown();
        input_reset();
        return 4;

    case 4:
        practice_clear();
        // 455040 case 4 restores the title deck before destroying the old owner.
        card_manager_restore_deck(0);
        app->run_cleared = false;
        if (prev == 1 || prev == 2) {
            app->title_menu = title_menu_create();
            break;
        }
        if (prev == 7) {
            destroy_stage_session(app);
        } else if (prev == 0xf) {
            ending_destroy();
        } else {
            break;
        }
        app->title_menu = title_menu_create();
        break;

    case 7:
        if (prev == 4) {
            // 00464d20: the completed selection UI leaves before the session.
            destroy_title_menu(app);
        }
        app->game_flag = 1;
        if (session().mode == GameMode::Full) app->selected_spell = -1;
        create_stage_session(app, app->start_stage, 0);
        break;

    case 0xa:
        destroy_stage_session(app);
        app->game_flag = 1;
        app->extra_flag = 0;
        app->next_state = 7;
        app->current_stage = app->start_stage;
        app->stage_param = 0;
        create_stage_session(app, app->current_stage, 0);
        break;

    case 0xb:
        destroy_stage_session(app);
        app->game_flag = 1;
        app->extra_flag = 0;
        app->next_state = 7;
        app->current_stage = app->start_stage;
        app->stage_param = 1;
        create_stage_session(app, app->current_stage, 1);
        break;

    case 0xc:
        app->game_flag = 0;
        if (prev == 7) {
            destroy_stage_session(app);
        }
        app->next_state = 7;
        create_stage_session(app, app->current_stage, app->stage_param);
        break;

    case 0xd:
        if (prev == 4) destroy_title_menu(app);
        app->next_state = 7;
        app->game_flag = 1;
        app->stage_param = 1;
        create_stage_session(app, app->current_stage, 1);
        break;

    case 0xe:
        destroy_stage_session(app);
        app->game_flag = 1;
        app->next_state = 7;
        app->stage_param = 0;
        create_stage_session(app, app->current_stage, 0);
        break;

    case 0xf:
        if (prev == 7) {
            destroy_stage_session(app);
        }
        ending_create(app->ending_index);
        break;

    case 0x10:
        card_manager_restore_deck(0);
        if (prev == 7) destroy_stage_session(app);
        else if (prev == 0xf) ending_destroy();
        else if (prev != 2) break;
        app->next_state = 4;
        app->run_cleared = true; // 455040 case 0x10: title return reason 3.
        app->title_menu = title_menu_create();
        break;

    case 0x11:
        destroy_stage_session(app);
        if (prev == 0xf) ending_destroy();
        destroy_title(app);
        trophy_shutdown();
        input_reset();
        app->state = 0x11;
        return 5;

    case 0x13:
        destroy_stage_session(app);
        app->selected_spell = -1;
        app->game_flag = 1;
        app->extra_flag = 1;
        app->next_state = 7;
        app->current_stage = app->start_stage;
        app->stage_param = 0;
        create_stage_session(app, app->current_stage, 0);
        break;

    default:
        break;
    }

    app->state = app->next_state;
    storage_log("state %u -> %u", prev, app->state);
    return 1;
}

// 原版 FUN_00453460：A 队列优先级 1 的 app 主线程。
// 这里只保留每帧必须的部分：状态机推进（声音淡入淡出/场景槽/输入采样分别随
// presentation/sound、stage 场景栈、platform 输入模块接入）。
ThreadStatus app_context_step(void* ctx) {
    // The platform A1 wrapper samples sound and input before this state step.
    anm_pump_resources();
    title_finish_menu_loading();
    AppContext* app = static_cast<AppContext*>(ctx);
    if ((app->runtime_flags & 0x180) == 0x80 && !app_worker_busy()) app->next_state = 3;
    if (app->update_mode == 2) {
        return THREAD_STOP_ZERO;
    }
    if (app->update_mode == 0) {
        const uint32_t rc = app_state_machine(app);
        if (rc == 4) {
            return THREAD_STOP_ZERO;
        }
        if (rc == 5) {
            return THREAD_STOP_NEG;
        }

    }
    return THREAD_CONTINUE;
}

GameData* game_data() {
    return g_game_data;
}

void game_data_init() {
    // 原版 FUN_00471270：malloc 0x39724b8（约 60.2 MB）后由 FUN_00483820 构造
    // （ThreadInf 头 + 敌机槽数组 + 辅助数组）。P1 先按原版尺寸分配并清零，
    // 构造函数的字段初始化等各模块用到时再补。
    void* mem = std::malloc(0x39724b8u);
    if (mem != nullptr) {
        std::memset(mem, 0, 0x39724b8u);
    }
    g_game_data = static_cast<GameData*>(mem);
}

void game_data_shutdown() {
    trophy_shutdown();
    // 原版 FUN_00484eb0 析构 + free。
    std::free(g_game_data);
    g_game_data = nullptr;
}
