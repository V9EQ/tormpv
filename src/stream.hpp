#pragma once

#include "torrent.hpp"

#include <boost/shared_array.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/torrent_handle.hpp>

#include <atomic>
#include <cstdint>
#include <span>

namespace tormpv {

// One reader per session. Only cancel() and set_bitrate() may run concurrently with read().
class Stream {
  public:
    Stream(libtorrent::session& session, libtorrent::torrent_handle handle, Video video);
    std::int64_t size() const { return video_.size; }
    std::int64_t seek(std::int64_t offset);
    std::int64_t read(std::span<char> out);
    void cancel() { cancelled_ = true; }
    void release_window();
    void set_bitrate(std::int64_t bits_per_second);

  private:
    void schedule(int first);
    bool load_piece(int index);

    libtorrent::session& session_;
    libtorrent::torrent_handle handle_;
    Video video_;
    int piece_size_;
    int last_;
    std::int64_t position_ = 0;
    int window_begin_ = 0;
    int window_end_ = 0;
    std::atomic<bool> cancelled_ = false;
    std::atomic<std::int64_t> bytes_per_second_ = 1024 * 1024;
    int current_ = -1;
    boost::shared_array<char> data_;
    int data_size_ = 0;
};

} // namespace tormpv
