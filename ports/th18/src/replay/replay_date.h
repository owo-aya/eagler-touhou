#pragma once

#include <cstdint>
#include <cstdlib>
#include <ctime>

inline std::tm replay_local_time(int64_t timestamp) {
    // 49b739 returns null outside this range, and both replay callers
    // immediately dereference its result.
    constexpr int64_t last_local_time = 0x793582affLL;
    if (timestamp < 0 || timestamp > last_local_time) std::abort();

    std::tm local;
#ifdef _WIN32
    if (_localtime64_s(&local, &timestamp) != 0) std::abort();
#else
    const auto date = static_cast<std::time_t>(timestamp);
    if (localtime_r(&date, &local) == nullptr) std::abort();
#endif
    return local;
}
