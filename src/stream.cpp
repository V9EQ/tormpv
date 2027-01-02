#include "stream.hpp"
#include "cache.hpp"
#include "paths.hpp"
#include "status.hpp"
#include "torrent.hpp"

#include <libtorrent/alert.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/download_priority.hpp>
#include <libtorrent/error_code.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_status.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace tormpv {
namespace lt = libtorrent;

Stream::Stream(lt::session& session, lt::torrent_handle handle, const Video& video,
               Diagnostics* diagnostics, std::atomic<bool>* cancellation)
    : diagnostics_(diagnostics), session_(session), handle_(std::move(handle)),
      info_(handle_.torrent_file()), file_(video.index), size_(video.size),
      cancelled_(cancellation ? *cancellation : local_cancelled_) {
    if (!info_ || video.index < 0 || video.index >= info_->num_files() || size_ <= 0 ||
        size_ != layout(*info_).file_size(file_))
        throw std::invalid_argument("video does not match torrent metadata");
    const int first = int(info_->map_file(file_, 0, 1).piece);
    last_ = int(info_->map_file(file_, size_ - 1, 1).piece);
    // Count missing boundary pieces too, but never charge for cached pieces twice.
    const auto status =
        handle_.status(lt::torrent_handle::query_save_path | lt::torrent_handle::query_pieces);
    std::uintmax_t remaining = 0;
    for (int i = first; i <= last_ && !status.is_seeding; ++i) {
        const lt::piece_index_t piece{i};
        if (i >= status.pieces.size() || !status.pieces[piece])
            remaining += info_->piece_size(piece);
    }
    if (remaining)
        check_cache_space(native_path(status.save_path), remaining);

    // Keep downloading while mpv is idle. Use one piece mask rather than async
    // file-priority changes that can overwrite the urgent piece priorities.
    std::vector<lt::download_priority_t> priorities(info_->num_pieces(), lt::dont_download);
    std::fill(priorities.begin() + first, priorities.begin() + last_ + 1, lt::low_priority);
    handle_.prioritize_pieces(priorities);
    handle_.piece_priority(lt::piece_index_t{first}, lt::top_priority);
    handle_.set_piece_deadline(lt::piece_index_t{first}, 0);
    // Keep the final piece wanted even after the first read: MP4 indexes and
    // Matroska cues can otherwise be cancelled halfway through a probe.
    if (last_ != first) {
        handle_.piece_priority(lt::piece_index_t{last_}, lt::top_priority);
        handle_.set_piece_deadline(lt::piece_index_t{last_}, 500);
    }
    window_begin_ = first;
    window_end_ = first + 1;
    schedule(first);
}

void Stream::release_window() {
    // The session outlives each playlist item. Release only this reader's requests;
    // downloaded pieces remain verified and reusable when the user goes back.
    handle_.clear_piece_deadlines();
    handle_.prioritize_pieces(
        std::vector<lt::download_priority_t>(info_->num_pieces(), lt::dont_download));
}

void Stream::set_bitrate(double bits_per_second) {
    // Clamp mpv's estimate before converting to an integer. Ignore NaN and unknown rates.
    if (bits_per_second > 0) {
        const double rate = std::clamp(bits_per_second / 8, 64.0 * 1024, 128.0 * 1024 * 1024);
        bytes_per_second_ = static_cast<std::int64_t>(rate);
    }
}

void Stream::schedule(int first) {
    // About eight seconds beyond the demuxer's reads. Bound both bytes and scheduler work.
    const auto rate = bytes_per_second_.load();
    const auto bytes = std::clamp<std::int64_t>(8 * rate, 4 << 20, 64 << 20);
    const auto piece_size = info_->piece_length();
    const int count = std::clamp(int((bytes + piece_size - 1) / piece_size), 2, 128);
    const int end = std::min(last_ + 1, first + count);
    // Update only the difference between the two half-open ranges. No per-piece
    // allocations and no priority churn for pieces already in flight.
    for (int i = first; i < end; ++i) {
        if (i == last_ || (i >= window_begin_ && i < window_end_))
            continue;
        const lt::piece_index_t piece{i};
        handle_.piece_priority(piece, lt::top_priority);
        if (i != first) {
            const auto delay = 1000LL * (i - first) * piece_size / rate;
            handle_.set_piece_deadline(piece, int(std::min(delay, 8000LL)));
        }
    }
    for (int i = window_begin_; i < window_end_; ++i) {
        if (i == last_ || (i >= first && i < end))
            continue;
        handle_.reset_piece_deadline(lt::piece_index_t{i});
        handle_.piece_priority(lt::piece_index_t{i}, lt::low_priority);
    }
    window_begin_ = first;
    window_end_ = end;
}

bool Stream::load_piece(int index) {
    schedule(index);
    // This also schedules a disk read if the verified piece is already in the cache.
    handle_.set_piece_deadline(lt::piece_index_t{index}, 0,
                               lt::torrent_handle::alert_when_available);
    // A quiet swarm is neither EOF nor an I/O failure. Keep the request active
    // for late peers, but poll often enough for mpv to cancel promptly.
    bool retried = false;
    std::vector<lt::alert*> alerts;
    while (!cancelled_) {
        if (!session_.wait_for_alert(std::chrono::milliseconds{100}))
            continue;
        session_.pop_alerts(&alerts);
        bool loaded = false;
        for (auto* alert : alerts) {
            if (diagnostics_)
                diagnostics_->record(*alert);
            if (auto* dropped = lt::alert_cast<lt::alerts_dropped_alert>(alert);
                dropped && dropped->dropped_alerts.test(lt::read_piece_alert::alert_type))
                throw std::runtime_error("Torrent read lost: alert queue overflow");
            if (auto* error = lt::alert_cast<lt::file_error_alert>(alert);
                error && error->handle == handle_)
                throw CacheError("Torrent cache I/O failed: " + error->error.message());
            if (auto* error = lt::alert_cast<lt::torrent_error_alert>(alert))
                throw std::runtime_error(error->error.message());
            auto* piece = lt::alert_cast<lt::read_piece_alert>(alert);
            if (!piece || piece->handle != handle_ || int(piece->piece) != index)
                continue;
            // libtorrent 2.0.10 can dispatch a deadline read before marking
            // the hash check complete. Requeue once on its network thread.
            if (!retried && piece->error == lt::errors::invalid_piece_index) {
                retried = true;
                handle_.set_piece_deadline(piece->piece, 0,
                                           lt::torrent_handle::alert_when_available);
                continue;
            }
            if (piece->error || !piece->buffer)
                throw std::runtime_error("reading piece: " + piece->error.message());
            data_ = piece->buffer;
            data_size_ = piece->size;
            current_ = index;
            loaded = true;
        }
        if (loaded)
            return true;
    }
    // Withdraw alert_when_available before close clears deadlines. Otherwise libtorrent
    // posts a cancellation error that a subsequent reader of this piece can receive.
    handle_.set_piece_deadline(lt::piece_index_t{index}, 0);
    return false;
}

std::int64_t Stream::seek(std::int64_t offset) {
    if (cancelled_ || offset < 0 || offset > size())
        return -1;
    // Do not disturb the window until a read follows: demuxers also seek to probe size.
    position_ = offset;
    return position_;
}

std::int64_t Stream::read(std::span<char> out, std::atomic<int>* waiting) {
    if (cancelled_)
        return -1;
    if (position_ == size() || out.empty())
        return 0;
    // Map one byte: peer_request describes a block, not the full mpv read buffer.
    const auto request = info_->map_file(file_, position_, 1);
    const int index = int(request.piece);
    if (index != current_) {
        if (waiting)
            *waiting = index;
        const bool loaded = load_piece(index);
        if (waiting)
            *waiting = -1;
        if (!loaded)
            return -1;
    }
    // Never expose a neighbouring file that shares the first or last torrent piece.
    const auto skip = request.start;
    if (skip < 0 || skip >= data_size_)
        throw std::runtime_error("invalid piece length");
    const auto available = std::min<std::int64_t>(data_size_ - skip, size() - position_);
    const auto length = std::min(out.size(), static_cast<std::size_t>(available));
    std::memcpy(out.data(), data_.get() + skip, length);
    position_ += static_cast<std::int64_t>(length);
    return static_cast<std::int64_t>(length);
}

} // namespace tormpv
