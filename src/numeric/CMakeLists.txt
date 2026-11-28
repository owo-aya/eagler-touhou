cmake_minimum_required(VERSION 3.24)
project(th18_numeric LANGUAGES CXX)

add_library(th18_x87 STATIC x87.cpp crt_trig.cpp)
target_compile_features(th18_x87 PUBLIC cxx_std_20)
if(TH18_PLATFORM STREQUAL "sdl" OR EMSCRIPTEN OR PROJECT_IS_TOP_LEVEL)
    target_sources(th18_x87 PRIVATE d3dx_matrix.cpp d3dx_camera.cpp)
endif()
target_include_directories(th18_x87 PUBLIC ..)
if(MSVC)
    target_compile_options(th18_x87 PRIVATE /fp:strict)
else()
    target_compile_options(th18_x87 PRIVATE -ffp-contract=off)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(th18_x87 PRIVATE -msse2 -mfpmath=sse)
    endif()
endif()

if(EMSCRIPTEN)
    target_sources(th18_x87 PRIVATE
        bochs/softfloat3e/extF80_div.cc
        bochs/fpu/f128_67.cc
        bochs/fpu/fsincos.cc
        bochs/softfloat3e/8086-SSE/s_commonNaNToExtF80UI.cc
        bochs/softfloat3e/8086-SSE/s_commonNaNToF128UI.cc
        bochs/softfloat3e/8086-SSE/s_commonNaNToF32UI.cc
        bochs/softfloat3e/8086-SSE/s_propagateNaNExtF80UI.cc
        bochs/softfloat3e/8086-SSE/s_propagateNaNF128UI.cc
        bochs/softfloat3e/extF80_mul.cc
        bochs/softfloat3e/extF80_rem.cc
        bochs/softfloat3e/extF80_to_f64.cc
        bochs/softfloat3e/s_roundPackToF64.cc
        bochs/softfloat3e/8086-SSE/s_commonNaNToF64UI.cc
        bochs/softfloat3e/extF80_addsub.cc
        bochs/softfloat3e/s_addMagsExtF80.cc
        bochs/softfloat3e/s_subMagsExtF80.cc
        bochs/softfloat3e/s_normRoundPackToExtF80.cc
        bochs/softfloat3e/s_shortShiftRightJam64Extra.cc
        bochs/softfloat3e/extF80_to_f128.cc
        bochs/softfloat3e/extF80_to_f32.cc
        bochs/softfloat3e/f128_addsub.cc
        bochs/softfloat3e/f128_mul.cc
        bochs/softfloat3e/f128_mul_by_extF80.cc
        bochs/softfloat3e/f128_round.cc
        bochs/softfloat3e/f128_to_extF80.cc
        bochs/softfloat3e/f32_to_extF80.cc
        bochs/softfloat3e/s_add128.cc
        bochs/softfloat3e/s_addMagsF128.cc
        bochs/softfloat3e/s_countLeadingZeros32.cc
        bochs/softfloat3e/s_countLeadingZeros64.cc
        bochs/softfloat3e/s_countLeadingZeros8.cc
        bochs/softfloat3e/s_eq128.cc
        bochs/softfloat3e/s_le128.cc
        bochs/softfloat3e/s_lt128.cc
        bochs/softfloat3e/s_mul128By32.cc
        bochs/softfloat3e/s_mul128To256M.cc
        bochs/softfloat3e/s_mul64To128.cc
        bochs/softfloat3e/s_normRoundPackToF128.cc
        bochs/softfloat3e/s_normSubnormalExtF80Sig.cc
        bochs/softfloat3e/s_normSubnormalF128Sig.cc
        bochs/softfloat3e/s_normSubnormalF32Sig.cc
        bochs/softfloat3e/s_packToExtF80.cc
        bochs/softfloat3e/s_roundPackToExtF80.cc
        bochs/softfloat3e/s_roundPackToF128.cc
        bochs/softfloat3e/s_roundPackToF32.cc
        bochs/softfloat3e/s_shiftRightJam128.cc
        bochs/softfloat3e/s_shiftRightJam128Extra.cc
        bochs/softfloat3e/s_shiftRightJam32.cc
        bochs/softfloat3e/s_shiftRightJam64.cc
        bochs/softfloat3e/s_shiftRightJam64Extra.cc
        bochs/softfloat3e/s_shortShiftLeft128.cc
        bochs/softfloat3e/s_shortShiftRight128.cc
        bochs/softfloat3e/s_shortShiftRightJam128Extra.cc
        bochs/softfloat3e/s_shortShiftRightJam64.cc
        bochs/softfloat3e/s_sub128.cc
        bochs/softfloat3e/s_subMagsF128.cc
    )
    target_include_directories(th18_x87 PRIVATE bochs bochs/softfloat3e/include)
endif()
