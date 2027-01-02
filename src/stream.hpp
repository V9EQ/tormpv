#pragma once

#include "torrent.hpp"

#include <boost/shared_array.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/torrent_handle.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <span>

namespace tormpv {

class Diagnostics;

// One reader per session. An external cancellation flag must outlive the stream.
// Only cancel() and set_bitrate() may run concurrently with read().
class Stream {
  public:
    Stream(libtorrent::session& session, libtorrent::torrent_handle handle, const Video& video,
           Diagnostics* diagnostics = nullptr, std::atomic<bool>* cancellation = nullptr);
    std::int64_t size() const { return size_; }
    std::int64_t seek(std::int64_t offset);
    std::int64_t read(std::span<char> out, std::atomic<int>* waiting = nullptr);
    void cancel() { cancelled_ = true; }
    void release_window();
    void set_bitrate(double bits_per_second);

  private:
    void schedule(int first);
    bool load_piece(int index);

    Diagnostics* diagnostics_;
    libtorrent::session& session_;
    libtorrent::torrent_handle handle_;
    std::shared_ptr<const libtorrent::torrent_info> info_;
    libtorrent::file_index_t file_;
    std::int64_t size_;
    int last_;
    std::int64_t position_ = 0;
    int window_begin_ = 0;
    int window_end_ = 0;
    std::atomic<bool> local_cancelled_ = false;
    std::atomic<bool>& cancelled_;
    std::atomic<std::int64_t> bytes_per_second_ = 1024 * 1024;
    int current_ = -1;
    boost::shared_array<char> data_;
    int data_size_ = 0;
};

} // namespace tormpv
