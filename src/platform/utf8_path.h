#pragma once
#include <filesystem>
#include <string>
#include <string_view>

// SDL supplies UTF-8 bytes on every host. char8_t selects the UTF-8 path
// constructor on Windows independently of the current ANSI code page.
inline std::filesystem::path path_from_utf8(std::string_view bytes) {
    return std::filesystem::path(std::u8string(bytes.begin(), bytes.end()));
}
