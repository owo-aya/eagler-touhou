#pragma once
#include <cstdint>

// 429bc0/452c90: FSINCOS, multiply each extended result, then store float XY.
void x87_polar(float angle, float radius, float* x, float* y);
inline void x87_polar(float angle, float radius, float* destination) {
    x87_polar(angle, radius, destination, destination + 1);
}
// 43a1e0: FSINCOS, then each extended result scales by its own axis before the float store.
void x87_polar_axes(float angle, float x_scale, float y_scale, float* x, float* y);
// ANM geometry stores both FSINCOS results directly, without an FMUL.
void x87_sincos(float angle, float* cosine, float* sine);
// Explicit x87 store boundaries used by shot jitter and random bullet turns.
void x87_multiply(float value, float scale, float* result);
void x87_multiply_add(float value, float scale, float addend, float* result);

#if defined(__wasm__)
// Starts at MSVC's 0x027f; the renderer mirrors D3D device creation with
// x87_set_control(0x007f). Game FINIT entries then restore 0x037f.
void x87_reset();
uint16_t x87_control();
void x87_set_control(uint16_t control);
#else

// Native x86 FINIT: wait, reset the control/status/tag words and empty the
// x87 stack. SSE arithmetic keeps its independent MXCSR environment.
inline void x87_reset() {
#if defined(_MSC_VER)
    __asm { fwait }
    __asm { fninit }
#else
    __asm__ volatile("finit" ::: "memory", "st", "st(1)", "st(2)", "st(3)",
                     "st(4)", "st(5)", "st(6)", "st(7)");
#endif
}

inline uint16_t x87_control() {
    uint16_t control;
#if defined(_MSC_VER)
    __asm { fnstcw control }
#else
    __asm__ volatile("fnstcw %0" : "=m"(control));
#endif
    return control;
}

inline void x87_set_control(uint16_t control) {
#if defined(_MSC_VER)
    __asm { fldcw control }
#else
    __asm__ volatile("fldcw %0" : : "m"(control));
#endif
}
#endif
