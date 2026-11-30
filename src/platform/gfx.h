#pragma once
#include <cstdint>
#include <cstddef>
#include "platform/gfx_types.h"

// 平台绘制状态与帧边界。
bool gfx_init(void* native_window);
void gfx_set_display_mode(bool fullscreen, int width, int height);
void gfx_shutdown();
bool gfx_ready();   // 恢复丢失设备；未恢复时暂停帧推进
bool gfx_begin();   // BeginScene；设置页切模式未完成时不绘制
void gfx_clear();   // 清屏
void gfx_set_clear_color(uint32_t color); // 原 DAT_004cd948，STD 13 设置的场景底色
void gfx_end();     // EndScene + backbuffer transfer, before waiting.
void gfx_present();
bool gfx_raster_wait();
bool gfx_present_interval_one();
void gfx_wait_vblank();
// The fixed-function states used by TH18 are submitted only through this layer.
void gfx_set_render_state(GfxRenderState state, uint32_t value);
void gfx_get_render_state(GfxRenderState state, uint32_t* value);
void gfx_set_texture_stage(GfxTextureStage state, uint32_t value);
void gfx_set_sampler_state(GfxSamplerState state, uint32_t value);
void gfx_get_sampler_state(GfxSamplerState state, uint32_t* value);
void gfx_set_transform(GfxTransform state, const GfxMatrix* value);
void gfx_get_transform(GfxTransform state, GfxMatrix* value);
void gfx_set_viewport(const GfxViewport* viewport);
void gfx_get_viewport(GfxViewport* viewport);
void gfx_set_scissor(const GfxRect* rectangle);
void gfx_set_vertex_format(uint32_t format);
void gfx_set_texture(const void* texture);
void gfx_draw_vertices(GfxPrimitive type, uint32_t count, const void* vertices, uint32_t stride);
void gfx_clear_surface(uint32_t flags, uint32_t color, float depth);
void* gfx_create_depth_surface(uint32_t width, uint32_t height);
void* gfx_get_depth_surface();
void gfx_set_depth_surface(void* surface);
void gfx_release_depth_surface(void* surface);
// 场景表面格式：原生为 D3DFMT_A8R8G8B8，SDL/WebGL 为 RGBA8，取值都是 GfxArgb8888。
inline constexpr uint32_t kGfxSceneColorFormat = GfxArgb8888;
// App +b28/+b2c: compare software fields, submit, then write field and device.
void gfx_set_fog(bool enabled);
void gfx_set_depth_write(bool enabled);
// Native scene pixels per 640-space unit (1, 1.5 or 2); independent of window upscaling.
float gfx_render_scale();
// 487580/458480：把上一完整场景的游戏区复制到暂停底图精灵的texture区域。
void gfx_copy_scene_texture(void* texture, const GfxRect& rectangle, const GfxRect& source, bool opaque);
// Boss distortion samples the current full scene (@R), including edge texels.
void gfx_set_layer_target(int index);
void gfx_clear_area(const GfxRect& area, uint32_t flags, uint32_t color);
void* gfx_anm_target(int index); // GPU texture, owned/reset by gfx; caller restores draw state
int32_t gfx_read_scene(uint32_t* pixels, uint32_t& width, uint32_t& height);
// Dynamic card/shop text uses 4-bit ARGB; upload into the VM's atlas rectangle.
void* gfx_create_text_texture(int width, int height);
void gfx_release_texture(void* texture);
void gfx_write_text_texture(const void* texture, const float* uv,
                            const uint16_t* pixels, int stride);
struct AnmSegment;
int32_t gfx_upload_anm_segment(const AnmSegment& segment, void*& texture);
void gfx_load_texture_image(void* texture, const void* data, std::size_t size);
// 456520：整张贴图清零，成就提示载入新图前使用。
void gfx_clear_texture(void* texture);
void gfx_texture_size(const void* texture, uint32_t& width, uint32_t& height);
void* gfx_native_window();
// 4548e0 的相机矩阵；clipped 对应 camera 2 的 +124 绘制视口。
void gfx_select_camera(int camera, bool clipped = false);
int gfx_current_camera();
// Original camera +e0 projection viewport and +10c CPU rejection viewport.
// They remain distinct from camera2's +124 clipped raster pass.
struct GfxAnmCamera {
    GfxViewport viewport;
    GfxViewport main_viewport;
    GfxMatrix view, projection;
    float fov;
    float eye[3], reference[3];
    float fog_start, fog_end, fog_rgb[3];
    uint32_t fog_color;
    bool background;
    float shake_x, shake_y;
};
const GfxAnmCamera& gfx_anm_camera();
const GfxAnmCamera& gfx_screen_anm_camera(int camera);
void gfx_rebuild_screen_camera(int camera);
void gfx_publish_background_camera(const GfxAnmCamera& camera);
// 453380 ready / 455ec0: first acquisition and repeated preparation differ.
void gfx_prepare_game_surfaces();
bool gfx_game_surfaces_prepared();
// 原相机 +0xfc/+0x100，以640x480画布像素为单位。
void gfx_set_camera_shake(int camera, float x, float y);
void gfx_get_camera_shake(int camera, float& x, float& y);

// Shared original camera preparation and ANM device-state ordering.
void gfx_create_camera_state();
void gfx_release_camera_state();
void gfx_initialize_anm_state();
void gfx_begin_anm_frame();
