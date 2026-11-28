#include "numeric/d3dx_camera.h"
#include "numeric/d3dx_matrix.h"
#include "core/x87.h"

#if defined(__wasm__)
#include "bochs/softfloat3e/include/softfloat.h"
#else
#include <xmmintrin.h>
#endif

#include <array>
#include <bit>
#include <cmath>
#include <cstring>

namespace th18math {
namespace {

using Vec3 = std::array<float, 3>;

float reciprocal_seed(float value) {
#if !defined(__wasm__)
    return _mm_cvtss_f32(_mm_rcp_ss(_mm_set_ss(value)));
#else
    const uint32_t bits = std::bit_cast<uint32_t>(value);
    const uint32_t sign = bits & 0x80000000u;
    const uint32_t abs = bits & 0x7fffffffu;
    const int exponent = int(abs >> 23);
    if (exponent == 0) return std::bit_cast<float>(sign | 0x7f800000u);
    if (abs > 0x7f800000u) return std::bit_cast<float>(bits | 0x00400000u);
    if (exponent >= 253) return std::bit_cast<float>(sign);

    // Intel RCP uses the midpoint of each 11-bit mantissa bucket and
    // rounds the normalized estimate to 12 fraction bits.
    const uint32_t bucket = (abs & 0x7fffffu) >> 12;
    const uint32_t mantissa = uint32_t(33554432.0 / (4097 + 2 * bucket) + 0.5) - 4096;
    return std::bit_cast<float>(sign | (uint32_t(253 - exponent) << 23) | (mantissa << 11));
#endif
}

float reciprocal_sqrt_seed(float value) {
#if !defined(__wasm__)
    return _mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss(value)));
#else
    const uint32_t bits = std::bit_cast<uint32_t>(value);
    const int exponent = int(bits >> 23);
    if (exponent == 255) return 0;

    // Intel RSQRT uses 10 mantissa bits and the parity of the exponent.
    const uint32_t bucket = (bits & 0x7fffffu) >> 13;
    const double midpoint = double(2049 + 2 * bucket) / 2048.0;
    const double parity = (exponent & 1) == 0 ? 2.0 : 1.0;
    const uint32_t mantissa = uint32_t(8192.0 / std::sqrt(midpoint * parity) + 0.5) - 4096;
    return std::bit_cast<float>((uint32_t(189 - (exponent - 1) / 2) << 23) | (mantissa << 11));
#endif
}

// LookAt and the viewport setup use x87 even when the DLL dispatches
// normalization and matrix transforms to SSE. Keep its store boundaries.
#if defined(__wasm__)
class X87 {
public:
    X87() {
        const uint16_t control = x87_control();
        const uint8_t precision[] = {32, 80, 64, 80};
        status = {uint8_t((control >> 10) & 3), uint8_t(control & 0x3f),
                  0, false, false, precision[(control >> 8) & 3], 0};
    }

    using Value = floatx80;
    Value load(float value) { return f32_to_extF80(std::bit_cast<uint32_t>(value), &status); }
    Value integer(int32_t value) {
        if (value == 0) return {0, 0};
        const uint32_t magnitude = value < 0 ? 0u - uint32_t(value) : uint32_t(value);
        const int leading = std::countl_zero(magnitude);
        const auto sign_exp = uint16_t((value < 0 ? 0x8000u : 0) | (0x401e - leading));
        return {uint64_t(magnitude) << (32 + leading), sign_exp};
    }
    float store(Value value) { return std::bit_cast<float>(extF80_to_f32(value, &status)); }
    Value add(Value a, Value b) { return extF80_add(a, b, &status); }
    Value sub(Value a, Value b) { return extF80_sub(a, b, &status); }
    Value mul(Value a, Value b) { return extF80_mul(a, b, &status); }

private:
    softfloat_status_t status;
};
#else
struct X87 {
#if defined(_MSC_VER)
    struct Value { unsigned char bytes[10]; };

    Value load(float input) {
        Value result;
        __asm {
            fld input
            fstp tbyte ptr result
        }
        return result;
    }
    Value integer(int32_t input) {
        Value result;
        __asm {
            fild input
            fstp tbyte ptr result
        }
        return result;
    }
    float store(Value input) {
        float result;
        __asm {
            fld tbyte ptr input
            fstp result
        }
        return result;
    }
#define TH18_X87_BINARY(name, instruction) \
    Value name(Value a, Value b) { \
        Value result; \
        __asm { fld tbyte ptr a } \
        __asm { fld tbyte ptr b } \
        __asm { instruction st(1), st(0) } \
        __asm { fstp tbyte ptr result } \
        return result; \
    }
    TH18_X87_BINARY(add, faddp)
    TH18_X87_BINARY(sub, fsubp)
    TH18_X87_BINARY(mul, fmulp)
#undef TH18_X87_BINARY
#else
    using Value = long double;
    Value load(float value) { return value; }
    Value integer(int32_t value) { return value; }
    float store(Value value) { return float(value); }
    Value add(Value a, Value b) { return a + b; }
    Value sub(Value a, Value b) { return a - b; }
    Value mul(Value a, Value b) { return a * b; }
#endif
};
#endif

Vec3 cross(X87& fpu, const float* a, const float* b) {
    Vec3 result;
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        const auto first = fpu.mul(fpu.load(a[j]), fpu.load(b[k]));
        const auto second = fpu.mul(fpu.load(a[k]), fpu.load(b[j]));
        result[i] = fpu.store(fpu.sub(first, second));
    }
    return result;
}

float dot(X87& fpu, const Vec3& a, const float* b) {
    const auto x = fpu.mul(fpu.load(a[0]), fpu.load(b[0]));
    const auto y = fpu.mul(fpu.load(a[1]), fpu.load(b[1]));
    const auto z = fpu.mul(fpu.load(a[2]), fpu.load(b[2]));
    return fpu.store(fpu.add(fpu.add(x, y), z));
}

GfxMatrix world_view_projection(const GfxMatrix& projection, const GfxMatrix& view,
                                const GfxMatrix& world) {
    GfxMatrix world_view, result;
    matrix_multiply(world_view, world, view);
    matrix_multiply(result, world_view, projection);
    return result;
}

using MatrixColumns = std::array<std::array<float, 4>, 4>;

MatrixColumns columns(const GfxMatrix& m) {
    return {{{m._11, m._21, m._31, m._41},
             {m._12, m._22, m._32, m._42},
             {m._13, m._23, m._33, m._43},
             {m._14, m._24, m._34, m._44}}};
}

template<bool grouped>
Vec3 transform_coord(const Vec3& in, const MatrixColumns& m) {
    std::array<float, 4> result;
    for (int col = 0; col < 4; ++col) {
        const float xy = in[0] * m[col][0] + in[1] * m[col][1];
        const float z = in[2] * m[col][2];
        if constexpr (grouped) result[col] = xy + (z + m[col][3]);
        else result[col] = (xy + z) + m[col][3];
    }
    const float seed = reciprocal_seed(result[3]);
    const float reciprocal = (seed + seed) - (seed * result[3]) * seed;
    return {result[0] * reciprocal, result[1] * reciprocal, result[2] * reciprocal};
}

X87::Value viewport_value(X87& fpu, uint32_t value) {
    const auto signed_value = fpu.integer(std::bit_cast<int32_t>(value));
    return value <= 0x7fffffffu ? signed_value : fpu.add(signed_value, fpu.load(0x1p32f));
}

}

void vec3_normalize(float* out, const float* in) {
    const float x = in[0], y = in[1], z = in[2];
    const float squared = (x * x + y * y) + z * z;
    Vec3 result{};
    if (squared >= 0x1p-46f) {
        const float seed = reciprocal_sqrt_seed(squared);
        const float reciprocal = (3.0f - (seed * squared) * seed) * (seed * 0.5f);
        result = {x * reciprocal, y * reciprocal, z * reciprocal};
    }
    std::memcpy(out, result.data(), sizeof(result));
}

void matrix_look_at(GfxMatrix& out, const float* eye, const float* at, const float* up) {
    X87 fpu;
    Vec3 z;
    for (int i = 0; i < 3; ++i)
        z[i] = fpu.store(fpu.sub(fpu.load(at[i]), fpu.load(eye[i])));
    vec3_normalize(z.data(), z.data());
    Vec3 x = cross(fpu, up, z.data());
    vec3_normalize(x.data(), x.data());
    const Vec3 y = cross(fpu, z.data(), x.data());
    out = {x[0], y[0], z[0], 0,
           x[1], y[1], z[1], 0,
           x[2], y[2], z[2], 0,
           -dot(fpu, x, eye), -dot(fpu, y, eye), -dot(fpu, z, eye), 1};
}

void vec3_project(float* out, const float* in, const GfxViewport& viewport,
                  const GfxMatrix& projection, const GfxMatrix& view, const GfxMatrix& world) {
    const auto m = columns(world_view_projection(projection, view, world));
    const auto ndc = transform_coord<true>({in[0], in[1], in[2]}, m);
    X87 fpu;
    const auto one = fpu.load(1.0f);
    const auto half = fpu.load(0.5f);
    const auto x = fpu.mul(fpu.mul(fpu.add(fpu.load(ndc[0]), one), half),
                           viewport_value(fpu, viewport.Width));
    const auto y = fpu.mul(fpu.mul(fpu.sub(one, fpu.load(ndc[1])), half),
                           viewport_value(fpu, viewport.Height));
    const auto min_z = fpu.load(viewport.MinZ);
    const auto depth = fpu.sub(fpu.load(viewport.MaxZ), min_z);
    out[0] = fpu.store(fpu.add(x, viewport_value(fpu, viewport.X)));
    out[1] = fpu.store(fpu.add(y, viewport_value(fpu, viewport.Y)));
    out[2] = fpu.store(fpu.add(fpu.mul(depth, fpu.load(ndc[2])), min_z));
}

void vec3_project_array(void* out, uint32_t out_stride, const void* in, uint32_t in_stride,
                        const GfxViewport& viewport, const GfxMatrix& projection,
                        const GfxMatrix& view, const GfxMatrix& world, uint32_t count) {
    X87 fpu;
    const auto half = fpu.load(0.5f);
    const auto half_width = fpu.mul(viewport_value(fpu, viewport.Width), half);
    // Height is stored and reloaded before scaling. Width stays in a register.
    const auto height = fpu.load(fpu.store(viewport_value(fpu, viewport.Height)));
    const auto half_height = fpu.mul(height, half);
    const GfxMatrix screen{
        fpu.store(half_width), 0, 0, 0,
        0, fpu.store(fpu.mul(height, fpu.load(-0.5f))), 0, 0,
        0, 0, fpu.store(fpu.sub(fpu.load(viewport.MaxZ), fpu.load(viewport.MinZ))), 0,
        fpu.store(fpu.add(half_width, viewport_value(fpu, viewport.X))),
        fpu.store(fpu.add(half_height, viewport_value(fpu, viewport.Y))), viewport.MinZ, 1,
    };
    const auto wvp = world_view_projection(projection, view, world);
    GfxMatrix screen_transform;
    matrix_multiply(screen_transform, wvp, screen);
    const auto m = columns(screen_transform);

    const auto* source = static_cast<const unsigned char*>(in);
    auto* target = static_cast<unsigned char*>(out);
    if (count > 10) {
        // The four-wide DLL loop gathers the full block before any stores.
        for (; count >= 4; count -= 4) {
            Vec3 block[4];
            for (uint32_t i = 0; i < 4; ++i) {
                Vec3 point;
                std::memcpy(point.data(), source + i * in_stride, sizeof(point));
                block[i] = transform_coord<false>(point, m);
            }
            for (uint32_t i = 0; i < 4; i += 2) {
                std::memcpy(target + i * out_stride, block[i].data(), 2 * sizeof(float));
                std::memcpy(target + (i + 1) * out_stride, block[i + 1].data(), 2 * sizeof(float));
                std::memcpy(target + i * out_stride + 2 * sizeof(float), &block[i][2], sizeof(float));
                std::memcpy(target + (i + 1) * out_stride + 2 * sizeof(float), &block[i + 1][2], sizeof(float));
            }
            source += 4 * in_stride;
            target += 4 * out_stride;
        }
    }
    for (; count > 0; --count) {
        Vec3 point;
        std::memcpy(point.data(), source, sizeof(point));
        const auto result = transform_coord<true>(point, m);
        std::memcpy(target, result.data(), sizeof(result));
        source += in_stride;
        target += out_stride;
    }
}

}
