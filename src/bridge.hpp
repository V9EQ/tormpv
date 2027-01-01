#pragma once

#include "stream.hpp"

#include <mpv/client.h>
#include <mpv/stream_cb.h>

#include <atomic>
#include <optional>
#include <string>
#include <vector>

namespace tormpv {

// One registered protocol per player. The session must outlive this object, and
// mpv_terminate_destroy must finish all callbacks before the bridge is destroyed.
class Bridge {
  public:
    Bridge(libtorrent::session& session, libtorrent::torrent_handle handle,
           const libtorrent::torrent_info& info, std::optional<int> index);
    int load(mpv_handle* player);
    bool failed() const { return failed_; }
    void set_bitrate(double bits_per_second) { bitrate_ = bits_per_second; }

  private:
    struct Track {
        std::string uri;
        Video video;
    };

    static int open(void* data, char* uri, mpv_stream_cb_info* info) noexcept;
    static std::int64_t read(void* data, char* out, std::uint64_t length) noexcept;
    void close() noexcept;

    libtorrent::session& session_;
    libtorrent::torrent_handle handle_;
    std::vector<Track> tracks_;
    std::optional<Stream> stream_;
    std::atomic_flag active_;
    std::atomic<bool> failed_ = false;
    std::atomic<double> bitrate_ = 0;
};

} // namespace tormpv
