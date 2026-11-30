#include "platform/gfx.h"
#include "numeric/d3dx_camera.h"
#include "numeric/d3dx_matrix.h"
#include "presentation/anm.h"
#include "stage/stage.h"
#include "stage/distortion_mesh.h"
#include "stage/background.h"
#include <cmath>

static int g_camera = 2;
static float g_camera_shake[4][2];
static GfxAnmCamera g_anm_cameras[4];
static bool g_game_surfaces_requested;
static bool g_game_surfaces_prepared;
static void update_anm_camera(int index);
// 004cd918/004cd91c start at zero and survive device Reset.
static uint32_t g_fog_enabled;
static uint32_t g_depth_write;

static uint32_t g_clear_color = 0xff000000u;
void gfx_set_clear_color(uint32_t color) { g_clear_color = color; }

// 4553b0 clears the prior screen, then starts the frame inside the first @R.
void gfx_clear() {
    gfx_set_layer_target(-1);
    gfx_set_render_state(GfxScissor, false);
    if (gfx_game_surfaces_prepared()) {
        gfx_clear_surface(GfxClearColor | GfxClearDepth, 0xffffffffu, 1);
        gfx_set_layer_target(0);
        const auto& vp = gfx_screen_anm_camera(3).main_viewport;
        gfx_clear_area({int(vp.X),int(vp.Y),int(vp.X+vp.Width),int(vp.Y+vp.Height)}, GfxClearColor | GfxClearDepth, g_clear_color);
    } else {
        gfx_clear_surface(GfxClearColor | GfxClearDepth, g_clear_color, 1);
    }
    gfx_select_camera(2); // 4553b0 B01 -> 455512, separately from the pre-A selection.
}

void gfx_set_fog(bool enabled) {
    const uint32_t value = enabled;
    if (g_fog_enabled == value) return;
    anm_flush_batch();
    g_fog_enabled = value;
    gfx_set_render_state(GfxFog, value);
}

void gfx_set_depth_write(bool enabled) {
    const uint32_t value = enabled;
    if (g_depth_write == value) return;
    anm_flush_batch();
    g_depth_write = value;
    gfx_set_render_state(GfxDepthWrite, value);
}

void gfx_initialize_anm_state() {
    // 4740d0's shared blend/alpha/sampler state, on CreateDevice and Reset.
    // 4740d0 writes only the device: the two App cache fields are retained.
    gfx_set_render_state(GfxFog,true);
    gfx_set_render_state(GfxBlend,true);
    gfx_set_render_state(GfxSeparateAlphaBlend,true);
    gfx_set_render_state(GfxSourceBlend,GfxSourceAlpha);
    gfx_set_render_state(GfxDestinationBlend,GfxInverseSourceAlpha);
    gfx_set_render_state(GfxBlendOperation,GfxBlendAdd);
    gfx_set_render_state(GfxSourceAlphaBlend,GfxBlendOne);
    gfx_set_render_state(GfxDestinationAlphaBlend,GfxBlendZero);
    gfx_set_render_state(GfxAlphaBlendOperation,GfxBlendAdd);
    gfx_set_render_state(GfxAlphaTest,true);
    gfx_set_render_state(GfxAlphaReference,1); // 4741ee
    gfx_set_render_state(GfxAlphaCompare,GfxGreaterEqual); // 474200
    gfx_set_sampler_state(GfxMipFilter,GfxNoFilter);
    gfx_set_sampler_state(GfxMinFilter,GfxLinear);
    gfx_set_sampler_state(GfxMagFilter,GfxLinear);
    gfx_set_sampler_state(GfxAddressW,GfxClamp);
    gfx_set_sampler_state(GfxAddressU,GfxRepeat);
    gfx_set_sampler_state(GfxAddressV,GfxRepeat);
    gfx_set_texture_stage(GfxTextureTransform,GfxTextureCoordinates2); // 47433d.
    anm_reset_blend_cache(); // 4743d8; U/V cache bytes are not reset here.
}

void gfx_select_camera(int camera, bool clipped) {
    anm_flush_batch(); // 4548e0, including reselection of the same camera.
    g_camera = camera;
    // 4548e0 binds the stored matrices. The B pass selects +10c, or
    // camera 2's +124 viewport for the clipped playfield layers.
    const auto& selected=g_anm_cameras[camera];
    GfxViewport viewport=selected.main_viewport;
    if(clipped && camera==2) {
        const float scale=gfx_render_scale();
        viewport={uint32_t(32*scale),uint32_t(16*scale),uint32_t(384*scale),uint32_t(448*scale),0,1};
    }
    gfx_set_viewport(&viewport);
    gfx_set_transform(GfxView,&selected.view);
    gfx_set_transform(GfxProjection,&selected.projection);
    const bool game_clip = clipped || (stage::g_stage != nullptr && camera != 2);
    const auto vp = g_anm_cameras[camera].viewport;
    const GfxRect clip = game_clip && camera != 2 ?
        GfxRect{int32_t(vp.X), int32_t(vp.Y), int32_t(vp.X + vp.Width), int32_t(vp.Y + vp.Height)} :
        game_clip ?
        GfxRect{int32_t(32 * gfx_render_scale()), int32_t(16 * gfx_render_scale()),
             int32_t(416 * gfx_render_scale()), int32_t(464 * gfx_render_scale())} :
        GfxRect{0, 0, int32_t(640 * gfx_render_scale()), int32_t(480 * gfx_render_scale())};
    gfx_set_scissor(&clip);
    gfx_set_render_state(GfxScissor, game_clip ? true : false);
    gfx_set_render_state(GfxDepthCompare, GfxAlways);
}

int gfx_current_camera() { return g_camera; }

void gfx_rebuild_screen_camera(int index) {
    // 454950 constructs the eye from the viewport and the camera's current FOV.
    auto& camera=g_anm_cameras[index];
    const auto& vp=camera.viewport;
    const float cx=float(vp.X)+float(vp.Width)*0.5f,cy=float(vp.Y)+float(vp.Height)*0.5f;
    const float tangent=float(std::tan(double(camera.fov*0.5f)));
    const float eye[]={cx,cy,float(vp.Height/2)/tangent};
    const float target[]={cx,cy,0},up[]={0,-1,0};
    th18math::matrix_look_at(camera.view,eye,target,up);
    th18math::matrix_perspective(camera.projection,camera.fov,float(vp.Width)/float(vp.Height),1,10000);
}

static void update_anm_camera(int index) {
    GfxAnmCamera camera{};
    const float scale = gfx_render_scale();
    if (index == 2)
        camera.viewport = {0,0,uint32_t(640*scale),uint32_t(480*scale),0,1};
    else if (index == 3)
        camera.viewport = {uint32_t((640*scale-408)*0.5f),uint32_t((480*scale-472)*0.5f),408,472,0,1};
    else
        camera.viewport = {uint32_t((index == 1 ? 128 : 32)*scale),uint32_t(16*scale),
                           uint32_t(384*scale),uint32_t(448*scale),0,1};
    camera.main_viewport = camera.viewport;
    camera.fov=0.5235987901687622f;
    camera.shake_x = g_camera_shake[index][0]*scale;
    camera.shake_y = g_camera_shake[index][1]*scale;
    g_anm_cameras[index]=camera;
    gfx_rebuild_screen_camera(index);
}

const GfxAnmCamera& gfx_anm_camera() {
    const auto* background=stage_background_anm_camera();
    return background?*background:g_anm_cameras[g_camera];
}

const GfxAnmCamera& gfx_screen_anm_camera(int camera) {return g_anm_cameras[camera];}
void gfx_publish_background_camera(const GfxAnmCamera& camera) {
    g_anm_cameras[3]=camera;
    g_anm_cameras[3].background=false;
}

void gfx_prepare_game_surfaces() {
    g_game_surfaces_requested=true;
    // 455ec0: an existing +1ac copies camera0 to camera3; first acquisition
    // leaves 454b20's fixed offscreen camera intact.
    if(g_game_surfaces_prepared) {
        g_anm_cameras[3]=g_anm_cameras[0];
        g_camera_shake[3][0]=g_camera_shake[0][0];
        g_camera_shake[3][1]=g_camera_shake[0][1];
        return;
    }
    g_game_surfaces_prepared=true;
    distortion_prepare_surfaces();
}

void gfx_set_camera_shake(int camera, float x, float y) {
    g_camera_shake[camera][0] = x;
    g_camera_shake[camera][1] = y;
    g_anm_cameras[camera].shake_x=x*gfx_render_scale();
    g_anm_cameras[camera].shake_y=y*gfx_render_scale();
}

void gfx_get_camera_shake(int camera, float& x, float& y) {
    x = g_camera_shake[camera][0];
    y = g_camera_shake[camera][1];
}

void gfx_create_camera_state() {
    for(int i=0;i<4;++i)update_anm_camera(i);
    if(g_game_surfaces_requested)gfx_prepare_game_surfaces();
}

void gfx_release_camera_state() {g_game_surfaces_prepared=false;}
bool gfx_game_surfaces_prepared() { return g_game_surfaces_prepared; }

void gfx_begin_anm_frame() {
    anm_begin_batch();
    // 471ba0 / 472ef6 / 47304f: invalidate only Fog on each drawn frame.
    g_fog_enabled=0xff;
    gfx_set_fog(false);
}
