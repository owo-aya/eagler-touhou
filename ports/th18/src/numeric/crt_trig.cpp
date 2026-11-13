#include "crt_trig.h"
#include <bit>
#include <cstdint>
#include "core/x87.h"

#if defined(__wasm__)
#include "bochs/fpu/fpu_trans.h"
#else
#include <emmintrin.h>
#endif

namespace {
#include "crt_trig_table.h"
constexpr double number(uint64_t bits) { return std::bit_cast<double>(bits); }

float stored_float(double value) {
#if defined(__wasm__)
    return static_cast<float>(value);
#else
    // The x86 C++ return ABI uses ST(0); preserve the wrappers' CVTSD2SS.
    return _mm_cvtss_f32(_mm_cvtsd_ss(_mm_setzero_ps(), _mm_set_sd(value)));
#endif
}

// 4a9d28/4a9ee8: the two SSE kernels differ only by a 16-entry phase shift.
// Keep the original binary64 operation order, including the reduction tail.
void small_trig(double angle, int phase, double& output) {
    double n = angle * number(0x40245f306dc9c883ULL);
    n = n + number(0x4338000000000000ULL);
    n = n - number(0x4338000000000000ULL);
    const auto* table = trig_table[(static_cast<int32_t>(n) + phase) & 63];
    const double t0 = number(table[0]), t1 = number(table[1]);
    const double t2 = number(table[2]), t3 = number(table[3]);
    const double high = n * number(0x3fb921fb54400000ULL);
    const double low = n * number(0x3d90b4611a600000ULL);
    double tail = n * number(0x3b63198a2e037073ULL);
    const double q = angle - high;
    const double r = q - low;
    double p7 = number(0x3ec71de3a556c734ULL) * q;
    double p6 = number(0x3efa01a01a01a01aULL) * q;
    p7 = p7 * r;
    p6 = p6 * r;
    const double square = r * r;
    double reduction_error = q - r;
    reduction_error = reduction_error - low;
    tail = tail - reduction_error;
    const double cosine = t0 + t3;
    double correction_scale = t1 * r;
    correction_scale = correction_scale - cosine;
    double sine_factor = cosine * r;
    sine_factor = sine_factor * square;
    const double cosine_factor = t1 * square;
    double p3 = number(0x3f81111111111111ULL) * square;
    double p2 = number(0x3fa5555555555555ULL) * square;
    const double fourth = square * square;
    p7 = p7 + number(0xbf2a01a01a01a01aULL);
    p6 = p6 + number(0xbf56c16c16c16c17ULL);
    p3 = p3 + number(0xbfc5555555555555ULL);
    p2 = p2 + number(0xbfe0000000000000ULL);
    p7 = p7 * fourth;
    p6 = p6 * fourth;
    const double sine_low = t3 * r;
    const double cosine_high = t0 * r;
    const double sum_low = sine_low + t1;
    const double sum = cosine_high + sum_low;
    p3 = p3 + p7;
    p2 = p2 + p6;
    double error_low = t1 - sum_low;
    error_low = error_low + sine_low;
    double error_high = sum_low - sum;
    error_high = error_high + cosine_high;
    double correction = tail * correction_scale;
    correction = correction + t2;
    correction = correction + error_low;
    correction = correction + error_high;
    p3 = p3 * sine_factor;
    p2 = p2 * cosine_factor;
    correction = correction + p3;
    correction = correction + p2;
    // An output store also keeps MSVC from using x87 for the final ADD.
    output = sum + correction;
}

float large_trig(float angle, bool cosine) {
    // 4aaa97/4aab87 temporarily use CW 027f. The 80-bit divisor at 4b2a8a
    // is 2*pi*2^61, bringing FPREM1's remainder into the FSIN/FCOS range.
#if defined(__wasm__)
    softfloat_status_t status = {0, 0x3f, 0, false, false, 64, 0};
    auto value = f32_to_extF80(std::bit_cast<uint32_t>(angle), &status);
    if ((value.signExp & 0x7fffU) >= 0x403eU) {
        const floatx80 divisor = {0xc90fdaa22168c235ULL, 0x403e};
        value = extF80_rem(value, divisor, &status);
    }
    if (cosine) fcos(value, status);
    else fsin(value, status);
    // 4a760e restores the caller's CW before the wrapper's FSTP double.
    status.softfloat_roundingMode = (x87_control() >> 10) & 3;
    const double stored = std::bit_cast<double>(extF80_to_f64(value, &status));
#else
    const double input = static_cast<double>(angle);
    const uint16_t saved_control = x87_control(), nearest_control = 0x027f;
    const uint8_t divisor[10] = {0x35,0xc2,0x68,0x21,0xa2,0xda,0x0f,0xc9,0x3e,0x40};
    double stored;
#if defined(_MSC_VER)
    __asm {
        fld input
        fldcw nearest_control
        cmp byte ptr cosine, 0
        je first_sine
        fcos
        jmp check_range
    first_sine:
        fsin
    check_range:
        fnstsw ax
        test ah, 4
        jz store_result
        fld tbyte ptr divisor
        fxch st(1)
    reduce_angle:
        fprem1
        fnstsw ax
        test ah, 4
        jnz reduce_angle
        fstp st(1)
        cmp byte ptr cosine, 0
        je reduced_sine
        fcos
        jmp store_result
    reduced_sine:
        fsin
    store_result:
        fldcw saved_control
        fstp stored
    }
#else
    __asm__ volatile(
        "fldl %1; fldcw %2; cmpb $0,%5; je 1f; fcos; jmp 2f;"
        "1: fsin; 2: fnstsw %%ax; testb $4,%%ah; jz 5f;"
        "fldt %4; fxch %%st(1); 3: fprem1; fnstsw %%ax; testb $4,%%ah; jnz 3b;"
        "fstp %%st(1); cmpb $0,%5; je 4f; fcos; jmp 5f; 4: fsin;"
        "5: fldcw %3; fstpl %0"
        : "=m"(stored)
        : "m"(input), "m"(nearest_control), "m"(saved_control), "m"(divisor), "m"(cosine)
        : "ax", "cc", "st", "st(1)");
#endif
#endif
    return stored_float(stored); // 404dff/404e1f CVTSD2SS, governed by MXCSR.
}

float trig(float angle, bool cosine) {
    const uint32_t bits = std::bit_cast<uint32_t>(angle);
    const uint32_t magnitude = bits & 0x7fffffffU;
    if (magnitude == 0) return cosine ? 1.0f : angle;
    if (magnitude > 0x7f800000U) return std::bit_cast<float>(bits | 0x00400000U);
    if (magnitude == 0x7f800000U) return std::bit_cast<float>(0xffc00000U);
#if !defined(__wasm__)
    uint32_t mxcsr;
#if defined(_MSC_VER)
    __asm { stmxcsr mxcsr }
#else
    __asm__ volatile("stmxcsr %0" : "=m"(mxcsr));
#endif
    if ((mxcsr & 0x7f80U) != 0x1f80U || (x87_control() & 0x7fU) != 0x7fU)
        return large_trig(angle, cosine);
#endif
    // For binary32 inputs, the SSE high-word interval ends just below 90112.
    if (magnitude < 0x47b00000U) {
        double value;
        small_trig(static_cast<double>(angle), cosine ? 16 : 0, value);
        return stored_float(value);
    }
    return large_trig(angle, cosine);
}
}

float crt_sin(float angle) { return trig(angle, false); }
float crt_cos(float angle) { return trig(angle, true); }
