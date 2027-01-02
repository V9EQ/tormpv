#include "bridge.hpp"
#include "paths.hpp"
#include "torrent.hpp"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <format>
#include <sstream>
#include <string_view>
#include <utility>

namespace tormpv {
namespace lt = libtorrent;

Bridge::Bridge(lt::session& session, lt::torrent_handle handle, const lt::torrent_info& info,
               std::optional<int> index, Diagnostics* diagnostics)
    : diagnostics_(diagnostics), session_(session), handle_(std::move(handle)) {
    const auto hashes = info.info_hashes();
    std::ostringstream id;
    if (hashes.has_v2())
        id << hashes.v2;
    else
        id << hashes.v1;
    auto files = playlist(videos(info), index);
    tracks_.reserve(files.size());
    for (auto& file : files) {
        // mpv keys watch_later by URI. Magnets and torrent files share this identity.
        auto uri = std::format("tormpv://{}/{}/{}", id.view(), file.index,
                               utf8_path(native_path(file.path).filename()));
        tracks_.push_back({std::move(uri), std::move(file)});
    }
    // Overlap startup with downloading only when mpv cannot resume a different entry.
    if (tracks_.size() == 1)
        stream_.emplace(session_, handle_, tracks_.front().video, diagnostics_, &cancelled_);
}

int Bridge::load(mpv_handle* player) {
    const int result = mpv_stream_cb_add_ro(player, "tormpv", this, open);
    if (result < 0)
        return result;
    if (tracks_.size() == 1) {
        const char* command[] = {"loadfile", tracks_.front().uri.c_str(), nullptr};
        return mpv_command(player, command);
    }
    // mpv scans this playlist for watch_later entries before opening any stream.
    // videos() strips CR/LF and open() accepts only URIs from this torrent.
    std::string list = "memory://#EXTM3U\n";
    for (const auto& track : tracks_)
        list += track.uri + '\n';
    const char* command[] = {"loadlist", list.c_str(), nullptr};
    return mpv_command(player, command);
}

void Bridge::check_error() const {
    if (failed_)
        std::rethrow_exception(error_);
}

// Only the active stream writes. Publish the first exception to the event loop
// without crossing mpv's C ABI or blocking its cancellation callback.
void Bridge::record_error() noexcept {
    if (!failed_) {
        error_ = std::current_exception();
        failed_ = true;
    }
}

// These callbacks run on libmpv threads. Never call back into mpv from here.
int Bridge::open(void* data, char* uri, mpv_stream_cb_info* info) noexcept {
    auto& self = *static_cast<Bridge*>(data);
    const auto track = std::ranges::find(self.tracks_, std::string_view(uri), &Track::uri);
    const Video* idle = nullptr;
    if (track == self.tracks_.end() || self.failed_ ||
        !self.active_.compare_exchange_strong(idle, &track->video))
        return MPV_ERROR_LOADING_FAILED;
    try {
        self.cancelled_ = false;
        if (!self.stream_)
            self.stream_.emplace(self.session_, self.handle_, track->video, self.diagnostics_,
                                 &self.cancelled_);
        std::fprintf(stderr, "Streaming: %s\n", track->video.path.c_str());
    } catch (...) {
        self.record_error();
        self.active_ = nullptr;
        return MPV_ERROR_LOADING_FAILED;
    }
    info->cookie = data;
    info->read_fn = read;
    info->seek_fn = [](void* ptr, std::int64_t offset) noexcept {
        return static_cast<Bridge*>(ptr)->stream_->seek(offset);
    };
    info->size_fn = [](void* ptr) noexcept { return static_cast<Bridge*>(ptr)->stream_->size(); };
    info->cancel_fn = [](void* ptr) noexcept { static_cast<Bridge*>(ptr)->cancelled_ = true; };
    info->close_fn = [](void* ptr) noexcept { static_cast<Bridge*>(ptr)->close(); };
    return 0;
}

std::int64_t Bridge::read(void* data, char* out, std::uint64_t length) noexcept {
    auto& self = *static_cast<Bridge*>(data);
    try {
        if (const auto rate = self.bitrate_.exchange(0); rate > 0)
            self.stream_->set_bitrate(rate);
        return self.stream_->read({out, length}, &self.waiting_);
    } catch (...) {
        self.record_error();
        return -1;
    }
}

void Bridge::close() noexcept {
    try {
        stream_->release_window();
    } catch (...) {
        record_error();
    }
    stream_.reset();
    bitrate_ = 0;
    waiting_ = -1;
    active_ = nullptr;
}

} // namespace tormpv
