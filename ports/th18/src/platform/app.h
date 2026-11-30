#pragma once

// Shared application state; the native executable owns its Windows entry.
#ifndef TH18_SDL
int platform_run(void* instance);
#endif
float platform_frame_fps();
// Original 56ad00: menu/loading=0, active scene=1, session frame five=2.
void platform_set_frame_wait_slot(int slot);
int platform_frame_wait_slot();
int platform_display_mode();
float platform_display_scale();
void platform_set_display_mode(int mode); // 456ec8: apply at the next outer-loop rebuild.

#ifdef TH18_SDL
struct SDL_Window;
SDL_Window* platform_sdl_window();
#endif
#ifdef __EMSCRIPTEN__
bool platform_web_high_refresh();
#endif
