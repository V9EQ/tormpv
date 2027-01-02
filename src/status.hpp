#pragma once

#include "torrent.hpp"

#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_status.hpp>

#include <atomic>
#include <string>

namespace tormpv {

// One alert consumer: the metadata loop hands off to the active stream.
// The player only reads counters; never retain alerts or private tracker URLs.
class Diagnostics {
  public:
    void record(const libtorrent::alert& alert);
    std::string summary() const;

  private:
    std::atomic<unsigned> tracker_errors_{}, tracker_warnings_{}, metadata_errors_{},
        hash_failures_{}, listen_failures_{}, performance_warnings_{}, dropped_{};
    std::atomic<bool> bootstrapped_{};
};

void check_storage(const libtorrent::torrent_status& status);
std::string download_progress(const libtorrent::torrent_info& info, const Video& video,
                              const libtorrent::torrent_status& status);
std::string playback_stats(const libtorrent::torrent_status& status, double buffer);
std::string buffering_reason(const libtorrent::torrent_handle& handle,
                             const libtorrent::torrent_status& status, int piece);

} // namespace tormpv
