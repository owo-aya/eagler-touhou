#include "numeric/d3dx_camera.h"
#include "numeric/d3dx_matrix.h"
#include <windows.h>

// The D3D9 backend already loads this DLL for image and surface transfers.
namespace th18math {
namespace {
template<class Function>
Function d3dx_export(const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(GetModuleHandleW(L"d3dx9_43.dll"), name));
}
}

void matrix_multiply(GfxMatrix& out, const GfxMatrix& a, const GfxMatrix& b) {
    using Multiply = GfxMatrix*(WINAPI*)(GfxMatrix*, const GfxMatrix*, const GfxMatrix*);
    static const auto multiply = d3dx_export<Multiply>("D3DXMatrixMultiply");
    multiply(&out, &a, &b);
}

void matrix_rotation(GfxMatrix& out, unsigned axis, float angle) {
    using Rotate = GfxMatrix*(WINAPI*)(GfxMatrix*, float);
    static const Rotate rotations[] = {d3dx_export<Rotate>("D3DXMatrixRotationX"),
        d3dx_export<Rotate>("D3DXMatrixRotationY"), d3dx_export<Rotate>("D3DXMatrixRotationZ")};
    rotations[axis](&out, angle);
}

void matrix_perspective(GfxMatrix& out, float fov, float aspect, float zn, float zf) {
    using Perspective = GfxMatrix*(WINAPI*)(GfxMatrix*, float, float, float, float);
    static const auto perspective = d3dx_export<Perspective>("D3DXMatrixPerspectiveFovLH");
    perspective(&out, fov, aspect, zn, zf);
}

void vec3_normalize(float* out, const float* in) {
    using Normalize = float*(WINAPI*)(float*, const float*);
    static const auto normalize = d3dx_export<Normalize>("D3DXVec3Normalize");
    normalize(out, in);
}

void matrix_look_at(GfxMatrix& out, const float* eye, const float* at, const float* up) {
    using LookAt = GfxMatrix*(WINAPI*)(GfxMatrix*, const float*, const float*, const float*);
    static const auto look_at = d3dx_export<LookAt>("D3DXMatrixLookAtLH");
    look_at(&out, eye, at, up);
}

void vec3_project(float* out, const float* in, const GfxViewport& vp,
                  const GfxMatrix& projection, const GfxMatrix& view, const GfxMatrix& world) {
    using Project = float*(WINAPI*)(float*, const float*, const GfxViewport*,
                                    const GfxMatrix*, const GfxMatrix*, const GfxMatrix*);
    static const auto project = d3dx_export<Project>("D3DXVec3Project");
    project(out, in, &vp, &projection, &view, &world);
}

void vec3_project_array(void* out, uint32_t out_stride, const void* in, uint32_t in_stride,
                        const GfxViewport& vp, const GfxMatrix& projection,
                        const GfxMatrix& view, const GfxMatrix& world, uint32_t count) {
    using ProjectArray = void*(WINAPI*)(void*, uint32_t, const void*, uint32_t, const GfxViewport*,
                                        const GfxMatrix*, const GfxMatrix*, const GfxMatrix*, uint32_t);
    static const auto project = d3dx_export<ProjectArray>("D3DXVec3ProjectArray");
    project(out, out_stride, in, in_stride, &vp, &projection, &view, &world, count);
}
}
