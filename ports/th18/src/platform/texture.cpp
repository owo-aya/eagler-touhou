#include <d3d9.h>
#include "platform/gfx.h"
#include "platform/texture_pixels.h"
#include "resources/anm_file.h"
#include "storage/storage.h"
#include <algorithm>
#include <cstring>

// Native-only device access for D3DX image upload.
IDirect3DDevice9* gfx_device();

namespace {
// Native DAT_004b4944 / DAT_004b4920: ANM formats and byte widths.
struct TextureFormat {
    D3DFORMAT d3d;
    uint32_t bytes;
};

const TextureFormat kFormats[8] = {
    {D3DFMT_UNKNOWN, 0},      // 0
    {D3DFMT_A8R8G8B8, 4},     // 1 BGRA8888
    {D3DFMT_UNKNOWN, 0},      // 2
    {D3DFMT_R5G6B5, 2},       // 3 RGB565
    {D3DFMT_UNKNOWN, 0},      // 4
    {D3DFMT_A4R4G4B4, 2},     // 5 ARGB4444
    {D3DFMT_UNKNOWN, 0},      // 6
    {D3DFMT_L8, 1},           // 7 GRAY8
};

void fill_transparent_rgb(IDirect3DTexture9* texture)
{
    IDirect3DSurface9* surface;
    texture->GetSurfaceLevel(0, &surface);
    D3DSURFACE_DESC description;
    surface->GetDesc(&description);
    D3DLOCKED_RECT locked;
    surface->LockRect(&locked, nullptr, 0);
    gfx_fill_transparent_rgb(locked.pBits,description.Width,description.Height,locked.Pitch,GfxPixelFormat(description.Format));
    surface->UnlockRect();
    surface->Release();
}

}

// sub_486bc0：单段贴图上传。原版走 D3DXCreateTexture + D3DXLoadSurfaceFromMemory，
// 字节流布局相同（thtx 头 +0x10 起像素数据，行跨度 = w * bpp）。
int32_t gfx_upload_anm_segment(const AnmSegment& segment, void*& texture_result)
{
    const AnmHeader* header = segment.header;
    const TextureFormat& format = kFormats[header->format];

    if (header->has_data == 0 && segment.name[0] != '@') {
        using CreateTextureImage = HRESULT(WINAPI*)(IDirect3DDevice9*, const void*, UINT,
            UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, DWORD, DWORD, D3DCOLOR,
            void*, PALETTEENTRY*, IDirect3DTexture9**);
        using LoadSurface = HRESULT(WINAPI*)(IDirect3DSurface9*, const PALETTEENTRY*,
            const RECT*, IDirect3DSurface9*, const PALETTEENTRY*, const RECT*, DWORD, D3DCOLOR);
        const HMODULE library = GetModuleHandleA("d3dx9_43.dll");
        const auto create = reinterpret_cast<CreateTextureImage>(GetProcAddress(
            library, "D3DXCreateTextureFromFileInMemoryEx"));
        const auto copy = reinterpret_cast<LoadSurface>(GetProcAddress(
            library, "D3DXLoadSurfaceFromSurface"));
        IDirect3DTexture9* source;
        const HRESULT created=create(gfx_device(), segment.external_data, static_cast<UINT>(segment.external_size), 0, 0, 0, 0, format.d3d,
            D3DPOOL_MANAGED, 1, 0xffffffffu, 0, nullptr, nullptr, &source);
        if(created!=D3D_OK) {storage_log("anm: image upload failed %s",segment.name);return -1;} // 486196 -> 486c06.
        fill_transparent_rgb(source);
        D3DSURFACE_DESC description;
        source->GetLevelDesc(0, &description);
        UINT width = header->width, height = header->height;
        const bool low_res = header->low_res_scale != 0 && gfx_render_scale() < 2.0f;
        if (low_res) {
            width = static_cast<UINT>(width * gfx_render_scale() * 0.5f);
            height = static_cast<UINT>(height * gfx_render_scale() * 0.5f);
        }
        IDirect3DTexture9* texture = source;
        if (description.Width != header->width || description.Height != header->height || low_res) {
            gfx_device()->CreateTexture(width, height, 0, 0, format.d3d,
                D3DPOOL_MANAGED, &texture, nullptr);
            IDirect3DSurface9* input;
            IDirect3DSurface9* output;
            source->GetSurfaceLevel(0, &input);
            texture->GetSurfaceLevel(0, &output);
            const LONG x = static_cast<int16_t>(header->x), y = static_cast<int16_t>(header->y);
            const RECT source_rect{x, y,
                std::min<LONG>(description.Width, x + header->width),
                std::min<LONG>(description.Height, y + header->height)};
            copy(output, nullptr, nullptr, input, nullptr, &source_rect, low_res ? 0x30004 : 1, 0);
            input->Release();
            output->Release();
            source->Release();
        }
        fill_transparent_rgb(texture);
        texture_result = texture;
        return 0;
    }

    // 4863ed–486515: scale both the allocation and the populated THTX rectangle.
    const auto* thtx = reinterpret_cast<const AnmThxHeader*>(segment.thtx);
    const float scale = gfx_render_scale();
    const bool shrink = thtx && header->low_res_scale && scale < 2.0f;
    const auto size = [=](int length) { return shrink ? int(length * scale * 0.5f) : length; };
    IDirect3DTexture9* texture = nullptr;
    const HRESULT created = gfx_device()->CreateTexture(size(header->width), size(header->height),
        1, 0, format.d3d, D3DPOOL_MANAGED, &texture, nullptr);
    if (header->has_data && FAILED(created)) {
        storage_log("anm: texture upload failed %s", segment.name);
        return -1;
    }
    if (thtx) {
        using LoadSurfaceMemory = HRESULT(WINAPI*)(IDirect3DSurface9*, const PALETTEENTRY*,
            const RECT*, const void*, D3DFORMAT, UINT, const PALETTEENTRY*, const RECT*, DWORD, D3DCOLOR);
        static const auto load = reinterpret_cast<LoadSurfaceMemory>(GetProcAddress(
            GetModuleHandleA("d3dx9_43.dll"), "D3DXLoadSurfaceFromMemory"));
        const RECT source{0, 0, thtx->width, thtx->height};
        const RECT destination{0, 0, size(thtx->width), size(thtx->height)};
        const auto& source_format = kFormats[thtx->format];
        IDirect3DSurface9* surface;
        texture->GetSurfaceLevel(0, &surface);
        load(surface, nullptr, &destination, thtx->data, source_format.d3d,
             thtx->width * source_format.bytes, nullptr, &source, shrink ? 0x30004 : 1, 0);
        surface->Release();
    }
    texture_result = texture;
    return 0;
}

void gfx_load_texture_image(void* handle, const void* data, size_t size)
{
    using LoadSurfaceImage = HRESULT(WINAPI*)(IDirect3DSurface9*, const PALETTEENTRY*, const RECT*,
                                      const void*, UINT, const RECT*, DWORD, D3DCOLOR, void*);
    static const auto load = reinterpret_cast<LoadSurfaceImage>(GetProcAddress(
        GetModuleHandleA("d3dx9_43.dll"), "D3DXLoadSurfaceFromFileInMemory"));
    auto* texture = static_cast<IDirect3DTexture9*>(handle);
    IDirect3DSurface9* surface;
    texture->GetSurfaceLevel(0, &surface);
    load(surface, nullptr, nullptr, data, static_cast<UINT>(size), nullptr, 1, 0, nullptr);
    surface->Release();
    fill_transparent_rgb(texture);
}

void gfx_texture_size(const void* handle,uint32_t& width,uint32_t& height) {
    D3DSURFACE_DESC description;
    static_cast<IDirect3DTexture9*>(const_cast<void*>(handle))->GetLevelDesc(0,&description);
    width=description.Width;height=description.Height;
}
