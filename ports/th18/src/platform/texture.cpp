#include "platform/gfx.h"
#include "resources/anm_file.h"
#include "storage/storage.h"
#include <algorithm>
#include <cstring>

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
    // 4858e0: only alpha-bearing neighbours contribute, in-place, left/right/up/down.
    if (description.Format == D3DFMT_A8R8G8B8 || description.Format == D3DFMT_UNKNOWN)
    for (UINT y = 0; y < description.Height; ++y) {
        auto* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(locked.pBits) + y * locked.Pitch);
        for (UINT x = 0; x < description.Width; ++x) {
            if (row[x] >> 24) continue;
            uint32_t red = 0, green = 0, blue = 0, count = 0;
            const auto accumulate = [&](uint32_t color) {
                if (color >> 24) {
                    red += (color >> 16) & 255;
                    green += (color >> 8) & 255;
                    blue += color & 255;
                    ++count;
                }
            };
            if (x != 0) accumulate(row[x - 1]);
            if (x + 1 < description.Width) accumulate(row[x + 1]);
            if (y != 0) accumulate(*reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(row + x) - locked.Pitch));
            if (y + 1 < description.Height) accumulate(*reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(row + x) + locked.Pitch));
            if (count > 1) { red /= count; green /= count; blue /= count; }
            row[x] = (red << 16) | (green << 8) | blue;
        }
    }
    if (description.Format == D3DFMT_A1R5G5B5 || description.Format == D3DFMT_A4R4G4B4 ||
        description.Format == D3DFMT_A8R3G3B2) {
        const uint32_t alpha_mask = description.Format == D3DFMT_A1R5G5B5 ? 0x8000 :
            description.Format == D3DFMT_A4R4G4B4 ? 0xf000 : 0xff00;
        const int red_shift = description.Format == D3DFMT_A1R5G5B5 ? 10 :
            description.Format == D3DFMT_A4R4G4B4 ? 8 : 5;
        const int green_shift = description.Format == D3DFMT_A1R5G5B5 ? 5 :
            description.Format == D3DFMT_A4R4G4B4 ? 4 : 2;
        const uint32_t channel_mask = description.Format == D3DFMT_A1R5G5B5 ? 31 :
            description.Format == D3DFMT_A4R4G4B4 ? 15 : 7;
        const uint32_t blue_mask = description.Format == D3DFMT_A8R3G3B2 ? 3 : channel_mask;
        for (UINT y = 0; y < description.Height; ++y) {
            auto* row = reinterpret_cast<uint16_t*>(static_cast<uint8_t*>(locked.pBits) + y * locked.Pitch);
            for (UINT x = 0; x < description.Width; ++x) {
                if (row[x] & alpha_mask) continue;
                uint32_t red = 0, green = 0, blue = 0, count = 0;
                const auto accumulate = [&](uint16_t color) {
                    if (color & alpha_mask) {
                        red += (color >> red_shift) & channel_mask;
                        green += (color >> green_shift) & channel_mask;
                        blue += color & blue_mask;
                        ++count;
                    }
                };
                if (x != 0) accumulate(row[x - 1]);
                if (x + 1 < description.Width) accumulate(row[x + 1]);
                if (y != 0) accumulate(*reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(row + x) - locked.Pitch));
                if (y + 1 < description.Height) accumulate(*reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(row + x) + locked.Pitch));
                if (count > 1) { red /= count; green /= count; blue /= count; }
                row[x] = static_cast<uint16_t>((row[x] & alpha_mask) |
                    (red << red_shift) | (green << green_shift) | blue);
            }
        }
    }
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

    IDirect3DTexture9* texture = nullptr;
    const HRESULT created=gfx_device()->CreateTexture(header->width, header->height, 1, 0, format.d3d,
                                D3DPOOL_MANAGED, &texture, nullptr);
    // 48648e propagates THTX creation failure; the @ empty-texture branch
    // at 486cc5 does not inspect HRESULT.
    if(header->has_data!=0 && created!=D3D_OK) {storage_log("anm: texture upload failed %s",segment.name);return -1;}

    const AnmThxHeader* thx = reinterpret_cast<const AnmThxHeader*>(segment.thtx);
    D3DLOCKED_RECT locked;
    texture->LockRect(0, &locked, nullptr, 0);
    // THTX 的 width/height 可以小于段声明尺寸（ascii.anm 的 512x288 数据放进 512x512 贴图），
    // 只拷 THTX 覆盖的行，剩余行清零。
    const uint32_t row_bytes = thx != nullptr ? thx->width * format.bytes : 0;
    const uint8_t* src = thx != nullptr ? thx->data : nullptr;
    for (uint32_t y = 0; y < header->height; ++y) {
        uint8_t* dst = static_cast<uint8_t*>(locked.pBits) + static_cast<size_t>(y) * locked.Pitch;
        if (thx != nullptr && y < thx->height) {
            std::memcpy(dst, src + static_cast<size_t>(y) * row_bytes, row_bytes);
        } else {
            std::memset(dst, 0, static_cast<size_t>(header->width) * format.bytes);
        }
    }
    texture->UnlockRect(0);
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
