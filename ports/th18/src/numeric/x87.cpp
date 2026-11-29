#include "core/x87.h"

#if defined(__wasm__)
#include <bit>
#include "bochs/fpu/fpu_trans.h"

namespace {
// MSVC's initial double precision, before device creation or a game FINIT.
thread_local uint16_t control_word = 0x027f;
thread_local softfloat_status_t status = {0, 0x3f, 0, false, false, 64, 0};

struct SinCosEntry {
    uint32_t angle_bits;
    uint16_t control;
    int16_t incoming_flags, outgoing_flags;
    bool valid, out_of_range;
    floatx80 sine, cosine;
};

// Sprite corners, rotation matrices and polar motion repeatedly request the
// same FSINCOS. Keep the extended results: callers multiply before storing to
// float. FINIT and FLDCW can change the status between otherwise equal angles.
const SinCosEntry& sincos_result(float angle) {
    static thread_local SinCosEntry entries[16384]{};
    const uint32_t bits = std::bit_cast<uint32_t>(angle);
    const uint32_t key = bits ^ (bits >> 16) ^ control_word ^ (uint32_t(status.softfloat_exceptionFlags) << 12);
    auto& entry = entries[(key * 0x9e3779b1u) >> 18];
    if (entry.valid && entry.angle_bits == bits && entry.control == control_word &&
        entry.incoming_flags == status.softfloat_exceptionFlags) {
        status.softfloat_exceptionFlags = entry.outgoing_flags;
        return entry;
    }
    entry.angle_bits = bits;
    entry.control = control_word;
    entry.incoming_flags = status.softfloat_exceptionFlags;
    const auto input = f32_to_extF80(bits, &status);
    entry.out_of_range = fsincos(input, &entry.sine, &entry.cosine, status) != 0;
    if (entry.out_of_range) entry.cosine = input; // FSINCOS leaves ST0 unchanged.
    entry.outgoing_flags = status.softfloat_exceptionFlags;
    entry.valid = true;
    return entry;
}

floatx80 multiply_memory_float(floatx80 value, uint32_t memory) {
    if ((memory & 0x7fffffffU) > 0x7f800000U) {
        // FMUL m32 chooses between the original NaNs before quieting them.
        // FLD-style conversion here would prematurely quiet a signaling operand.
        const floatx80 operand = {
            0x8000000000000000ULL | (uint64_t(memory & 0x007fffffU) << 40),
            uint16_t(0x7fffU | ((memory >> 16) & 0x8000U))
        };
        return extF80_mul(value, operand, &status);
    }
    if ((value.signExp & 0x7fffU) == 0x7fffU && (value.signif << 1) != 0)
        return softfloat_propagateNaNExtF80UI(value.signExp, value.signif, 0, 0, &status);
    return extF80_mul(value, f32_to_extF80(memory, &status), &status);
}

floatx80 add_memory_float(floatx80 value, uint32_t memory) {
    if ((memory & 0x7fffffffU) > 0x7f800000U) {
        // FADD m32 uses the same pre-conversion NaN selection as FMUL m32.
        const floatx80 operand = {
            0x8000000000000000ULL | (uint64_t(memory & 0x007fffffU) << 40),
            uint16_t(0x7fffU | ((memory >> 16) & 0x8000U))
        };
        return extF80_add(value, operand, &status);
    }
    if ((value.signExp & 0x7fffU) == 0x7fffU && (value.signif << 1) != 0)
        return softfloat_propagateNaNExtF80UI(value.signExp, value.signif, 0, 0, &status);
    return extF80_add(value, f32_to_extF80(memory, &status), &status);
}
}

uint16_t x87_control() { return control_word; }

void x87_set_control(uint16_t control) {
    control_word = control;
    const uint8_t precision[] = {32, 80, 64, 80};
    status.extF80_roundingPrecision = precision[(control >> 8) & 3];
    status.softfloat_roundingMode = (control >> 10) & 3;
    status.softfloat_exceptionMasks = control & 0x3f;
}

void x87_reset() {
    x87_set_control(0x037f);
    status.softfloat_exceptionFlags = 0;
}

void x87_multiply(float value, float scale, float* result) {
    const auto input = f32_to_extF80(std::bit_cast<uint32_t>(value), &status);
    *result = std::bit_cast<float>(extF80_to_f32(
        multiply_memory_float(input, std::bit_cast<uint32_t>(scale)), &status));
}

void x87_multiply_add(float value, float scale, float addend, float* result) {
    const auto input = f32_to_extF80(std::bit_cast<uint32_t>(value), &status);
    const auto product = multiply_memory_float(input, std::bit_cast<uint32_t>(scale));
    *result = std::bit_cast<float>(extF80_to_f32(
        add_memory_float(product, std::bit_cast<uint32_t>(addend)), &status));
}

void x87_sincos(float angle, float* cosine, float* sine) {
    const auto& pair = sincos_result(angle);
    *cosine = std::bit_cast<float>(extF80_to_f32(pair.cosine, &status));
    if (pair.out_of_range) {
        softfloat_raiseFlags(&status, softfloat_flag_invalid);
        *sine = std::bit_cast<float>(0xffc00000U);
    } else {
        *sine = std::bit_cast<float>(extF80_to_f32(pair.sine, &status));
    }
}

void x87_polar_axes(float angle, float x_scale, float y_scale, float* x, float* y) {
    const auto& pair = sincos_result(angle);
    *x = std::bit_cast<float>(extF80_to_f32(
        multiply_memory_float(pair.cosine, std::bit_cast<uint32_t>(x_scale)), &status));
    if (pair.out_of_range) {
        // An empty ST0 produces indefinite regardless of the memory operand.
        softfloat_raiseFlags(&status, softfloat_flag_invalid);
        *y = std::bit_cast<float>(0xffc00000U);
    } else {
        *y = std::bit_cast<float>(extF80_to_f32(
            multiply_memory_float(pair.sine, std::bit_cast<uint32_t>(y_scale)), &status));
    }
}

void x87_polar(float angle, float radius, float* x, float* y) {
    x87_polar_axes(angle, radius, radius, x, y);
}
#else
void x87_multiply(float value, float scale, float* result) {
#if defined(_MSC_VER)
    __asm {
        fld value
        fmul scale
        mov eax, result
        fstp dword ptr [eax]
    }
#else
    __asm__ volatile("flds %1; fmuls %2; fstps %0"
        : "=m"(*result) : "m"(value), "m"(scale) : "st");
#endif
}

void x87_multiply_add(float value, float scale, float addend, float* result) {
#if defined(_MSC_VER)
    __asm {
        fld value
        fmul scale
        fadd addend
        mov eax, result
        fstp dword ptr [eax]
    }
#else
    __asm__ volatile("flds %1; fmuls %2; fadds %3; fstps %0"
        : "=m"(*result) : "m"(value), "m"(scale), "m"(addend) : "st");
#endif
}

void x87_sincos(float angle, float* cosine, float* sine) {
#if defined(_MSC_VER)
    __asm {
        fld angle
        fsincos
        mov eax, cosine
        fstp dword ptr [eax]
        mov eax, sine
        fstp dword ptr [eax]
    }
#else
    __asm__ volatile("flds %2; fsincos; fstps %0; fstps %1"
        : "=m"(*cosine), "=m"(*sine) : "m"(angle) : "st", "st(1)");
#endif
}

void x87_polar_axes(float angle, float x_scale, float y_scale, float* x, float* y) {
#if defined(_MSC_VER)
    __asm {
        fld angle
        fsincos
        fmul x_scale
        mov eax, x
        fstp dword ptr [eax]
        fmul y_scale
        mov eax, y
        fstp dword ptr [eax]
    }
#else
    __asm__ volatile("flds %2; fsincos; fmuls %3; fstps %0; fmuls %4; fstps %1"
        : "=m"(*x), "=m"(*y)
        : "m"(angle), "m"(x_scale), "m"(y_scale) : "st", "st(1)");
#endif
}

void x87_polar(float angle, float radius, float* x, float* y) {
    x87_polar_axes(angle, radius, radius, x, y);
}
#endif
