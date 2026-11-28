#pragma once

#include <cstdint>
#include <cstdlib>
#include <ctime>

// 49b739 is _gmtime32: UTC from the low 32 bits of the 64-bit replay date.
// It returns null for a negative value, and every caller dereferences at once.
inline std::tm replay_gmtime32(int64_t date) {
    const auto value = static_cast<long>(static_cast<int32_t>(static_cast<uint32_t>(date)));
    if (value < 0) std::abort();

    std::tm utc;
#ifdef _WIN32
    if (_gmtime32_s(&utc, &value) != 0) std::abort();
#else
    const auto seconds = static_cast<std::time_t>(value);
    if (gmtime_r(&seconds, &utc) == nullptr) std::abort();
#endif
    return utc;
}
