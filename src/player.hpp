#pragma once

#include <libtorrent/session.hpp>
#include <libtorrent/torrent_handle.hpp>

#include <csignal>
#include <filesystem>
#include <optional>
#include <string>

namespace tormpv {

struct Options {
    std::string source;
    std::optional<int> file;
    bool list = false;
    bool headless = false;
};

inline volatile std::sig_atomic_t interrupted = 0;
std::filesystem::path app_path(const char* variable, const char* fallback);
void list_videos(const libtorrent::torrent_info& info);
void play(const Options& options, libtorrent::session* session = nullptr,
          libtorrent::torrent_handle handle = {});

} // namespace tormpv
