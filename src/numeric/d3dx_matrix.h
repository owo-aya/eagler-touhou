#pragma once
#include "platform/gfx_types.h"

namespace th18math {
void matrix_multiply(GfxMatrix& out, const GfxMatrix& a, const GfxMatrix& b);
void matrix_rotation(GfxMatrix& out, unsigned axis, float angle);
void matrix_perspective(GfxMatrix& out, float fov, float aspect, float zn, float zf);
}
