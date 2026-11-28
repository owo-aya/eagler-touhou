#include "d3dx_matrix.h"

#include <array>
#include <bit>

#include "core/x87.h"

#if defined(__wasm__)
#include "bochs/softfloat3e/include/softfloat.h"
#endif

namespace th18math {
namespace {
#if defined(__wasm__)
softfloat_status_t matrix_status() {
    const uint16_t control = x87_control();
    const uint8_t precision[] = {32, 80, 64, 80};
    return {uint8_t((control >> 10) & 3), uint8_t(control & 0x3f), 0, false, false,
            precision[(control >> 8) & 3], 0};
}

float matrix_divide(float numerator, float denominator) {
    auto status = matrix_status();
    const auto a = f32_to_extF80(std::bit_cast<uint32_t>(numerator), &status);
    const auto b = f32_to_extF80(std::bit_cast<uint32_t>(denominator), &status);
    return std::bit_cast<float>(extF80_to_f32(extF80_div(a, b, &status), &status));
}

float matrix_depth(float zn, float zf) {
    auto status = matrix_status();
    const auto near = f32_to_extF80(std::bit_cast<uint32_t>(zn), &status);
    const auto far = f32_to_extF80(std::bit_cast<uint32_t>(zf), &status);
    const auto delta = extF80_sub(far, near, &status);
    return std::bit_cast<float>(extF80_to_f32(extF80_div(far, delta, &status), &status));
}
#else
float matrix_divide(float numerator, float denominator) {
    float result;
#if defined(_MSC_VER)
    __asm {
        fld numerator
        fdiv denominator
        fstp result
    }
#else
    __asm__ volatile("flds %1; fdivs %2; fstps %0"
        : "=m"(result) : "m"(numerator), "m"(denominator) : "st");
#endif
    return result;
}

float matrix_depth(float zn, float zf) {
    float result;
#if defined(_MSC_VER)
    __asm {
        fld zf
        fld zn
        fsubr zf
        fdivp st(1), st(0)
        fstp result
    }
#else
    __asm__ volatile("flds %2; flds %1; fsubrs %2; fdivrp; fstps %0"
        : "=m"(result) : "m"(zn), "m"(zf) : "st", "st(1)");
#endif
    return result;
}
#endif
}

void matrix_multiply(GfxMatrix& out, const GfxMatrix& a, const GfxMatrix& b) {
    using MatrixRows = std::array<std::array<float, 4>, 4>;
    const auto left = std::bit_cast<MatrixRows>(a);
    const auto right = std::bit_cast<MatrixRows>(b);
    MatrixRows result;
    // D3DX's SSE routine groups the outer rows in pairs. Each operation
    // rounds to float, and all input rows are read before writing the output.
    for (unsigned row = 0; row < 4; ++row) {
        for (unsigned column = 0; column < 4; ++column) {
            const float p0 = left[row][0] * right[0][column];
            const float p1 = left[row][1] * right[1][column];
            const float p2 = left[row][2] * right[2][column];
            const float p3 = left[row][3] * right[3][column];
            result[row][column] = row == 0 || row == 3
                ? (p0 + p1) + (p2 + p3)
                : ((p0 + p1) + p2) + p3;
        }
    }
    out = std::bit_cast<GfxMatrix>(result);
}

void matrix_rotation(GfxMatrix& out, unsigned axis, float angle) {
    float cosine, sine;
    x87_sincos(angle, &cosine, &sine);
    switch (axis) {
    case 0:
        out = {1, 0, 0, 0, 0, cosine, sine, 0, 0, -sine, cosine, 0, 0, 0, 0, 1};
        break;
    case 1:
        out = {cosine, 0, -sine, 0, 0, 1, 0, 0, sine, 0, cosine, 0, 0, 0, 0, 1};
        break;
    case 2:
        out = {cosine, sine, 0, 0, -sine, cosine, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        break;
    }
}

void matrix_perspective(GfxMatrix& out, float fov, float aspect, float zn, float zf) {
    float half_fov;
    x87_multiply(fov, 0.5f, &half_fov);
    float cosine, sine;
    x87_sincos(half_fov, &cosine, &sine);
    const float height = matrix_divide(cosine, sine);
    const float width = matrix_divide(height, aspect);
    const float depth = matrix_depth(zn, zf);
    float depth_offset;
    x87_multiply(-depth, zn, &depth_offset);
    out = {width, 0, 0, 0, 0, height, 0, 0, 0, 0, depth, 1, 0, 0, depth_offset, 0};
}
}
