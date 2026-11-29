#include "core/rng.h"
#include "core/x87.h"
#ifdef _WIN32
#include "dev/compare.h"
#include <intrin.h>
#include <windows.h>
#include <timeapi.h>
#elif defined(__EMSCRIPTEN__)
#include <emscripten/html5.h>
#else
#include <chrono>
#endif

static Rng g_rng;
static Rng g_card_rng;

Rng& rng() {
    return g_rng;
}

Rng& card_rng() {
    return g_card_rng;
}

void rng_reset(uint16_t seed) {
    g_card_rng.state = seed;
    g_card_rng.pad = 0;
    g_card_rng.counter = 0;
    g_rng = g_card_rng;
}

void rng_seed_from_clock() {
#ifdef _WIN32
    const auto milliseconds = timeGetTime();
#elif defined(__EMSCRIPTEN__)
    // A page-relative timer restarts on each launch. Use integral wall-clock milliseconds.
    const auto milliseconds = static_cast<uint64_t>(emscripten_date_now());
#else
    const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
#endif
    // 453640 writes only the state words, preserving the counts from startup.
    g_card_rng.state = static_cast<uint16_t>(milliseconds);
    g_rng.state = g_card_rng.state;
}

uint32_t rng_next() {
    return rng_next(g_rng);
}

uint32_t rng_next(Rng& random) {
#ifdef _WIN32
    if (&random == &g_rng)
        compare_visual_rng(8, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(_ReturnAddress())), 32);
#endif
    uint32_t s = random.state;
    uint32_t a = ((s ^ 0x9630u) + 0x9aadu) & 0xffffu;
    uint32_t b = ((((a >> 14) + a * 4) ^ 0x9630u) + 0x9aadu) & 0xffffu;
    random.state = (uint16_t)(((b >> 14) + b * 4) & 0xffffu);
    random.counter += 2;
    return (a << 16) | b;
}

uint16_t rng_next16() {
#ifdef _WIN32
    compare_visual_rng(8, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(_ReturnAddress())), 16);
#endif
    const uint32_t value=((uint32_t(g_rng.state)^0x9630u)+0x9aadu)&0xffffu;
    g_rng.state=uint16_t(((value>>14)+value*4)&0xffffu);++g_rng.counter;
    // 40271a returns the rotated state; 402740 returns unrotated halves instead.
    return g_rng.state;
}

float rng_float01() {
    return rng_float01(g_rng);
}

float rng_float01(Rng& random) {
    // 4027d4/4027d5: wait for pending x87 work, then reset its full state.
    x87_reset();
    return (float)rng_next(random) * 2.3283064e-10f;  // 2^-32
}

float rng_float_pm1() {
    return rng_float_pm1(g_rng);
}

float rng_float_pm1(Rng& random) {
    // 402814/402815; integer RNG entries leave the FPU state unchanged.
    x87_reset();
    return (float)rng_next(random) * 4.6566129e-10f - 1.0f;  // 2^-31 - 1
}

float rng_float_angle() {
    // 402850: round the unsigned draw to float before division/subtraction.
    x87_reset();
    return (float)rng_next() / 683565248.0f - 3.1415927410125732f;
}
