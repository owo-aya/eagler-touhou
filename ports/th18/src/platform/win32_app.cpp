#include <windows.h>
#include <shellapi.h>
#include <timeapi.h>
#ifdef TH18_SDL
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstdio>

#include "core/app.h"
#include "core/frame.h"
#include "core/frame_input.h"
#include "core/input.h"
#include "core/thread.h"
#include "dev/compare.h"
#include "platform/gfx.h"
#include "platform/input.h"
#include "platform/win32_app.h"
#include "presentation/sound.h"
#include "presentation/anm.h"
#include "presentation/text.h"
#include "resources/dat.h"
#include "replay/replay.h"
#include "storage/storage.h"
#include "gameplay/score_data.h"
#include "stage/stage.h"
#include "stage/session.h"

static float g_frame_fps=0.0f;
// Title's worker publishes +20d0 while Present/Sleep can block the main thread.
static std::atomic<int> g_frame_wait_slot{0};
void platform_set_frame_wait_slot(int slot) {g_frame_wait_slot.store(slot,std::memory_order_relaxed);}
int platform_frame_wait_slot() {return g_frame_wait_slot.load(std::memory_order_relaxed);}
float platform_frame_fps() {return g_frame_fps;}

static ThreadStatus app_logic_step(void* ctx) {
    // 453460: A1 runs again on every replay A0x23 rescan, including input.
    sound_update();
    input_update(compare_enabled() && !compare_device_input() ? compare_input() : input_sample_device());
    frame_update(input_frame());
    if (!compare_service_loading()) return THREAD_STOP_ZERO;
    return app_context_step(ctx);
}

static HWND g_window;
#ifdef TH18_SDL
static SDL_Window* g_sdl_window;
#endif
static bool g_quit_requested;
static int g_exit_code;
static int g_display_mode=3;
static int g_desktop_width,g_desktop_height;
static int g_backbuffer_height;
static float g_display_scale=1.0f;
static RECT g_window_rect;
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

#ifdef TH18_SDL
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
    // SDL owns fullscreen and the OpenGL drawable's size.
    gfx_set_display_mode(false,backbuffer_width,backbuffer_height);
#else
    if(g_display_mode>=3 && g_display_mode<=7)GetWindowRect(g_window,&g_window_rect);
    if(mode<3) {
        SetWindowLongW(g_window,GWL_STYLE,0x90000000u);
        SetWindowPos(g_window,nullptr,0,0,client_width,client_height,SWP_FRAMECHANGED|SWP_SHOWWINDOW|SWP_NOZORDER);
    } else if(mode<8) {
        SetWindowLongW(g_window,GWL_STYLE,0x10cb0000);
        RECT bounds{0,0,client_width,client_height};AdjustWindowRectEx(&bounds,0x10cb0000,FALSE,0);
        const LONG width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;
        MONITORINFO monitor{sizeof(MONITORINFO)};
        GetMonitorInfoW(MonitorFromRect(&g_window_rect,MONITOR_DEFAULTTONEAREST),&monitor);
        const RECT& work=monitor.rcWork;
        const LONG x=std::max(work.left,std::min(g_window_rect.left,work.right-width));
        const LONG y=std::max(work.top,std::min(g_window_rect.top,work.bottom-height));
        SetWindowPos(g_window,nullptr,x,y,width,height,
                     SWP_FRAMECHANGED|SWP_SHOWWINDOW|SWP_NOZORDER);
        ShowWindow(g_window,SW_SHOWNORMAL);
    } else {
        SetWindowLongW(g_window,GWL_STYLE,0);
        ShowWindow(g_window,SW_SHOW);
        SetWindowPos(g_window,nullptr,0,0,client_width,client_height,SWP_SHOWWINDOW|SWP_NOZORDER);
    }
    gfx_set_display_mode(mode<3,backbuffer_width,backbuffer_height);
#endif
    g_backbuffer_height=backbuffer_height;
    g_display_mode=mode;
    storage_config().data[0x47]=static_cast<uint8_t>(mode);
    GetWindowRect(g_window,&g_window_rect);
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

void save_window_position() {
#ifdef TH18_SDL
    if(g_display_mode>=3 && g_display_mode<=7 && !(SDL_GetWindowFlags(g_sdl_window)&SDL_WINDOW_MINIMIZED)) {
        int x,y;SDL_GetWindowPosition(g_sdl_window,&x,&y);
        *reinterpret_cast<int32_t*>(storage_config().data+0x54)=x;
        *reinterpret_cast<int32_t*>(storage_config().data+0x58)=y;
    }
#else
    // 最小化时GetWindowRect会返回(-32000,-32000)，不能存为下次启动位置。
    if(g_display_mode>2 && !IsIconic(g_window)) {
        GetWindowRect(g_window,&g_window_rect);
        *reinterpret_cast<int32_t*>(storage_config().data+0x54)=g_window_rect.left;
        *reinterpret_cast<int32_t*>(storage_config().data+0x58)=g_window_rect.top;
    }
#endif
}

// exe 所在目录（不带末尾反斜杠）。
void exe_dir(wchar_t* buf, size_t cap) {
    GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(cap));
    wchar_t* slash = wcsrchr(buf, L'\\');
    if (slash != nullptr) {
        *slash = L'\0';
    }
}

void to_ansi(const wchar_t* src, char* dst, size_t cap) {
    WideCharToMultiByte(CP_ACP, 0, src, -1, dst, static_cast<int>(cap), nullptr, nullptr);
}

// 原版按 exe 目录找资源；重建版支持 --game-dir / --user-dir（相对路径按 exe 目录展开）。
void resolve_dirs(char* game_dir, size_t game_cap, char* user_dir, size_t user_cap) {
    wchar_t base[520];
    exe_dir(base, 520);
    to_ansi(base, game_dir, game_cap);
    to_ansi(base, user_dir, user_cap);

    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv == nullptr) {
        return;
    }
    for (int i = 1; i + 1 < argc; ++i) {
        if (wcscmp(argv[i], L"--game-dir") == 0) {
            to_ansi(argv[i + 1], game_dir, game_cap);
        } else if (wcscmp(argv[i], L"--user-dir") == 0) {
            to_ansi(argv[i + 1], user_dir, user_cap);
        }
    }
    LocalFree(argv);
}

#ifndef TH18_SDL
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ACTIVATEAPP:
        input_set_application_active(wp != 0); // 4722b7: shared keyboard focus flag.
        return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_CLOSE:
        if ((app_context()->runtime_flags & 0x180) == 0)
            app_context()->runtime_flags |= 0x80;
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
#endif

bool pump_events() {
#ifdef TH18_SDL
    SDL_Event event;
    while(SDL_PollEvent(&event)) {
        switch(event.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            if((app_context()->runtime_flags&0x180)==0)app_context()->runtime_flags|=0x80;
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:input_set_application_active(true);break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:input_set_application_active(false);break;
        case SDL_EVENT_JOYSTICK_ADDED:
        case SDL_EVENT_JOYSTICK_REMOVED:input_devices_refresh();break;
        }
    }
#else
    MSG msg;
    while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
        if(msg.message==WM_QUIT){g_exit_code=int(msg.wParam);g_quit_requested=true;break;}
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
#endif
    return !g_quit_requested;
}

void wait_ms(unsigned milliseconds) {
#ifdef TH18_SDL
    SDL_Delay(milliseconds);
#else
    Sleep(milliseconds);
#endif
}

}  // namespace

int platform_run(HINSTANCE hinst) {
    compare_parse_command_line();
#ifdef TH18_SDL
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,"1");
    if(!SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMEPAD))return 1;
#endif
    timeBeginPeriod(1);
    // 4726ef/4726ff: establish the clock before window/resource initialization.
#ifdef TH18_SDL
    const uint64_t freq=SDL_GetPerformanceFrequency(),origin=SDL_GetPerformanceCounter();
#else
    LARGE_INTEGER freq,origin;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&origin);
#endif
    double clock_offset=0;
    const auto seconds=[&]() {
#ifdef TH18_SDL
        const double elapsed=double(SDL_GetPerformanceCounter()-origin)/double(freq);
#else
        LARGE_INTEGER value;QueryPerformanceCounter(&value);
        const double elapsed=double(value.QuadPart-origin.QuadPart)/double(freq.QuadPart);
#endif
        if(elapsed<clock_offset)clock_offset=elapsed; // 473414..473459.
        return elapsed-clock_offset;
    };

    char game_dir[520];
    char user_dir[520];
    resolve_dirs(game_dir, sizeof(game_dir), user_dir, sizeof(user_dir));
    storage_set_game_dir(game_dir);
    storage_set_user_dir(user_dir);
    storage_config_init();
    score_init();
    SetCurrentDirectoryA(game_dir);

    // 原版 FUN_00471270 启动时打开 th18.dat（FUN_0046eb80）。
    char dat_path[600];
    std::snprintf(dat_path, sizeof(dat_path), "%s\\th18.dat", game_dir);
    if (!dat_open(dat_path)) {
        MessageBoxW(nullptr, L"找不到 th18.dat", L"东方虹龙洞", MB_ICONERROR);
        return 0;
    }

#ifndef TH18_SDL
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"TH18";
    RegisterClassExW(&wc);

    DEVMODEW desktop{};desktop.dmSize=sizeof(desktop);EnumDisplaySettingsW(nullptr,ENUM_CURRENT_SETTINGS,&desktop);
    g_desktop_width=desktop.dmPelsWidth;g_desktop_height=desktop.dmPelsHeight;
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
    const int window_x=*reinterpret_cast<const int32_t*>(storage_config().data+0x54);
    const int window_y=*reinterpret_cast<const int32_t*>(storage_config().data+0x58);
#ifdef TH18_SDL
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,3);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE,0);
    g_sdl_window=SDL_CreateWindow("TH18 - SDL OpenGL",640,480,SDL_WINDOW_HIDDEN|SDL_WINDOW_OPENGL);
    if(!g_sdl_window){storage_log("SDL window: %s",SDL_GetError());SDL_Quit();return 1;}
    SDL_SetWindowPosition(g_sdl_window,
        window_x==INT32_MIN?SDL_WINDOWPOS_CENTERED:window_x,
        window_y==INT32_MIN?SDL_WINDOWPOS_CENTERED:window_y);
    HWND hwnd=static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(g_sdl_window),
        SDL_PROP_WINDOW_WIN32_HWND_POINTER,nullptr));
#else
    RECT rc{0,0,640,480};AdjustWindowRectEx(&rc,0x00cb0000,FALSE,0);
    HWND hwnd=CreateWindowExW(0,L"TH18",L"东方虹龙洞",0x00cb0000,window_x,window_y,
        rc.right-rc.left,rc.bottom-rc.top,nullptr,nullptr,hinst,nullptr);
#endif
    g_window=hwnd;GetWindowRect(hwnd,&g_window_rect);

    gfx_init(hwnd);
    apply_display_mode(display_mode);
    gfx_ready(); // Startup preparation precedes App initialization; no Pause.
    storage_log("init: gfx ok");
    input_reset();
    input_devices_init(); // 471893 ignores 475050's return value.
#ifdef TH18_SDL
    input_set_application_active((SDL_GetWindowFlags(g_sdl_window)&SDL_WINDOW_INPUT_FOCUS)!=0);
#endif
    thread_manager_init();
    app_context_init();
    stage_dispatchers_init();

    // 原版 FUN_00471270：malloc 0x39724b8 建游戏数据对象（DAT_0051f65c）；
    // FUN_00453460 每帧还会推进文字系统（DAT_004cf2ac）与 BGM（CSound）。
    game_data_init();
    storage_log("init: game_data ok");
    // 4719c0 and 4719d8 are separate samples, both preceding App/FPS creation.
    double deadline=seconds(),last_clock=deadline;
    double last_present=seconds(),before_present=last_present;
    // 453719..453736 clears the entire FPS object, including its +10 origin.
    double fps_start=0;
    uint32_t fps_frames=0;
    g_frame_fps=0;
    Thread* fps_task=thread_create(draw_fps);fps_task->flags|=2;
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

    const double step = 1.0 / LOGIC_FPS;
    int draw_cycle=-4; // 471a91 startup presentation delay.
    const int sleep_limit[4]={15,12,12,8};
    int sleep_budget[4]={15,12,12,8};
    int sleep_recovery[4]={};

    for (;;) {
        if (!pump_events()) {
                app_context_shutdown();
                compare_shutdown();
                stage_dispatchers_shutdown();
                save_window_position();
                storage_config_save();
                sound_shutdown();
                thread_remove(fps_task);
                text_destroy(text_manager());
                game_data_shutdown();
                anm_shutdown();
                thread_manager_shutdown();
                dat_close();
                input_devices_shutdown();
                gfx_shutdown();
#ifdef TH18_SDL
                SDL_DestroyWindow(g_sdl_window);SDL_Quit();
#endif
                timeEndPeriod(1);
                return g_exit_code;
        }

        if(g_requested_display_mode>=0) {
            const int mode=g_requested_display_mode;
            g_requested_display_mode=-1;
            apply_display_mode(mode);
        }
        // 471a82..471d72: recover/request before either frame scheduler.
        if (app_context()->next_state != 3 && !gfx_ready()) {
            deadline=last_clock=last_present=before_present=seconds();
            wait_ms(10);
            continue;
        }
        const bool controlled=compare_enabled();
        const auto& cfg=storage_config();
        const int skip=cfg.data[0x48];
        const bool raster=!controlled && gfx_raster_wait();
        const bool interval_one=!controlled && gfx_present_interval_one() && skip==0;
        double now=seconds();
        if(!compare_unpaced() && !raster && !interval_one) {
            // 472dd0: move the deadline past now, execute one logic step.
            if(now<last_clock)deadline=now;
            last_clock=now;
            if((deadline-now)*1000.0>=1.5)wait_ms(1);
            if(!(deadline<now)) {
                // 472dd0 may return without running A; 471c6f still clears.
                app_context()->runtime_flags&=~0x10u;
                continue;
            }
            do {deadline+=step;}while(deadline<now);
        }
        {
            if (!compare_wait_frame()) {
                g_quit_requested=true;
                continue;
            }
            compare_visual_rng_logic();
            // 471ada / 472e80 / 472fd9: flush and select camera 2 before A.
            gfx_select_camera(2);
            int32_t rc = thread_run_logic();
            compare_end_frame();
            if (rc <= 0) {
                app_context_shutdown();
                compare_shutdown();
                stage_dispatchers_shutdown();
                save_window_position();
                storage_config_save();
                // 原版主循环：FUN_004012e0 返回 0=退出（STOP_ZERO）、-1=重启，
                // 其余为正常帧（执行过的线程数）。
                sound_shutdown();
                thread_remove(fps_task);
                text_destroy(text_manager());
                game_data_shutdown();
                anm_shutdown();
                thread_manager_shutdown();
                dat_close();
                input_devices_shutdown();
                gfx_shutdown();
#ifdef TH18_SDL
                SDL_DestroyWindow(g_sdl_window);SDL_Quit();
#endif
                timeEndPeriod(1);
                return rc == 0 ? 0 : 1;
            }
            ++draw_cycle;
            if(draw_cycle>skip && gfx_begin()) {
                gfx_clear();
                thread_run_render();
                gfx_end();
                draw_cycle=0;
                if(raster) {
                    // 472b50: four independent adaptive post-Present sleep budgets.
                    now=seconds();
                    int slot=platform_frame_wait_slot(); // 472b6f.
                    const int remaining=int((last_present+step-now)*1000.0-2.5);
                    if(sleep_budget[slot]<remaining) {
                        ++sleep_recovery[slot];
                        slot=platform_frame_wait_slot(); // 472bd2.
                        if(sleep_recovery[slot]>=15) {
                            if(sleep_budget[slot]<sleep_limit[slot]) {
                                ++sleep_budget[slot];
                                slot=platform_frame_wait_slot(); // 472c00.
                            }
                            sleep_recovery[slot]=0;
                        }
                    } else {
                        sleep_budget[slot]=std::max(remaining,0);
                        sleep_recovery[platform_frame_wait_slot()]=0; // 472bb5.
                    }
                    now=seconds();
                    if(now<before_present)before_present=now;
                    if(now-before_present>=0.019) {
                        slot=platform_frame_wait_slot(); // 472ced.
                        if(sleep_budget[slot]>0)--sleep_budget[slot];
                    } else if(g_display_mode<3) {
                        while(seconds()-before_present<0.013)wait_ms(1);
                        gfx_wait_vblank();
                    }
                    before_present=seconds();
                } else if(interval_one) {
                    // 472fd0: setting 1 sleeps only the budget preceding vblank.
                    now=seconds();
                    const double elapsed=now-last_present;
                    if(cfg.data[0x4d]==1 && elapsed>0 && elapsed<step) {
                        const int delay=int((last_present+step-now)*1000.0-3.5);
                        if(delay>0)wait_ms(delay);
                    }
                    before_present=seconds();
                }
                anm_process_copy_requests(); // 472d18/472f57/473124: all three Present branches.
                gfx_present();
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
                if(raster) {
                    seconds(); // 472d75 precedes both post-Present slot reads.
                    if(sleep_budget[platform_frame_wait_slot()]>0) { // 472d7a.
                        timeBeginPeriod(1);
                        wait_ms(sleep_budget[platform_frame_wait_slot()]); // 472d95.
                        timeEndPeriod(1);
                    }
                    last_present=seconds();
                }
            }
            // 471c19 / 471c6f: after this normal iteration, including skipped
            // presentations. A pending/failed device recovery never reaches it.
            app_context()->runtime_flags &= ~0x10u;
        }
    }
}

#ifdef TH18_SDL
SDL_Window* platform_sdl_window() {return g_sdl_window;}
#endif
