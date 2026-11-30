#include <SDL3/SDL.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include "../../portable/sdl/FrameCadence.hpp"
#include "platform/web_presentation.h"
#include "stage/session.h"
#endif

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

#include "core/app.h"
#include "core/frame.h"
#include "core/frame_input.h"
#include "core/input.h"
#include "core/thread.h"
#include "dev/compare.h"
#include "platform/gfx.h"
#include "platform/input.h"
#include "platform/app.h"
#include "platform/utf8_path.h"
#include "presentation/sound.h"
#include "presentation/anm.h"
#include "presentation/text.h"
#include "resources/dat.h"
#include "replay/replay.h"
#include "storage/storage.h"
#include "practice/practice.h"
#include "gameplay/score_data.h"
#include "stage/stage.h"
#include "stage/session.h"

static float g_frame_fps=0.0f;
// Title's worker publishes +20d0 while Present/Sleep can block the main thread.
static std::atomic<int> g_frame_wait_slot{0};
void platform_set_frame_wait_slot(int slot) {g_frame_wait_slot.store(slot,std::memory_order_relaxed);}
int platform_frame_wait_slot() {return g_frame_wait_slot.load(std::memory_order_relaxed);}
float platform_frame_fps() {return g_frame_fps;}

#ifdef __EMSCRIPTEN__
static bool workbench_clock, workbench_step, workbench_present;
#endif

static ThreadStatus app_logic_step(void* ctx) {
    // 453460: A1 runs again on every replay A0x23 rescan, including input.
    sound_update();
#ifdef __EMSCRIPTEN__
    if(workbench_clock) input_update(0);
    else
#endif
    input_update(compare_enabled() && !compare_device_input() ? compare_input() : input_sample_device());
    frame_update(input_frame());
    if (!compare_service_loading()) return THREAD_STOP_ZERO;
    return app_context_step(ctx);
}

static SDL_Window* g_sdl_window;
static std::atomic<bool> close_requested;
static int g_display_mode=3;
static int g_desktop_width,g_desktop_height;
static int g_backbuffer_height;
static float g_display_scale=1.0f;
#ifndef __EMSCRIPTEN__
static GfxRect g_window_rect;
#endif
static int g_requested_display_mode=-1; // 456ec8: request for the outer loop.

int platform_display_mode() {return g_requested_display_mode>=0?g_requested_display_mode:g_display_mode;}
float platform_display_scale() {return g_display_scale;}

static void apply_display_mode(int mode) {
    // 4734e0: client size and D3D backbuffer size are separate, especially in DBD.
    static constexpr int widths[]={640,960,1280,640,960,1280,1920,2560};
    static constexpr int heights[]={480,720,960,480,720,960,1440,1920};
    int client_width,client_height,backbuffer_width,backbuffer_height;
    if(mode<8) {
        client_width=widths[mode];client_height=heights[mode];
        g_display_scale=(mode==0 || mode==3)?1.0f:(mode==1 || mode==4)?1.5f:2.0f;
        backbuffer_width=int(640*g_display_scale);backbuffer_height=int(480*g_display_scale);
    } else {
        client_width=g_desktop_width;client_height=g_desktop_height;
        const int base_width=int(640*g_display_scale),base_height=int(480*g_display_scale);
        const float aspect=float(g_desktop_width)/float(g_desktop_height);
        if(mode==9) {
            if(aspect>=float(base_width)/float(base_height)) {
                backbuffer_height=base_height;backbuffer_width=int(aspect*float(base_height));
            } else {
                backbuffer_width=base_width;backbuffer_height=int(float(g_desktop_height)/float(g_desktop_width)*float(base_width));
            }
        } else if(aspect>=float(base_width)/float(base_height)) {
            int height=base_height;const int half=height/2;
            while(height+half<g_desktop_height)height+=half;
            backbuffer_height=int(float(g_desktop_height)/float(height)*float(base_height));
            backbuffer_width=int(float(backbuffer_height)*aspect);
        } else {
            int width=base_width;const int half=width/2;
            while(width+half<g_desktop_width)width+=half;
            // 4737f7 reads the preceding 56ac9c value on this original branch.
            backbuffer_width=int(float(g_desktop_width)/float(width)*float(base_height));
            backbuffer_height=int(float(g_backbuffer_height)*(float(g_desktop_height)/float(g_desktop_width)));
        }
    }

#ifdef __EMSCRIPTEN__
    // The page owns the displayed size. Use TH18's selected internal
    // resolution as the canvas backing size, including for borderless modes.
    SDL_SetWindowSize(g_sdl_window,backbuffer_width,backbuffer_height);
#else
    if(g_display_mode>=3 && g_display_mode<=7) {
        int x,y;SDL_GetWindowPosition(g_sdl_window,&x,&y);
        g_window_rect.left=x;g_window_rect.top=y;
    }
    if(mode<3) {
        SDL_DisplayMode fullscreen{};
        SDL_GetClosestFullscreenDisplayMode(SDL_GetDisplayForWindow(g_sdl_window),
            client_width,client_height,60,false,&fullscreen);
        SDL_SetWindowFullscreenMode(g_sdl_window,&fullscreen);
        SDL_SetWindowFullscreen(g_sdl_window,true);
    } else if(mode<8) {
        SDL_SetWindowFullscreen(g_sdl_window,false);
        SDL_SetWindowSize(g_sdl_window,client_width,client_height);
        SDL_SetWindowPosition(g_sdl_window,g_window_rect.left,g_window_rect.top);
    } else {
        SDL_SetWindowFullscreenMode(g_sdl_window,nullptr);
        SDL_SetWindowFullscreen(g_sdl_window,true);
    }
    SDL_ShowWindow(g_sdl_window);
    SDL_SyncWindow(g_sdl_window);
#endif
    // SDL owns fullscreen and the OpenGL drawable's size.
    gfx_set_display_mode(false,backbuffer_width,backbuffer_height);
    g_backbuffer_height=backbuffer_height;
    g_display_mode=mode;
    storage_config().data[0x47]=static_cast<uint8_t>(mode);
#ifndef __EMSCRIPTEN__
    SDL_GetWindowPosition(g_sdl_window,&g_window_rect.left,&g_window_rect.top);
#endif
}
void platform_set_display_mode(int mode) {
    // 456ec8 writes the platform request, not an in-A-queue device reset.
    g_requested_display_mode=mode;
}

namespace {

ThreadStatus draw_fps(void*) {
    // 43a340 at B0x52, before the final ASCII pass; 41a110 selects style 1.
    // 43a343 reads requested state (4cd5e8); 43a368 also requires the text owner.
    if(app_context()->next_state==4 || app_context()->next_state==0xf || text_manager()==nullptr)
        return THREAD_CONTINUE;
    text_set_group(0);text_set_life(0);text_set_style(1);
    text_set_alignment(1,1);text_set_size(2,2);
    text_set_color(g_frame_fps<30?0xff5050ffu:g_frame_fps<40?0xffa0a0ffu:0xffffffffu);
    const TextPos position{588*2.0f,470*2.0f,0};
    text_draw_fmt(text_manager(),&position,"%2.1ffps",double(g_frame_fps)+0.05);
    text_set_color(0xffffffffu);text_set_size(1,1);text_set_style(0);
    return THREAD_CONTINUE;
}

#ifndef __EMSCRIPTEN__
void save_window_position() {
    if(g_display_mode>=3 && g_display_mode<=7 && !(SDL_GetWindowFlags(g_sdl_window)&SDL_WINDOW_MINIMIZED)) {
        int x,y;SDL_GetWindowPosition(g_sdl_window,&x,&y);
        *reinterpret_cast<int32_t*>(storage_config().data+0x54)=x;
        *reinterpret_cast<int32_t*>(storage_config().data+0x58)=y;
    }
}
#endif

void resolve_dirs(int argc,char** argv) {
    std::string game_dir=SDL_GetBasePath(),user_dir=game_dir;
    for(int i=1;i<argc;++i) {
        if(std::strcmp(argv[i],"--thprac")==0) { practice_set_enabled(true); continue; }
        if(i+1==argc)break;
        if(std::strcmp(argv[i],"--game-dir")==0)game_dir=argv[++i];
        else if(std::strcmp(argv[i],"--user-dir")==0)user_dir=argv[++i];
#ifdef __EMSCRIPTEN__
        else if(std::strcmp(argv[i],"--music")==0)sound_set_music_source(argv[++i]);
        else if(std::strcmp(argv[i],"--bgm-archive-url")==0)sound_set_music_archive_url(argv[++i]);
#endif
    }
    auto game_path=path_from_utf8(game_dir);
    if(game_path.is_relative())game_path=path_from_utf8(SDL_GetBasePath())/game_path;
    const auto utf8=game_path.u8string();
    storage_set_game_dir(reinterpret_cast<const char*>(utf8.c_str()));
    storage_set_user_dir(user_dir.c_str());
    std::error_code error;
    std::filesystem::current_path(game_path,error);
}

} // namespace

#ifdef __EMSCRIPTEN__
namespace {
touhou::sdl::FrameCadence cadence;
bool reset_browser_clock = true;
bool title_high_refresh;
}
bool platform_web_high_refresh() {return title_high_refresh;}
#endif

extern "C" SDL_AppResult SDL_AppEvent(void*,SDL_Event* event) {
#ifdef __EMSCRIPTEN__
    if (event->type == SDL_EVENT_WINDOW_FOCUS_GAINED || event->type == SDL_EVENT_WINDOW_RESTORED ||
        event->type == SDL_EVENT_DID_ENTER_FOREGROUND) reset_browser_clock = true;
#endif
    switch(event->type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        close_requested = true;
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:input_set_application_active(true);break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:input_set_application_active(false);break;
    case SDL_EVENT_JOYSTICK_ADDED:
    case SDL_EVENT_JOYSTICK_REMOVED:input_devices_refresh();break;
    }
    return SDL_APP_CONTINUE;
}

namespace {
void wait_ms(unsigned milliseconds) {
    SDL_Delay(milliseconds);
}

uint64_t frequency,origin;
double clock_offset,deadline,last_clock,last_present,fps_start;
uint32_t fps_frames;
Thread* fps_task;
int draw_cycle=-4;
bool initialized;
constexpr double step=1.0/LOGIC_FPS;
double seconds() {
    const double elapsed=double(SDL_GetPerformanceCounter()-origin)/double(frequency);
    if(elapsed<clock_offset)clock_offset=elapsed;
    return elapsed-clock_offset;
}
}

extern "C" SDL_AppResult SDL_AppInit(void** state,int argc,char** argv) {
    *state=nullptr;
    compare_parse_command_line();
#ifdef __EMSCRIPTEN__
    SDL_SetHint(SDL_HINT_EMSCRIPTEN_CANVAS_SELECTOR,"#canvas");
    SDL_SetHint(SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT,"#canvas");
#endif
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,"1");
    if(!SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMEPAD))return SDL_APP_FAILURE;
    // 4726ef/4726ff: establish the clock before window/resource initialization.
    frequency=SDL_GetPerformanceFrequency();origin=SDL_GetPerformanceCounter();
    resolve_dirs(argc,argv);
    storage_config_init();
    score_init();

    // 原版 FUN_00471270 启动时打开 th18.dat（FUN_0046eb80）。
    char dat_path[600];
    std::snprintf(dat_path,sizeof(dat_path),"%s/th18.dat",storage_game_dir());
    if (!dat_open(dat_path)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"TH18","Cannot open th18.dat",nullptr);
        return SDL_APP_FAILURE;
    }

#ifdef __EMSCRIPTEN__
    g_desktop_width=640;g_desktop_height=480;
#else
    const SDL_DisplayMode* desktop=SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    g_desktop_width=desktop->w;g_desktop_height=desktop->h;
#endif
    const int display_mode=storage_config().data[0x47];
    if(display_mode>=8) {
        auto& scale=storage_config().data[0x4e];
        if(g_desktop_width>=2560 && g_desktop_height>=1920)scale=4;
        else if(g_desktop_width>=1920 && g_desktop_height>=1440)scale=3;
        else if(g_desktop_width>=1280 && g_desktop_height>=960)scale=2;
        else if(g_desktop_width>=960 && g_desktop_height>=720)scale=1;
        else scale=0;
        g_display_scale=scale==0?1.0f:scale==1?1.5f:2.0f;
    }
#ifdef __EMSCRIPTEN__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,0);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE,0);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS,0);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,3);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE,0);
#ifdef __EMSCRIPTEN__
    g_sdl_window=SDL_CreateWindow("东方虹龙洞",640,480,SDL_WINDOW_OPENGL);
#else
    g_sdl_window=SDL_CreateWindow("TH18 - SDL OpenGL",640,480,SDL_WINDOW_HIDDEN|SDL_WINDOW_OPENGL);
#endif
    if(!g_sdl_window){storage_log("SDL window: %s",SDL_GetError());return SDL_APP_FAILURE;}
#ifndef __EMSCRIPTEN__
    const int window_x=*reinterpret_cast<const int32_t*>(storage_config().data+0x54);
    const int window_y=*reinterpret_cast<const int32_t*>(storage_config().data+0x58);
    SDL_SetWindowPosition(g_sdl_window,
        window_x==INT32_MIN?SDL_WINDOWPOS_CENTERED:window_x,
        window_y==INT32_MIN?SDL_WINDOWPOS_CENTERED:window_y);
    SDL_GetWindowPosition(g_sdl_window,&g_window_rect.left,&g_window_rect.top);
#endif
    if (!gfx_init(nullptr)) return SDL_APP_FAILURE;
    apply_display_mode(display_mode);
    gfx_ready(); // Startup preparation precedes App initialization; no Pause.
    storage_log("init: gfx ok");
    input_reset();
    input_devices_init(); // 471893 ignores 475050's return value.
    input_set_application_active((SDL_GetWindowFlags(g_sdl_window)&SDL_WINDOW_INPUT_FOCUS)!=0);
    thread_manager_init();
    app_context_init();
    stage_dispatchers_init();

    // 原版 FUN_00471270：malloc 0x39724b8 建游戏数据对象（DAT_0051f65c）；
    // FUN_00453460 每帧还会推进文字系统（DAT_004cf2ac）与 BGM（CSound）。
    game_data_init();
    storage_log("init: game_data ok");
    // 4719c0 and 4719d8 are separate samples, both preceding App/FPS creation.
    deadline=seconds();last_clock=deadline;
    last_present=seconds();
    // 453719..453736 clears the entire FPS object, including its +10 origin.
    g_frame_fps=0;
    fps_task=thread_create(draw_fps);fps_task->flags|=2;
    thread_set_priority(fps_task,0x52);thread_enqueue_render(fps_task);
    storage_log("init: text ok");
    sound_init();
    sound_set_se_enabled(storage_config().data[0x46]!=0);
    sound_set_se_volume(storage_config().data[0x4b]);
    storage_log("init: sound ok");

    // 原版 FUN_00453db0：app 主线程进入 A 队列，优先级 1，flags bit1 置位启用。
    Thread* app_thread = thread_create(app_logic_step);
    thread_set_priority(app_thread, 1);
    thread_set_ctx(app_thread, app_context());
    thread_set_enabled(app_thread, true);
    thread_enqueue_logic(app_thread);

    initialized=true;
    return SDL_APP_CONTINUE;
}

extern "C" SDL_AppResult SDL_AppIterate(void*) {
#ifdef __EMSCRIPTEN__
    if(workbench_clock && !workbench_step) return SDL_APP_CONTINUE;
#endif
    if (close_requested.exchange(false) && !(app_context()->runtime_flags & 0x180))
        app_context()->runtime_flags |= 0x80;
    if(g_requested_display_mode>=0) {
        const int mode=g_requested_display_mode;
        g_requested_display_mode=-1;
        apply_display_mode(mode);
    }
    // 471a82..471d72: recover/request before either frame scheduler.
    if (app_context()->next_state != 3 && !gfx_ready()) {
        deadline=last_clock=last_present=seconds();
#ifndef __EMSCRIPTEN__
        wait_ms(10);
#endif
        return SDL_APP_CONTINUE;
    }
    const bool controlled=compare_enabled();
    const auto& cfg=storage_config();
    const int skip=cfg.data[0x48];
    const bool interval_one=!controlled && gfx_present_interval_one() && skip==0;
    double now=seconds();
    unsigned steps_due = 1;
#ifdef __EMSCRIPTEN__
    if (reset_browser_clock) {
        cadence.reset();
        web_presentation::begin(false,true);
        last_clock = now - step;
        reset_browser_clock = false;
    }
    const double callback_interval=now-last_clock;
    static double display_interval=step;
    if(callback_interval>0 && callback_interval<0.05)
        display_interval+=(callback_interval-display_interval)*0.125;
    else display_interval=step;
    const bool high_refresh=display_interval<step*0.90;
    // SDL's browser display mode has no refresh-rate field. Observe the
    // regular title loop before replay playback can take over the clock.
    // Slow game frames and fast manual replay steps cannot change the layout.
    if (!workbench_clock && app_context()->state==4 && high_refresh) title_high_refresh=true;
    const bool smooth=!workbench_clock && high_refresh && skip==0 &&
        !EM_ASM_INT({ return !!Module['eaglerOptions']?.limitPresentationTo60; });
    steps_due = workbench_clock ? 1 : cadence.advance(callback_interval);
    last_clock = now;
    bool drew_frame = false;
#else
    if(!compare_unpaced() && !interval_one) {
        if(now<last_clock)deadline=now;
        last_clock=now;
        if((deadline-now)*1000.0>=1.5)wait_ms(1);
        if(!(deadline<now)) {
            // 472dd0 may return without running A; 471c6f still clears.
            app_context()->runtime_flags&=~0x10u;
            return SDL_APP_CONTINUE;
        }
        do {deadline+=step;}while(deadline<now);
    }
#endif
    for (unsigned tick = 0; tick < steps_due; ++tick) {
        if (!compare_wait_frame()) return SDL_APP_SUCCESS;
        compare_visual_rng_logic();
        // 471ada / 472e80 / 472fd9: flush and select camera 2 before A.
        gfx_select_camera(2);
        int32_t rc = thread_run_logic();
        compare_end_frame();
        if(rc<=0) {
#ifdef __EMSCRIPTEN__
            // The title's Quit action returns 5 from 455040, stopping A with -1.
            if(app_context()->state==0x11)return SDL_APP_SUCCESS;
#endif
            return rc==0?SDL_APP_SUCCESS:SDL_APP_FAILURE;
        }
        ++draw_cycle;
        if(draw_cycle>skip && gfx_begin()) {
#ifdef __EMSCRIPTEN__
            static uint32_t prior_state=0, prior_stage=0;
            static StageSession* prior_session=nullptr;
            static bool prior_paused=false;
            auto* session=stage_session();
            const bool paused=session && (stage_session_flags()&0x10u);
            auto* app=app_context();
            const bool scene_changed=app->state!=prior_state || app->current_stage!=prior_stage ||
                session!=prior_session || paused!=prior_paused;
            // B3a clears the final composite each tick. Immediate pause captures
            // read @R1; the queued stage-clear capture reads the final composite.
            const bool omit_composite = tick + 1 < steps_due && !smooth && skip == 0 &&
                app->state == 7 && app->next_state == 7 && session && !paused &&
                gfx_game_surfaces_prepared() && !anm_copy_pending() && !(input_state().pressed&ACTION_SNAPSHOT);
            web_presentation::begin(smooth,scene_changed,omit_composite);
            prior_state=app->state;prior_stage=app->current_stage;prior_session=session;prior_paused=paused;
#endif
            gfx_clear();
            thread_run_render();
            gfx_end();
            draw_cycle=0;
            if(interval_one) {
                // 472fd0: setting 1 sleeps only the budget preceding vblank.
                now=seconds();
                const double elapsed=now-last_present;
                if(cfg.data[0x4d]==1 && elapsed>0 && elapsed<step) {
                    const int delay=int((last_present+step-now)*1000.0-3.5);
                    if(delay>0)wait_ms(delay);
                }
            }
            anm_process_copy_requests(); // 472d18/472f57/473124: all three Present branches.
#ifdef __EMSCRIPTEN__
            web_presentation::end();
            drew_frame = true;
#else
            gfx_present();
#endif
            if(interval_one)last_present=seconds();
            // 4728a0 counts the logical frames represented by a presentation.
            const double sampled=seconds();
            if(sampled<fps_start)fps_start=sampled;
            const double elapsed=sampled-fps_start;
            if(elapsed>=1.0) {
                fps_start+=elapsed; // 4728e7: advance by the measured window.
                g_frame_fps=float(double(fps_frames)/elapsed);
                replay_sample_slow_rate(g_frame_fps);
                stage_session_fps_window_end();
                fps_frames=0;
            }
            fps_frames+=skip+1;
        }
        // 471c19 / 471c6f: after this normal iteration, including skipped
        // presentations. A pending/failed device recovery never reaches it.
        app_context()->runtime_flags &= ~0x10u;
    }
#ifdef __EMSCRIPTEN__
    if (!workbench_clock || workbench_present)
        web_presentation::present(smooth,cadence.fraction(),drew_frame);
#endif
    return SDL_APP_CONTINUE;
}

#ifdef __EMSCRIPTEN__
extern "C" EMSCRIPTEN_KEEPALIVE void th18_take_replay_clock() { workbench_clock=true; }
extern "C" EMSCRIPTEN_KEEPALIVE int eagler_replay_step(int present) {
    workbench_step=true; workbench_present=present!=0;
    const auto result=SDL_AppIterate(nullptr);
    workbench_step=false;
    return result==SDL_APP_CONTINUE;
}
extern "C" EMSCRIPTEN_KEEPALIVE void eagler_replay_present() { web_presentation::present(false,0,true); }
#endif

extern "C" void SDL_AppQuit(void*,SDL_AppResult result) {
    if(initialized) {
        app_context_shutdown();compare_shutdown();stage_dispatchers_shutdown();
#ifndef __EMSCRIPTEN__
        save_window_position();
#endif
        storage_config_save();sound_shutdown();thread_remove(fps_task);
        text_destroy(text_manager());game_data_shutdown();anm_shutdown();thread_manager_shutdown();
        input_devices_shutdown();gfx_shutdown();
    }
    dat_close();
    SDL_DestroyWindow(g_sdl_window);SDL_Quit();
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module['th18Stopped']?.($0); }, result == SDL_APP_SUCCESS ? 0 : 1);
#endif
}
SDL_Window* platform_sdl_window() {return g_sdl_window;}
