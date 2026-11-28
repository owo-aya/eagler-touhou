#pragma once

#include <cstdint>
#include <cstdlib>
#include <ctime>

// 49b739 -> 49b4aa reads both timestamp words and applies the CRT timezone and DST.
inline std::tm record_local_time(int64_t date) {
    std::tm local;
#ifdef _WIN32
    if (_localtime64_s(&local, &date) != 0) std::abort();
#else
    const auto seconds = static_cast<std::time_t>(date);
    if (localtime_r(&seconds, &local) == nullptr) std::abort();
#endif
    return local;
}
