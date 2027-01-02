#include "status.hpp"
#include "cache.hpp"
#include "paths.hpp"

#include <libtorrent/alert_types.hpp>
#include <libtorrent/torrent_flags.hpp>

#include <algorithm>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <vector>

namespace tormpv {
namespace lt = libtorrent;

void Diagnostics::record(const lt::alert& alert) {
    switch (alert.type()) {
    case lt::tracker_error_alert::alert_type:
        ++tracker_errors_;
        break;
    case lt::tracker_warning_alert::alert_type:
        ++tracker_warnings_;
        break;
    case lt::metadata_failed_alert::alert_type:
        ++metadata_errors_;
        break;
    case lt::hash_failed_alert::alert_type:
        ++hash_failures_;
        break;
    case lt::listen_failed_alert::alert_type:
        ++listen_failures_;
        break;
    case lt::performance_alert::alert_type:
        ++performance_warnings_;
        break;
    case lt::alerts_dropped_alert::alert_type:
        ++dropped_;
        break;
    case lt::dht_bootstrap_alert::alert_type:
        bootstrapped_ = true;
        break;
    default:
        break;
    }
}

std::string Diagnostics::summary() const {
    std::string text;
    auto add = [&](unsigned count, const char* label) {
        if (count)
            text += std::format("{}{}: {}", text.empty() ? "" : " · ", label, count);
    };
    add(tracker_errors_, "Tracker errors");
    add(tracker_warnings_, "Tracker warnings");
    add(metadata_errors_, "Metadata failures");
    add(hash_failures_, "Hash failures");
    add(listen_failures_, "Listen failures");
    add(performance_warnings_, "Performance warnings");
    add(dropped_, "Alert overflows");
    if (bootstrapped_)
        text += text.empty() ? "DHT bootstrapped" : " · DHT bootstrapped";
    return text;
}

void check_storage(const lt::torrent_status& status) {
    if (status.errc)
        throw CacheError("Torrent error: " + status.errc.message());
    // Disk write failures can switch a non-auto-managed torrent to upload-only
    // without setting errc, even when the demuxer isn't requesting more bytes.
    if (status.flags & lt::torrent_flags::upload_mode)
        throw CacheError("Torrent downloads stopped. Check free space and cache permissions.");
    if (!status.is_finished)
        check_cache_space(native_path(status.save_path));
}

std::string playback_stats(const lt::torrent_status& status, double buffer) {
    return std::format("↓ {:.1f} MiB/s   ↑ {:.1f} MiB/s   {} peers ({} seeds)   {:.1f}s buffered",
                       status.download_payload_rate / 1048576.0,
                       status.upload_payload_rate / 1048576.0, status.num_peers, status.num_seeds,
                       buffer);
}

std::string buffering_reason(const lt::torrent_handle& handle, const lt::torrent_status& status,
                             int piece) {
    if (!status.num_peers)
        return "Waiting for peers…";
    if (piece >= 0 && !status.num_seeds) {
        std::vector<int> availability;
        handle.piece_availability(availability);
        if (static_cast<std::size_t>(piece) < availability.size() && availability[piece] == 0)
            return "Requested piece unavailable from connected peers";
    }
    return "Buffering…";
}

std::string download_progress(const lt::torrent_info& info, const Video& video,
                              const lt::torrent_status& status) {
    // This is a byte map, not a time axis. Only mpv knows the actual seekable times.
    const lt::file_index_t file{video.index};
    const auto start = layout(info).file_offset(file);
    const int first = int(info.map_file(file, 0, 1).piece);
    const int count = int(info.map_file(file, video.size - 1, 1).piece) - first + 1;
    const int columns = std::min(40, count);
    std::int64_t downloaded = 0;
    std::string bar;
    for (int column = 0; column < columns; ++column) {
        const int begin = first + count * column / columns;
        const int end = first + count * (column + 1) / columns;
        int have = 0;
        for (int i = begin; i < end; ++i) {
            if (!status.is_seeding &&
                (i >= status.pieces.size() || !status.pieces[lt::piece_index_t{i}]))
                continue;
            ++have;
            const auto offset = std::int64_t{i} * info.piece_length();
            downloaded += std::min(start + video.size, offset + info.piece_length()) -
                          std::max(start, offset);
        }
        bar += have == 0 ? "·" : have == end - begin ? "█" : "▒";
    }
    return std::format("Downloaded: {:.1f} / {:.1f} MiB\nFile [{}]", downloaded / 1048576.0,
                       video.size / 1048576.0, bar);
}

} // namespace tormpv
