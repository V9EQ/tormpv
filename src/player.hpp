#pragma once

#include "network.hpp"

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_info.hpp>
#include <mpv/client.h>

#include <atomic>
#include <memory>
#include <optional>
#include <string>

namespace tormpv {

struct Options {
    std::string source;
    std::optional<int> file;
    bool list = false;
    bool headless = false;
    bool resume = true;
    std::string cache_dir{};
    NetworkOptions network{};
};

// Written from signal handlers; never lock or call libmpv from a handler.
static_assert(std::atomic<int>::is_always_lock_free);
inline std::atomic<int> interrupted = 0;
using Player = std::unique_ptr<mpv_handle, decltype(&mpv_terminate_destroy)>;
Player create_player(const Options& options, bool torrent);
void list_videos(const libtorrent::torrent_info& info);
// Hand the next source back to the owner of the session, never to the media demuxer.
struct TorrentDrop {
    std::string source;
    libtorrent::add_torrent_params params;
};
std::optional<TorrentDrop> play(const Options& options, libtorrent::session* session = nullptr,
                                const libtorrent::torrent_handle& handle = {});

} // namespace tormpv
