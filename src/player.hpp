#pragma once

#include <libtorrent/session.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_info.hpp>

#include <atomic>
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

// Written from signal handlers; never lock or call libmpv from a handler.
static_assert(std::atomic<int>::is_always_lock_free);
inline std::atomic<int> interrupted = 0;
std::filesystem::path app_path(const char* variable, const char* fallback);
void list_videos(const libtorrent::torrent_info& info);
void play(const Options& options, libtorrent::session* session = nullptr,
          const libtorrent::torrent_handle& handle = {});

} // namespace tormpv
