#pragma once

#include "stream.hpp"

#include <mpv/client.h>
#include <mpv/stream_cb.h>

#include <atomic>
#include <exception>
#include <optional>
#include <string>
#include <vector>

namespace tormpv {

// One registered protocol per player. The session must outlive this object, and
// mpv_terminate_destroy must finish all callbacks before the bridge is destroyed.
class Bridge {
  public:
    Bridge(libtorrent::session& session, libtorrent::torrent_handle handle,
           const libtorrent::torrent_info& info, std::optional<int> index,
           Diagnostics* diagnostics = nullptr);
    int load(mpv_handle* player);
    void check_error() const;
    const Video* active_video() const { return active_.load(); }
    int waiting_piece() const { return waiting_.load(); }
    void set_bitrate(double bits_per_second) { bitrate_ = bits_per_second; }

  private:
    struct Track {
        std::string uri;
        Video video;
    };

    static int open(void* data, char* uri, mpv_stream_cb_info* info) noexcept;
    static std::int64_t read(void* data, char* out, std::uint64_t length) noexcept;
    void close() noexcept;
    void record_error() noexcept;

    Diagnostics* diagnostics_;
    libtorrent::session& session_;
    libtorrent::torrent_handle handle_;
    std::vector<Track> tracks_;
    // mpv can cancel concurrently with close. The flag belongs to the protocol
    // registration, not the stream that close is allowed to destroy.
    std::atomic<bool> cancelled_ = false;
    std::optional<Stream> stream_;
    // Tracks are immutable once registered, even when a callback closes the stream.
    std::atomic<const Video*> active_ = nullptr;
    std::atomic<int> waiting_ = -1;
    std::exception_ptr error_;
    std::atomic<bool> failed_ = false;
    std::atomic<double> bitrate_ = 0;
};

} // namespace tormpv
