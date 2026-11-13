#pragma once
#include "platform/gfx_types.h"
#include <cstdint>

// 4858e0: propagate only RGB from neighbours with nonzero alpha.
void gfx_fill_transparent_rgb(void* pixels,uint32_t width,uint32_t height,int pitch,GfxPixelFormat format);
