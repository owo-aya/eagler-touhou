#include <d3d9.h>
#include <cmath>
#include <cstring>

#include "platform/gfx.h"
#include "presentation/anm.h"
#include "platform/win32_app.h"
#include "stage/stage.h"
#include "stage/background.h"
#include "storage/storage.h"
#include "dev/compare.h"
#include "core/app.h"

static IDirect3D9* g_d3d = nullptr;
static IDirect3DDevice9* g_dev = nullptr;
static HWND g_hwnd = nullptr;
static int g_camera = 2;
static float g_camera_shake[4][2];
static GfxAnmCamera g_anm_cameras[4];
static bool g_game_surfaces_requested;
static bool g_game_surfaces_prepared;
static void update_anm_camera(int index);
static IDirect3DTexture9* g_scene_texture = nullptr;
static IDirect3DSurface9* g_scene_surface = nullptr;
static IDirect3DTexture9* g_scene_sample_texture = nullptr;
static IDirect3DSurface9* g_scene_sample_surface = nullptr;
static IDirect3DSurface9* g_backbuffer = nullptr;
static HMODULE g_d3dx = nullptr;
using LoadSurfaceFromSurface = HRESULT(WINAPI*)(IDirect3DSurface9*, const PALETTEENTRY*, const RECT*,
    IDirect3DSurface9*, const PALETTEENTRY*, const RECT*, DWORD, D3DCOLOR);
static LoadSurfaceFromSurface g_load_surface = nullptr;
static D3DPRESENT_PARAMETERS g_present;
static bool g_reset_pending = false;
static bool g_raster_wait;
static D3DCOLOR g_clear_color = 0xff000000; // DAT_004cd948
static float g_render_scale = 1.0f;
// 004cd918/004cd91c start at zero and survive device Reset.
static uint32_t g_fog_enabled;
static uint32_t g_depth_write;

void gfx_set_render_state(D3DRENDERSTATETYPE state,DWORD value) {g_dev->SetRenderState(state,value);}
void gfx_get_render_state(D3DRENDERSTATETYPE state,DWORD* value) {g_dev->GetRenderState(state,value);}
void gfx_set_texture_stage(D3DTEXTURESTAGESTATETYPE state,DWORD value) {g_dev->SetTextureStageState(0,state,value);}
void gfx_set_sampler_state(D3DSAMPLERSTATETYPE state,DWORD value) {g_dev->SetSamplerState(0,state,value);}
void gfx_get_sampler_state(D3DSAMPLERSTATETYPE state,DWORD* value) {g_dev->GetSamplerState(0,state,value);}
void gfx_set_transform(D3DTRANSFORMSTATETYPE state,const D3DMATRIX* value) {g_dev->SetTransform(state,value);}
void gfx_get_transform(D3DTRANSFORMSTATETYPE state,D3DMATRIX* value) {g_dev->GetTransform(state,value);}
void gfx_set_viewport(const D3DVIEWPORT9* viewport) {g_dev->SetViewport(viewport);}
void gfx_get_viewport(D3DVIEWPORT9* viewport) {g_dev->GetViewport(viewport);}
void gfx_set_vertex_format(DWORD format) {g_dev->SetFVF(format);}
void gfx_set_texture(const void* texture) {g_dev->SetTexture(0,static_cast<IDirect3DTexture9*>(const_cast<void*>(texture)));}
void gfx_draw_vertices(D3DPRIMITIVETYPE type,UINT count,const void* vertices,UINT stride) {g_dev->DrawPrimitiveUP(type,count,vertices,stride);}
void gfx_clear_surface(DWORD flags,D3DCOLOR color,float depth) {g_dev->Clear(0,nullptr,flags,color,depth,0);}
void* gfx_create_depth_surface(UINT width,UINT height) {
    IDirect3DSurface9* depth=nullptr;
    g_dev->CreateDepthStencilSurface(width,height,D3DFMT_D16,D3DMULTISAMPLE_NONE,0,TRUE,&depth,nullptr);
    return depth;
}
void* gfx_get_depth_surface() {
    IDirect3DSurface9* surface=nullptr;g_dev->GetDepthStencilSurface(&surface);return surface;
}
void gfx_set_depth_surface(void* surface) {g_dev->SetDepthStencilSurface(static_cast<IDirect3DSurface9*>(surface));}
void gfx_release_depth_surface(void* surface) {static_cast<IDirect3DSurface9*>(surface)->Release();}

void* gfx_create_text_texture(int width, int height) {
    IDirect3DTexture9* texture=nullptr;
    g_dev->CreateTexture(width,height,1,0,D3DFMT_A4R4G4B4,D3DPOOL_MANAGED,&texture,nullptr);
    return texture;
}

void gfx_release_texture(void* texture) {
    static_cast<IDirect3DTexture9*>(texture)->Release();
}

void gfx_write_text_texture(const void* handle, const float* uv,
                            const uint16_t* pixels, int stride) {
    auto* texture=static_cast<IDirect3DTexture9*>(const_cast<void*>(handle));
    D3DSURFACE_DESC desc;
    texture->GetLevelDesc(0,&desc);
    const RECT rect{static_cast<LONG>(uv[0]*desc.Width),static_cast<LONG>(uv[1]*desc.Height),
                    static_cast<LONG>(uv[6]*desc.Width),static_cast<LONG>(uv[7]*desc.Height)};
    D3DLOCKED_RECT locked;
    texture->LockRect(0,&locked,&rect,0);
    for(int y=0;y<rect.bottom-rect.top;++y) {
        const auto* row=pixels+y*stride;
        auto* target=static_cast<uint8_t*>(locked.pBits)+y*locked.Pitch;
        if(desc.Format==D3DFMT_A4R4G4B4) {
            std::memcpy(target,row,(rect.right-rect.left)*2);
        } else {
            auto* destination=reinterpret_cast<uint32_t*>(target);
            for(int x=0;x<rect.right-rect.left;++x) {
                const uint16_t p=row[x];
                destination[x]=(((p>>12)&15)<<24|((p>>8)&15)<<16|((p>>4)&15)<<8|(p&15))*17u;
            }
        }
    }
    texture->UnlockRect(0);
}

void gfx_set_fog(bool enabled) {
    const uint32_t value = enabled;
    if (g_fog_enabled == value) return;
    anm_flush_batch();
    g_fog_enabled = value;
    g_dev->SetRenderState(D3DRS_FOGENABLE, value);
}

void gfx_set_depth_write(bool enabled) {
    const uint32_t value = enabled;
    if (g_depth_write == value) return;
    anm_flush_batch();
    g_depth_write = value;
    g_dev->SetRenderState(D3DRS_ZWRITEENABLE, value);
}

static void create_scene_surface() {
    // 4734e0/454b20: rasterize at the selected internal resolution before
    // any larger window/borderless presentation. Pixel rounding happens here.
    g_render_scale = platform_display_scale();
    const UINT width = UINT(640 * g_render_scale), height = UINT(480 * g_render_scale);
    g_dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &g_backbuffer);
    g_dev->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                        D3DPOOL_DEFAULT, &g_scene_texture, nullptr);
    g_scene_texture->GetSurfaceLevel(0, &g_scene_surface);
    g_dev->CreateTexture(width,height,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,
                        D3DPOOL_DEFAULT,&g_scene_sample_texture,nullptr);
    g_scene_sample_texture->GetSurfaceLevel(0,&g_scene_sample_surface);
    for(int i=0;i<4;++i)update_anm_camera(i);
    if(g_game_surfaces_requested)gfx_prepare_game_surfaces();
}

static void release_scene_surface() {
    // 456180 / Reset release the native +1ac surface before preparation.
    g_game_surfaces_prepared=false;
    g_dev->SetTexture(0,nullptr);
    g_scene_sample_surface->Release();g_scene_sample_surface=nullptr;
    g_scene_sample_texture->Release();g_scene_sample_texture=nullptr;
    g_scene_surface->Release();
    g_scene_texture->Release();
    g_backbuffer->Release();
    g_scene_surface = nullptr;
    g_scene_texture = nullptr;
    g_backbuffer = nullptr;
}

HRESULT gfx_read_scene(uint32_t* pixels, uint32_t& width, uint32_t& height) {
    D3DSURFACE_DESC description{};
    g_scene_surface->GetDesc(&description);
    width=description.Width;height=description.Height;
    IDirect3DSurface9* surface=nullptr;
    HRESULT result=g_dev->CreateOffscreenPlainSurface(width,height,description.Format,
        D3DPOOL_SYSTEMMEM,&surface,nullptr);
    if(FAILED(result))return result;
    result=g_dev->GetRenderTargetData(g_scene_surface,surface);
    if(SUCCEEDED(result)) {
        D3DLOCKED_RECT locked{};
        result=surface->LockRect(&locked,nullptr,D3DLOCK_READONLY);
        if(SUCCEEDED(result)) {
            for(uint32_t y=0;y<height;++y)
                std::memcpy(pixels+y*width,static_cast<const uint8_t*>(locked.pBits)+y*locked.Pitch,width*4);
            surface->UnlockRect();
        }
    }
    surface->Release();
    return result;
}

static void initialize_anm_device_state() {
    // 4740d0's shared blend/alpha/sampler state, on CreateDevice and Reset.
    // 4740d0 writes only the device: the two App cache fields are retained.
    g_dev->SetRenderState(D3DRS_FOGENABLE,TRUE);
    g_dev->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
    g_dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,TRUE);
    g_dev->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
    g_dev->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
    g_dev->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);
    g_dev->SetRenderState(D3DRS_SRCBLENDALPHA,D3DBLEND_ONE);
    g_dev->SetRenderState(D3DRS_DESTBLENDALPHA,D3DBLEND_ZERO);
    g_dev->SetRenderState(D3DRS_BLENDOPALPHA,D3DBLENDOP_ADD);
    g_dev->SetRenderState(D3DRS_ALPHATESTENABLE,TRUE);
    g_dev->SetRenderState(D3DRS_ALPHAREF,1); // 4741ee
    g_dev->SetRenderState(D3DRS_ALPHAFUNC,D3DCMP_GREATEREQUAL); // 474200
    g_dev->SetSamplerState(0,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
    g_dev->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);
    g_dev->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
    g_dev->SetSamplerState(0,D3DSAMP_ADDRESSW,D3DTADDRESS_CLAMP);
    g_dev->SetSamplerState(0,D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP);
    g_dev->SetSamplerState(0,D3DSAMP_ADDRESSV,D3DTADDRESS_WRAP);
    g_dev->SetTextureStageState(0,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_COUNT2); // 47433d.
    anm_reset_blend_cache(); // 4743d8; U/V cache bytes are not reset here.
}

bool gfx_init(HWND hwnd) {
    g_hwnd = hwnd;
    g_d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!g_d3d) {
        return false;
    }

    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferFormat = D3DFMT_A8R8G8B8;
    pp.BackBufferWidth = 640;
    pp.BackBufferHeight = 480;
    // 473df0/473b20: non-60Hz desktops and wait mode 3 use QPC.
    HDC dc=GetDC(hwnd);
    const int refresh=GetDeviceCaps(dc,VREFRESH);
    ReleaseDC(hwnd,dc);
    const auto& cfg=storage_config();
    g_raster_wait=cfg.data[0x48]==0 && cfg.data[0x4d]==2 && refresh==60;
    // 473fea always enters 473b20: its final parameters select ONE at 60Hz.
    pp.PresentationInterval=compare_enabled() || cfg.data[0x4d]==3 || refresh!=60 ?
        D3DPRESENT_INTERVAL_IMMEDIATE:D3DPRESENT_INTERVAL_ONE;
    g_present = pp;

    HRESULT hr = g_d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
        D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &g_dev);
    if (SUCCEEDED(hr)) {
        // 原ccfa0是跨Present保留的场景surface，458480暂停底图从这里取图。
        create_scene_surface();
        initialize_anm_device_state(); // 473df0 -> 47409e -> 4740d0
        g_d3dx = LoadLibraryA("d3dx9_43.dll");
        g_load_surface = reinterpret_cast<LoadSurfaceFromSurface>(
            GetProcAddress(g_d3dx, "D3DXLoadSurfaceFromSurface"));
    }
    return SUCCEEDED(hr);
}

static bool reset_device() {
    if (g_scene_surface != nullptr) {
        g_dev->SetRenderTarget(0, g_backbuffer);
        g_dev->SetDepthStencilSurface(nullptr);
        stage_background_release_depth();
        release_scene_surface();
    }
    // Reset改写宽高和窗口格式；下一次切全屏仍需原来的明确格式。
    D3DPRESENT_PARAMETERS parameters = g_present;
    if (FAILED(g_dev->Reset(&parameters))) return false;
    create_scene_surface();
    stage_background_create_depth();
    initialize_anm_device_state(); // 471d68 / 472d61 / 472f9c / 473169
    g_reset_pending = false;
    return true;
}

void gfx_set_display_mode(bool fullscreen, int width, int height) {
    // 473b20 selects the final interval on startup and subsequent mode changes.
    HDC dc=GetDC(g_hwnd);
    const int refresh=GetDeviceCaps(dc,VREFRESH);
    ReleaseDC(g_hwnd,dc);
    if(refresh!=60 || storage_config().data[0x4d]==3)g_raster_wait=false;
    g_present.PresentationInterval=compare_enabled() ||
        storage_config().data[0x4d]==3 || refresh!=60 ?
        D3DPRESENT_INTERVAL_IMMEDIATE:D3DPRESENT_INTERVAL_ONE;
    g_present.Windowed = fullscreen ? FALSE : TRUE;
    g_present.BackBufferWidth = width;
    g_present.BackBufferHeight = height;
    g_reset_pending = true;
}

bool gfx_ready() {
    const HRESULT state = g_dev->TestCooperativeLevel();
    if (state == D3DERR_DEVICELOST) return false;
    if (state == D3DERR_DEVICENOTRESET) g_reset_pending = true;
    if (!g_reset_pending) return true;
    if (!reset_device()) return false;
    // 471d72 belongs to the main-loop recovery/request caller, not Reset.
    // Present's immediate recovery does not publish this notification.
    app_context()->runtime_flags |= 0x10u;
    return true;
}

void gfx_shutdown() {
    if (g_scene_surface != nullptr) release_scene_surface();
    FreeLibrary(g_d3dx);
    if (g_dev) {
        g_dev->Release();
        g_dev = nullptr;
    }
    if (g_d3d) {
        g_d3d->Release();
        g_d3d = nullptr;
    }
}

bool gfx_begin() {
    // 设置页在本帧逻辑中切模式；Reset未完成时不进入绘制。
    if (g_reset_pending) return false;
    g_dev->SetRenderTarget(0, g_scene_surface);
    g_dev->BeginScene();
    anm_begin_batch();
    // 471ba0 / 472ef6 / 47304f: invalidate only Fog on each drawn frame.
    g_fog_enabled = 0xff;
    gfx_set_fog(false);
    return true;
}

void gfx_select_camera(int camera, bool clipped) {
    anm_flush_batch(); // 4548e0, including reselection of the same camera.
    g_camera = camera;
    // Keep the 1280x960 virtual canvas; the viewport selects native raster pixels.
    const D3DVIEWPORT9 viewport{0, 0, DWORD(640 * g_render_scale), DWORD(480 * g_render_scale), 0, 1};
    g_dev->SetViewport(&viewport);
    D3DMATRIX view{};
    view._11 = view._22 = view._33 = view._44 = 1;
    view._41 = 2.0f * g_camera_shake[camera][0];
    view._42 = 2.0f * g_camera_shake[camera][1];
    D3DMATRIX projection{};
    projection._11 = 2.0f / 1280;
    projection._22 = -2.0f / 960;
    projection._33 = 1;
    projection._41 = -1;
    projection._42 = 1;
    projection._44 = 1;
    g_dev->SetTransform(D3DTS_VIEW, &view);
    g_dev->SetTransform(D3DTS_PROJECTION, &projection);
    const bool game_clip = clipped || (stage::g_stage != nullptr && camera != 2);
    const RECT clip = game_clip ?
        RECT{LONG(32 * g_render_scale), LONG(16 * g_render_scale),
             LONG(416 * g_render_scale), LONG(464 * g_render_scale)} :
        RECT{0, 0, LONG(640 * g_render_scale), LONG(480 * g_render_scale)};
    g_dev->SetScissorRect(&clip);
    g_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, game_clip ? TRUE : FALSE);
    g_dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_ALWAYS);
}

int gfx_current_camera() { return g_camera; }

static void update_anm_camera(int index) {
    GfxAnmCamera camera{};
    const float scale = g_render_scale;
    if (index == 2)
        camera.viewport = {0,0,DWORD(640*scale),DWORD(480*scale),0,1};
    else if (index == 3)
        camera.viewport = {DWORD((640*scale-408)*0.5f),DWORD((480*scale-472)*0.5f),408,472,0,1};
    else
        camera.viewport = {DWORD((index == 1 ? 128 : 32)*scale),DWORD(16*scale),
                           DWORD(384*scale),DWORD(448*scale),0,1};
    camera.main_viewport = camera.viewport;
    camera.scene_scale=1;
    camera.scene_x=index==1?-96*scale:0;
    if(index==3) {
        camera.offscreen=true;
        // text.anm 69..71 scale the centred 408x472 crop; 93..95 select
        // the final 384x448 playfield, shifted from X=320 to Scene X=224.
        camera.scene_scale=scale;
        camera.scene_x=224*scale-320*scale*scale;
        camera.scene_y=16*scale-(480*scale-448)*0.5f*scale;
    }
    const float cotangent = 1.0f/std::tan(0.5235987901687622f*0.5f);
    camera.view._11 = camera.view._44 = 1;
    camera.view._22 = camera.view._33 = -1;
    camera.view._41 = -(camera.viewport.X+camera.viewport.Width*0.5f);
    camera.view._42 = camera.viewport.Y+camera.viewport.Height*0.5f;
    camera.view._43 = camera.viewport.Height*0.5f*cotangent;
    camera.projection._11 = cotangent*camera.viewport.Height/camera.viewport.Width;
    camera.projection._22 = cotangent;
    camera.projection._33 = 10000.0f/9999.0f;
    camera.projection._34 = 1;
    camera.projection._43 = -camera.projection._33;
    camera.shake_x = g_camera_shake[index][0]*scale;
    camera.shake_y = g_camera_shake[index][1]*scale;
    g_anm_cameras[index]=camera;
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
    }
    g_game_surfaces_prepared=true;
}

void gfx_set_camera_shake(int camera, float x, float y) {
    g_camera_shake[camera][0] = x;
    g_camera_shake[camera][1] = y;
    g_anm_cameras[camera].shake_x=x*g_render_scale;
    g_anm_cameras[camera].shake_y=y*g_render_scale;
}

void gfx_get_camera_shake(int camera, float& x, float& y) {
    x = g_camera_shake[camera][0];
    y = g_camera_shake[camera][1];
}

void gfx_set_clear_color(D3DCOLOR color) { g_clear_color = color; }

void gfx_clear() {
    anm_flush_batch();
    g_dev->SetRenderTarget(0, g_scene_surface);
    const D3DVIEWPORT9 viewport{0, 0, DWORD(640 * g_render_scale), DWORD(480 * g_render_scale), 0, 1};
    g_dev->SetViewport(&viewport);
    g_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    g_dev->Clear(0, nullptr, D3DCLEAR_TARGET, g_clear_color, 1.0f, 0);
    gfx_select_camera(2); // 4553b0 B01 -> 455512, separately from the pre-A selection.
}

void gfx_end() {
    anm_end_batch();
    g_dev->EndScene();
    g_dev->SetRenderTarget(0, g_backbuffer);
    const D3DVIEWPORT9 viewport{0, 0, g_present.BackBufferWidth, g_present.BackBufferHeight, 0, 1};
    g_dev->SetViewport(&viewport);
    g_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    g_dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1, 0);
    int width = g_present.BackBufferWidth;
    int height = g_present.BackBufferHeight;
    if (width * 3 > height * 4) width = height * 4 / 3;
    else height = width * 3 / 4;
    const int x = (g_present.BackBufferWidth - width) / 2;
    const int y = (g_present.BackBufferHeight - height) / 2;
    const RECT rectangle{x, y, x + width, y + height};
    g_dev->StretchRect(g_scene_surface, nullptr, g_backbuffer, &rectangle, D3DTEXF_NONE);
}

bool gfx_raster_wait() {return g_raster_wait;}
bool gfx_present_interval_one() {return g_present.PresentationInterval==D3DPRESENT_INTERVAL_ONE;}
void gfx_wait_vblank() {
    D3DRASTER_STATUS raster{};
    HRESULT result=g_dev->GetRasterStatus(0,&raster);
    while(SUCCEEDED(result) && !raster.InVBlank)result=g_dev->GetRasterStatus(0,&raster);
}
void gfx_present() {
    // Recover failed Present before another logic step (472b50/dd0/fd0).
    if(FAILED(g_dev->Present(nullptr,nullptr,nullptr,nullptr))) {
        reset_device();
    }
}

void gfx_copy_scene_texture(void* handle, const RECT& rectangle, const RECT& source, bool opaque) {
    // 487580's immediate copy and 4731b0's queued copy supply distinct RECTs.
    auto* texture=static_cast<IDirect3DTexture9*>(handle);
    IDirect3DSurface9* surface;
    if(texture->GetSurfaceLevel(0,&surface)!=D3D_OK)return;
    const HRESULT copied=g_load_surface(surface,nullptr,&rectangle,g_scene_surface,nullptr,&source,2,0);
    if(copied==D3D_OK) {
        if(opaque) {
            D3DLOCKED_RECT locked;
            surface->LockRect(&locked,&rectangle,0);
            for(LONG y=0;y<rectangle.bottom-rectangle.top;++y) {
                auto* row=static_cast<uint8_t*>(locked.pBits)+y*locked.Pitch;
                for(LONG x=0;x<rectangle.right-rectangle.left;++x)row[x*4+3]=255;
            }
            surface->UnlockRect();
        } else texture->AddDirtyRect(nullptr);
    }
    surface->Release();
}

const void* gfx_sample_scene() {
    anm_flush_batch(); // 455610: commit the source before changing its RT.
    // 455610/455530 keep @R on the GPU. Copy into a second render target
    // so the distortion never reads back into a MANAGED texture each frame.
    // The port-only blit borrows actual device state without changing App caches.
    DWORD min_filter,mag_filter,address_u,address_v;
    DWORD fog,depth_write;
    g_dev->GetRenderState(D3DRS_FOGENABLE,&fog);
    g_dev->GetRenderState(D3DRS_ZWRITEENABLE,&depth_write);
    g_dev->GetSamplerState(0,D3DSAMP_MINFILTER,&min_filter);
    g_dev->GetSamplerState(0,D3DSAMP_MAGFILTER,&mag_filter);
    g_dev->GetSamplerState(0,D3DSAMP_ADDRESSU,&address_u);
    g_dev->GetSamplerState(0,D3DSAMP_ADDRESSV,&address_v);
    struct Vertex {float x,y,z,rhw,u,v;};
    const float right = 640 * g_render_scale - 0.5f, bottom = 480 * g_render_scale - 0.5f;
    const Vertex quad[]={{-0.5f,-0.5f,0,1,0,0},{right,-0.5f,0,1,1,0},
                         {-0.5f,bottom,0,1,0,1},{right,bottom,0,1,1,1}};
    g_dev->SetRenderTarget(0,g_scene_sample_surface);
    const D3DVIEWPORT9 viewport{0,0,DWORD(640*g_render_scale),DWORD(480*g_render_scale),0,1};
    g_dev->SetViewport(&viewport);
    g_dev->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);
    g_dev->SetRenderState(D3DRS_ZENABLE,FALSE);
    g_dev->SetRenderState(D3DRS_ZWRITEENABLE,FALSE);
    g_dev->SetRenderState(D3DRS_FOGENABLE,FALSE);
    g_dev->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
    g_dev->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);
    g_dev->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);
    g_dev->SetTexture(0,g_scene_texture);
    g_dev->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);
    g_dev->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);
    g_dev->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);
    g_dev->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE);
    g_dev->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_POINT);
    g_dev->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
    g_dev->SetSamplerState(0,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);
    g_dev->SetSamplerState(0,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
    g_dev->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1);
    g_dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(Vertex));
    g_dev->SetSamplerState(0,D3DSAMP_MINFILTER,min_filter);
    g_dev->SetSamplerState(0,D3DSAMP_MAGFILTER,mag_filter);
    g_dev->SetSamplerState(0,D3DSAMP_ADDRESSU,address_u);
    g_dev->SetSamplerState(0,D3DSAMP_ADDRESSV,address_v);
    g_dev->SetRenderState(D3DRS_FOGENABLE,fog);
    g_dev->SetRenderState(D3DRS_ZWRITEENABLE,depth_write);
    // 455878..455913: after the diffuse-only alpha fill, restore TSS/test,
    // invalidate only blend (+3120e08), then set the inherited separate-alpha factors.
    g_dev->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
    g_dev->SetRenderState(D3DRS_ALPHATESTENABLE,TRUE);
    g_dev->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_MODULATE);
    g_dev->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_MODULATE);
    anm_reset_blend_cache(); // 4558da: 11 is a blend sentinel, not a filter value.
    g_dev->SetRenderState(D3DRS_SRCBLENDALPHA,D3DBLEND_SRCALPHA);
    g_dev->SetRenderState(D3DRS_DESTBLENDALPHA,D3DBLEND_ONE);
    g_dev->SetRenderState(D3DRS_BLENDOPALPHA,D3DBLENDOP_ADD);
    anm_flush_batch(); // 45591f, before the render-target switch.
    g_dev->SetTexture(0,nullptr);
    g_dev->SetRenderTarget(0,g_scene_surface);
    return g_scene_sample_texture;
}

IDirect3DDevice9* gfx_device() {
    return g_dev;
}

float gfx_render_scale() { return g_render_scale; }

// 声音模块（DirectSound8 需要 HWND 调 SetCooperativeLevel/SetTimer）用。
HWND gfx_hwnd() {
    return g_hwnd;
}
