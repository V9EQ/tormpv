#include "stream.hpp"

#include <libtorrent/alert_types.hpp>
#include <libtorrent/download_priority.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <stdexcept>

namespace tormpv {
namespace lt = libtorrent;
using namespace std::chrono_literals;

Stream::Stream(lt::session& session, lt::torrent_handle handle, Video video)
    : session_(session), handle_(std::move(handle)), video_(std::move(video)),
      piece_size_(handle_.torrent_file()->piece_length()),
      last_(int((video_.offset + video_.size - 1) / piece_size_)) {
    schedule(int(video_.offset / piece_size_));
}

void Stream::set_bitrate(std::int64_t bits_per_second) {
    if (bits_per_second > 0)
        bytes_per_second_ =
            std::clamp<std::int64_t>(bits_per_second / 8, 64 * 1024, 128 * 1024 * 1024);
}

void Stream::schedule(int first) {
    // About eight seconds beyond the demuxer's reads. Bound both bytes and scheduler work.
    const auto rate = bytes_per_second_.load();
    const auto bytes = std::clamp<std::int64_t>(8 * rate, 4 << 20, 64 << 20);
    const int count = std::clamp(int((bytes + piece_size_ - 1) / piece_size_), 2, 128);
    const int end = std::min(last_ + 1, first + count);
    std::set<int> next;
    for (int i = first; i < end; ++i)
        next.insert(i);
    // MP4 indexes and Matroska cues may live at the end of the file.
    if (first == video_.offset / piece_size_)
        next.insert(last_);

    for (int i : next) {
        const lt::piece_index_t piece{i};
        if (!window_.contains(i))
            handle_.piece_priority(piece, lt::top_priority);
        if (i == first || window_.contains(i))
            continue;
        const int delay = i >= end ? 500 : int(1000LL * (i - first) * piece_size_ / rate);
        handle_.set_piece_deadline(piece, std::min(delay, 8000));
    }
    for (int i : window_) {
        if (!next.contains(i)) {
            handle_.reset_piece_deadline(lt::piece_index_t{i});
            handle_.piece_priority(lt::piece_index_t{i}, lt::dont_download);
        }
    }
    window_.swap(next);
}

bool Stream::load_piece(int index) {
    schedule(index);
    // This also schedules a disk read if the verified piece is already in the cache.
    handle_.set_piece_deadline(lt::piece_index_t{index}, 0,
                               lt::torrent_handle::alert_when_available);
    const auto timeout = std::chrono::steady_clock::now() + 90s;
    std::vector<lt::alert*> alerts;
    while (!cancelled_) {
        if (std::chrono::steady_clock::now() >= timeout)
            throw std::runtime_error("timed out waiting for piece " + std::to_string(index));
        if (!session_.wait_for_alert(100ms))
            continue;
        session_.pop_alerts(&alerts);
        for (auto* alert : alerts) {
            if (auto* error = lt::alert_cast<lt::torrent_error_alert>(alert))
                throw std::runtime_error(error->error.message());
            auto* piece = lt::alert_cast<lt::read_piece_alert>(alert);
            if (!piece || int(piece->piece) != index)
                continue;
            if (piece->error || !piece->buffer)
                throw std::runtime_error("reading piece: " + piece->error.message());
            data_ = piece->buffer;
            data_size_ = piece->size;
            current_ = index;
            return true;
        }
    }
    return false;
}

std::int64_t Stream::seek(std::int64_t offset) {
    if (cancelled_ || offset < 0 || offset > size())
        return -1;
    // Do not disturb the window until a read follows: demuxers also seek to probe size.
    position_ = offset;
    return position_;
}

std::int64_t Stream::read(std::span<char> out) {
    if (cancelled_)
        return -1;
    if (position_ == size() || out.empty())
        return 0;
    const auto absolute = video_.offset + position_;
    const auto index = int(absolute / piece_size_);
    if (index != current_ && !load_piece(index))
        return -1;
    // Never expose a neighbouring file that shares the first or last torrent piece.
    const auto skip = absolute % piece_size_;
    const auto length = std::min({std::int64_t(out.size()), size() - position_, data_size_ - skip});
    if (length <= 0)
        throw std::runtime_error("invalid piece length");
    std::memcpy(out.data(), data_.get() + skip, length);
    position_ += length;
    return length;
}

} // namespace tormpv
