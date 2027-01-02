#include "playback.hpp"

#include <cmath>
#include <format>
#include <memory>
#include <stdexcept>
#include <utility>

namespace tormpv {
namespace {
using Clock = std::chrono::steady_clock;

bool flag(mpv_handle* player, const char* name) {
    int value = 0;
    return mpv_get_property(player, name, MPV_FORMAT_FLAG, &value) >= 0 && value;
}

std::string selection(mpv_handle* player, const char* name) {
    std::unique_ptr<char, decltype(&mpv_free)> value(mpv_get_property_string(player, name),
                                                     mpv_free);
    return value ? value.get() : "";
}
} // namespace

TorrentPlayback::TorrentPlayback(mpv_handle* player) : player_(player) {
    if (mpv_hook_add(player_, 0, "on_load", 0) < 0)
        throw std::runtime_error("cannot register media load hook");
}

Phase TorrentPlayback::phase() const {
    if (!ready_)
        return Phase::Opening;
    if (flag(player_, "seeking"))
        return Phase::Seeking;
    if (flag(player_, "pause"))
        return Phase::Paused;
    if (flag(player_, "paused-for-cache"))
        return Phase::Buffering;
    return Phase::Playing;
}

void TorrentPlayback::on_load(std::uint64_t id) {
    auto restart = std::exchange(restart_, std::nullopt);
    if (mpv_set_property_string(player_, "file-local-options/access-references", "no") < 0)
        throw std::runtime_error("cannot disable media references");
    // A playlist change can overtake the reload. Never seek the next episode.
    if (restart && restart->entry == entry_) {
        if (mpv_set_property_string(player_, "file-local-options/start",
                                    restart->position.c_str()) < 0)
            throw std::runtime_error("cannot set the seek recovery position");
        // Track selection is best-effort: a manually added track may be gone.
        if (!restart->audio.empty())
            mpv_set_property_string(player_, "file-local-options/aid", restart->audio.c_str());
        if (!restart->subtitles.empty())
            mpv_set_property_string(player_, "file-local-options/sid", restart->subtitles.c_str());
    }
    if (mpv_hook_continue(player_, id) < 0)
        throw std::runtime_error("cannot configure torrent playback");
}

void TorrentPlayback::retry_seek() {
    double target = 0;
    if (!flag(player_, "seeking") ||
        mpv_get_property(player_, "time-pos", MPV_FORMAT_DOUBLE, &target) < 0 ||
        !std::isfinite(target) || target < 0)
        return;
    // A demuxer blocked in read_fn cannot run its queued seek. Only mpv can
    // cancel and close that stream. Reopen the same entry, not the torrent.
    restart_ = Restart{entry_, std::format("{:.6f}", target), selection(player_, "aid"),
                       selection(player_, "sid")};
    const char* command[] = {"playlist-play-index", "current", nullptr};
    if (mpv_command(player_, command) < 0)
        throw std::runtime_error("cannot reopen the current episode after a blocked seek");
}

void TorrentPlayback::process(const mpv_event& event, int waiting_piece) {
    switch (event.event_id) {
    case MPV_EVENT_START_FILE:
        entry_ = static_cast<mpv_event_start_file*>(event.data)->playlist_entry_id;
        break;
    case MPV_EVENT_HOOK:
        on_load(static_cast<mpv_event_hook*>(event.data)->id);
        break;
    case MPV_EVENT_SEEK:
        // Ignore startup/resume seeks. A second user seek replaces the first;
        // the restart's own seek cannot trigger another reload.
        if (ready_ && !restart_) {
            blocked_ = waiting_piece;
            deadline_ = Clock::now() + std::chrono::seconds{2};
        }
        break;
    case MPV_EVENT_PLAYBACK_RESTART:
    case MPV_EVENT_END_FILE:
    case MPV_EVENT_SHUTDOWN:
        ready_ = event.event_id == MPV_EVENT_PLAYBACK_RESTART;
        blocked_ = -1;
        break;
    default:
        break;
    }
    if (blocked_ != waiting_piece)
        blocked_ = -1;
    if (blocked_ >= 0 && Clock::now() >= deadline_) {
        blocked_ = -1;
        retry_seek();
    }
}

} // namespace tormpv
