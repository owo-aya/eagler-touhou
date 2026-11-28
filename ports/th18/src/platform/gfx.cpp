#include <d3d9.h>
#include <cmath>
#include <cstring>

#include "platform/gfx.h"
#include "presentation/anm.h"
#include "platform/app.h"
#include "stage/stage.h"
#include "stage/background.h"
#include "storage/storage.h"
#include "dev/compare.h"
#include "core/app.h"

static IDirect3D9* g_d3d = nullptr;
static IDirect3DDevice9* g_dev = nullptr;
static HWND g_hwnd = nullptr;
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
void gfx_set_render_state(GfxRenderState state,uint32_t value) {g_dev->SetRenderState(D3DRENDERSTATETYPE(state),value);}
void gfx_get_render_state(GfxRenderState state,uint32_t* value) {
    DWORD result;g_dev->GetRenderState(D3DRENDERSTATETYPE(state),&result);*value=result;
}
void gfx_set_texture_stage(GfxTextureStage state,uint32_t value) {g_dev->SetTextureStageState(0,D3DTEXTURESTAGESTATETYPE(state),value);}
void gfx_set_sampler_state(GfxSamplerState state,uint32_t value) {g_dev->SetSamplerState(0,D3DSAMPLERSTATETYPE(state),value);}
void gfx_get_sampler_state(GfxSamplerState state,uint32_t* value) {
    DWORD result;g_dev->GetSamplerState(0,D3DSAMPLERSTATETYPE(state),&result);*value=result;
}
void gfx_set_transform(GfxTransform state,const GfxMatrix* value) {
    D3DMATRIX matrix;std::memcpy(&matrix,value,sizeof(matrix));g_dev->SetTransform(D3DTRANSFORMSTATETYPE(state),&matrix);
}
void gfx_get_transform(GfxTransform state,GfxMatrix* value) {
    D3DMATRIX matrix;g_dev->GetTransform(D3DTRANSFORMSTATETYPE(state),&matrix);std::memcpy(value,&matrix,sizeof(matrix));
}
void gfx_set_viewport(const GfxViewport* value) {
    const D3DVIEWPORT9 viewport{value->X,value->Y,value->Width,value->Height,value->MinZ,value->MaxZ};
    g_dev->SetViewport(&viewport);
}
void gfx_get_viewport(GfxViewport* value) {
    D3DVIEWPORT9 viewport;g_dev->GetViewport(&viewport);
    *value={viewport.X,viewport.Y,viewport.Width,viewport.Height,viewport.MinZ,viewport.MaxZ};
}
void gfx_set_scissor(const GfxRect* value) {
    const RECT rectangle{value->left,value->top,value->right,value->bottom};g_dev->SetScissorRect(&rectangle);
}
void gfx_set_vertex_format(uint32_t format) {g_dev->SetFVF(format);}
void gfx_set_texture(const void* texture) {g_dev->SetTexture(0,static_cast<IDirect3DTexture9*>(const_cast<void*>(texture)));}
void gfx_draw_vertices(GfxPrimitive type,uint32_t count,const void* vertices,uint32_t stride) {g_dev->DrawPrimitiveUP(D3DPRIMITIVETYPE(type),count,vertices,stride);}
void gfx_clear_surface(uint32_t flags,uint32_t color,float depth) {g_dev->Clear(0,nullptr,flags,color,depth,0);}
void* gfx_create_depth_surface(uint32_t width,uint32_t height) {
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

void gfx_clear_texture(void* texture) {
    auto* t=static_cast<IDirect3DTexture9*>(texture);
    D3DSURFACE_DESC desc;
    D3DLOCKED_RECT lock;
    t->GetLevelDesc(0,&desc);
    t->LockRect(0,&lock,nullptr,0);
    std::memset(lock.pBits,0,size_t(lock.Pitch)*desc.Height);
    t->UnlockRect(0);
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

static void create_scene_surface() {
    // 4734e0/454b20: rasterize at the selected internal resolution before
    // any larger window/borderless presentation. Pixel rounding happens here.
    g_render_scale = platform_display_scale();
    const UINT width = UINT(640 * g_render_scale), height = UINT(480 * g_render_scale);
    g_dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &g_backbuffer);
    g_dev->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, static_cast<D3DFORMAT>(kGfxSceneColorFormat),
                        D3DPOOL_DEFAULT, &g_scene_texture, nullptr);
    g_scene_texture->GetSurfaceLevel(0, &g_scene_surface);
    g_dev->CreateTexture(width,height,1,D3DUSAGE_RENDERTARGET,static_cast<D3DFORMAT>(kGfxSceneColorFormat),
                        D3DPOOL_DEFAULT,&g_scene_sample_texture,nullptr);
    g_scene_sample_texture->GetSurfaceLevel(0,&g_scene_sample_surface);
    gfx_create_camera_state();
}

static void release_scene_surface() {
    // 456180 / Reset release the native +1ac surface before preparation.
    gfx_release_camera_state();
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

int32_t gfx_read_scene(uint32_t* pixels, uint32_t& width, uint32_t& height) {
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

bool gfx_init(void* native_window) {
    const HWND hwnd=static_cast<HWND>(native_window);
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
    const int refresh=compare_display_refresh(GetDeviceCaps(dc,VREFRESH));
    ReleaseDC(hwnd,dc);
    const auto& cfg=storage_config();
    D3DDISPLAYMODE adapter_mode{};
    g_d3d->GetAdapterDisplayMode(D3DADAPTER_DEFAULT,&adapter_mode);
    // 473e69 and 473d36 each clear the native raster bit on a non-60Hz result.
    g_raster_wait=cfg.data[0x48]==0 && cfg.data[0x4d]==2 &&
                  compare_display_refresh(adapter_mode.RefreshRate)==60 && refresh==60;
    // 473fea always enters 473b20: its final parameters select ONE at 60Hz.
    pp.PresentationInterval=compare_enabled() || cfg.data[0x4d]==3 || refresh!=60 ?
        D3DPRESENT_INTERVAL_IMMEDIATE:D3DPRESENT_INTERVAL_ONE;
    g_present = pp;

    HRESULT hr = g_d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
        D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &g_dev);
    if (SUCCEEDED(hr)) {
        // 原ccfa0是跨Present保留的场景surface，458480暂停底图从这里取图。
        create_scene_surface();
        gfx_initialize_anm_state(); // 473df0 -> 47409e -> 4740d0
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
    gfx_initialize_anm_state(); // 471d68 / 472d61 / 472f9c / 473169
    g_reset_pending = false;
    return true;
}

void gfx_set_display_mode(bool fullscreen, int width, int height) {
    // 473b20 selects the final interval on startup and subsequent mode changes.
    HDC dc=GetDC(g_hwnd);
    const int refresh=compare_display_refresh(GetDeviceCaps(dc,VREFRESH));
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
    gfx_begin_anm_frame();
    return true;
}

void gfx_set_clear_color(uint32_t color) { g_clear_color = color; }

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

void gfx_copy_scene_texture(void* handle, const GfxRect& destination, const GfxRect& input, bool opaque) {
    const RECT rectangle{destination.left,destination.top,destination.right,destination.bottom};
    const RECT source{input.left,input.top,input.right,input.bottom};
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
void* gfx_native_window() {
    return g_hwnd;
}
