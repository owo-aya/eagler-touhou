#pragma once

#include "platform/gfx_types.h"

namespace th18math {

void vec3_normalize(float* out, const float* in);
void matrix_look_at(GfxMatrix& out, const float* eye, const float* at, const float* up);
void vec3_project(float* out, const float* in, const GfxViewport& viewport,
                  const GfxMatrix& projection, const GfxMatrix& view, const GfxMatrix& world);
void vec3_project_array(void* out, uint32_t out_stride, const void* in, uint32_t in_stride,
                        const GfxViewport& viewport, const GfxMatrix& projection,
                        const GfxMatrix& view, const GfxMatrix& world, uint32_t count);

}
