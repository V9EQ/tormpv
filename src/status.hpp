#pragma once

#include "torrent.hpp"

#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_status.hpp>

#include <string>

namespace tormpv {

void check_storage(const libtorrent::torrent_status& status);
std::string download_progress(const libtorrent::torrent_info& info, const Video& video,
                              const libtorrent::torrent_status& status);
std::string playback_stats(const libtorrent::torrent_status& status, double buffer);
std::string buffering_reason(const libtorrent::torrent_handle& handle,
                             const libtorrent::torrent_status& status, int piece);

} // namespace tormpv
