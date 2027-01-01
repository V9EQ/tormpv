#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace tormpv {

enum class Directory : std::uint8_t { Config, State, Cache };
std::filesystem::path app_path(Directory directory);

// libmpv and libtorrent always take UTF-8, including on Windows.
std::filesystem::path native_path(std::string_view utf8);
std::string utf8_path(const std::filesystem::path& path);

} // namespace tormpv
