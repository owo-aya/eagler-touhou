#pragma once
#include <cstdint>

// TH18's x86 and wasm32 numeric targets both use little-endian storage.
#define BX_LITTLE_ENDIAN 1
#define BX_CPP_INLINE inline
#define BX_CONST64(value) UINT64_C(value)
#if defined(__wasm__)
#define BX_HAVE_INT128 1
#define BX_HAVE___BUILTIN_CLZ 1
#else
#define BX_HAVE_INT128 0
#define BX_HAVE___BUILTIN_CLZ 0
#endif
#define SOFTFLOAT_FAST_DIV64TO32
using Bit16u = uint16_t;
using Bit16s = int16_t;
using Bit32u = uint32_t;
using Bit32s = int32_t;
using Bit64u = uint64_t;
using Bit64s = int64_t;
