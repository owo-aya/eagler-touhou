#pragma once
#include <cstdint>
#include <cstddef>
#include <d3d9.h>
#include <windows.h>

// D3D9 设备与绘制帧边界。
bool gfx_init(HWND hwnd);
void gfx_set_display_mode(bool fullscreen, int width, int height);
void gfx_shutdown();
bool gfx_ready();   // 恢复丢失设备；未恢复时暂停帧推进
bool gfx_begin();   // BeginScene；设置页切模式未完成时不绘制
void gfx_clear();   // 清屏
void gfx_set_clear_color(D3DCOLOR color); // 原 DAT_004cd948，STD 13 设置的场景底色
void gfx_end();     // EndScene + backbuffer transfer, before waiting.
void gfx_present();
bool gfx_raster_wait();
bool gfx_present_interval_one();
void gfx_wait_vblank();
IDirect3DDevice9* gfx_device();
// App +b28/+b2c: compare software fields, submit, then write field and device.
void gfx_set_fog(bool enabled);
void gfx_set_depth_write(bool enabled);
// Native scene pixels per 640-space unit (1, 1.5 or 2); independent of window upscaling.
float gfx_render_scale();
// 487580/458480：把上一完整场景的游戏区复制到暂停底图精灵的texture区域。
HRESULT gfx_copy_game_surface(IDirect3DSurface9* destination, const RECT& rectangle, const RECT& source);
// Boss distortion samples the current full scene (@R), including edge texels.
IDirect3DTexture9* gfx_sample_scene(); // GPU texture, owned/reset by gfx; caller restores draw state
HRESULT gfx_read_scene(uint32_t* pixels, uint32_t& width, uint32_t& height);
// Dynamic card/shop text uses 4-bit ARGB; upload into the VM's atlas rectangle.
void* gfx_create_text_texture(int width, int height);
void gfx_release_texture(void* texture);
void gfx_write_text_texture(const void* texture, const float* uv,
                            const uint16_t* pixels, int stride);
struct AnmSegment;
int32_t gfx_upload_anm_segment(const AnmSegment& segment, void*& texture);
void gfx_load_texture_image(void* texture, const void* data, std::size_t size);
void gfx_texture_size(const void* texture, uint32_t& width, uint32_t& height);
HWND gfx_hwnd();
// 当前1280虚拟画布的原相机pass；clipped对应camera2的+124裁剪viewport。
void gfx_select_camera(int camera, bool clipped = false);
int gfx_current_camera();
// Original camera +e0 projection viewport and +10c CPU rejection viewport.
// They remain distinct from camera2's +124 clipped raster pass.
struct GfxAnmCamera {
    D3DVIEWPORT9 viewport;
    D3DVIEWPORT9 main_viewport;
    D3DMATRIX view, projection;
    float eye[3], reference[3];
    float fog_start, fog_end, fog_rgb[3];
    uint32_t fog_color;
    bool background;
    bool offscreen;
    float shake_x, shake_y, scene_scale, scene_x, scene_y;
};
const GfxAnmCamera& gfx_anm_camera();
const GfxAnmCamera& gfx_screen_anm_camera(int camera);
void gfx_publish_background_camera(const GfxAnmCamera& camera);
// 453380 ready / 455ec0: first acquisition and repeated preparation differ.
void gfx_prepare_game_surfaces();
// 原相机 +0xfc/+0x100，以640x480画布像素为单位。
void gfx_set_camera_shake(int camera, float x, float y);
void gfx_get_camera_shake(int camera, float& x, float& y);
