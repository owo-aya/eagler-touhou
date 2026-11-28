#include "platform/texture_pixels.h"

void gfx_fill_transparent_rgb(void* pixels,uint32_t width,uint32_t height,int pitch,GfxPixelFormat format) {
    // 4858e0: only alpha-bearing neighbours contribute, in-place, left/right/up/down.
    if (format == GfxArgb8888 || format == GfxUnknownFormat)
    for (uint32_t y = 0; y < height; ++y) {
        auto* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(pixels) + y * pitch);
        for (uint32_t x = 0; x < width; ++x) {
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
            if (x + 1 < width) accumulate(row[x + 1]);
            if (y != 0) accumulate(*reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(row + x) - pitch));
            if (y + 1 < height) accumulate(*reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(row + x) + pitch));
            if (count > 1) { red /= count; green /= count; blue /= count; }
            row[x] = (red << 16) | (green << 8) | blue;
        }
    }
    if (format == GfxArgb1555 || format == GfxArgb4444 ||
        format == GfxArgb8332) {
        const uint32_t alpha_mask = format == GfxArgb1555 ? 0x8000 :
            format == GfxArgb4444 ? 0xf000 : 0xff00;
        const int red_shift = format == GfxArgb1555 ? 10 :
            format == GfxArgb4444 ? 8 : 5;
        const int green_shift = format == GfxArgb1555 ? 5 :
            format == GfxArgb4444 ? 4 : 2;
        const uint32_t channel_mask = format == GfxArgb1555 ? 31 :
            format == GfxArgb4444 ? 15 : 7;
        const uint32_t blue_mask = format == GfxArgb8332 ? 3 : channel_mask;
        for (uint32_t y = 0; y < height; ++y) {
            auto* row = reinterpret_cast<uint16_t*>(static_cast<uint8_t*>(pixels) + y * pitch);
            for (uint32_t x = 0; x < width; ++x) {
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
                if (x + 1 < width) accumulate(row[x + 1]);
                if (y != 0) accumulate(*reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(row + x) - pitch));
                if (y + 1 < height) accumulate(*reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(row + x) + pitch));
                if (count > 1) { red /= count; green /= count; blue /= count; }
                row[x] = static_cast<uint16_t>((row[x] & alpha_mask) |
                    (red << red_shift) | (green << green_shift) | blue);
            }
        }
    }
}
