#include "status.hpp"
#include "cache.hpp"
#include "paths.hpp"

#include <libtorrent/torrent_flags.hpp>

#include <algorithm>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <vector>

namespace tormpv {
namespace lt = libtorrent;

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
