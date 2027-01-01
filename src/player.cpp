#include "player.hpp"
#include "paths.hpp"
#include "resume.hpp"
#include "stream.hpp"
#include "torrent.hpp"

#include <libtorrent/session.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>
#include <mpv/client.h>
#include <mpv/stream_cb.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace tormpv {
namespace lt = libtorrent;
using std::chrono::milliseconds;
using std::chrono::seconds;
using Clock = std::chrono::steady_clock;

void list_videos(const lt::torrent_info& info) {
    const auto files = playlist(videos(info));
    for (const auto& file : files)
        std::cout << std::format("{}\t{:.1f} MiB\t{}\n", file.index, file.size / 1048576.0,
                                 file.path);
}

namespace {
void check(int result, const char* action) {
    if (result < 0)
        throw std::runtime_error(std::string(action) + ": " + mpv_error_string(result));
}

using Player = std::unique_ptr<mpv_handle, decltype(&mpv_terminate_destroy)>;

Player create_player(const Options& options, bool torrent) {
    Player player(mpv_create(), mpv_terminate_destroy);
    if (!player)
        throw std::runtime_error("cannot create libmpv instance");
    auto option = [&](const char* key, const char* value) {
        check(mpv_set_option_string(player.get(), key, value), key);
    };
    auto optional_option = [&](const char* key, const char* value) {
        const int result = mpv_set_option_string(player.get(), key, value);
        if (result != MPV_ERROR_OPTION_NOT_FOUND)
            check(result, key);
    };
    // Keep all paths separate even for mpv commands invoked via key bindings.
    option("config", "no");
    option("config-dir", utf8_path(app_path(Directory::Config)).c_str());
    option("watch-later-dir", utf8_path(app_path(Directory::State) / "watch_later").c_str());
    option("gpu-shader-cache-dir", utf8_path(app_path(Directory::Cache) / "shaders").c_str());
    option("load-scripts", "no");
    option("resume-playback", "no");
    option("ytdl", "no");
    option("idle", options.source.empty() ? "yes" : "once");
    option("title", torrent ? "${filename} — tormpv" : "${?media-title:${media-title} — }tormpv");
    option("audio-client-name", "tormpv");
    if (options.headless) {
        option("vo", "null");
        option("ao", "null");
        option("untimed", "yes");
    } else {
        // Backends are optional at libmpv build time. Set IDs only where available.
        optional_option("wayland-app-id", "tormpv");
        optional_option("x11-name", "tormpv");
        option("input-default-bindings", "yes");
        option("input-vo-keyboard", "yes");
        option("osc", "yes");
        option("hwdec", "auto-safe");
        option("force-window", "immediate");
    }
    if (torrent) {
        option("access-references", "no");
        option("prefetch-playlist", "no");
        optional_option("osd-playlist-entry", "filename");
        option("autoload-files", "no");
        option("cache", "yes");
        option("cache-secs", "60");
        option("cache-pause-initial", "no");
        option("demuxer-max-bytes", "128MiB");
        option("demuxer-max-back-bytes", "32MiB");
    }
    check(mpv_request_log_messages(player.get(), "error"), "logging");
    check(mpv_initialize(player.get()), "mpv initialization");
    return player;
}

// The callbacks run on libmpv threads. Never call back into mpv from here, and never
// propagate a C++ exception through its C ABI. The player is destroyed before this bridge.
struct Bridge {
    struct Track {
        std::string uri;
        Video video;
    };

    Bridge(lt::session* session, const lt::torrent_handle& handle)
        : session(session), handle(handle) {}

    lt::session* session;
    const lt::torrent_handle& handle;
    std::vector<Track> tracks;
    std::optional<Stream> stream;
    std::atomic_flag active;
    std::atomic<bool> failed = false;
    std::atomic<std::int64_t> bitrate = 0;

    std::atomic<int> current_index = 0;
    std::size_t initial = 0;

    void prepare(std::vector<Video> files, std::optional<Position> saved) {
        tracks.reserve(files.size());
        for (auto& file : files) {
            // The slot disambiguates duplicate basenames. Only these exact URIs may be opened.
            auto uri = std::format("tormpv://{}/{}", file.index,
                                   utf8_path(native_path(file.path).filename()));
            if (saved && saved->index == file.index)
                initial = tracks.size();
            tracks.push_back({std::move(uri), std::move(file)});
        }
        // Overlap the first requests with video output setup.
        stream.emplace(*session, handle, tracks[initial].video);
    }

    void close() noexcept {
        try {
            stream->release_window();
        } catch (const std::exception& error) {
            std::fprintf(stderr, "tormpv: %s\n", error.what());
            failed = true;
        }
        stream.reset();
        bitrate = 0;
        active.clear();
    }

    static int open(void* data, char* uri, mpv_stream_cb_info* info) noexcept {
        auto& bridge = *static_cast<Bridge*>(data);
        const auto track = std::ranges::find(bridge.tracks, std::string_view(uri), &Track::uri);
        if (track == bridge.tracks.end() || bridge.active.test_and_set())
            return MPV_ERROR_LOADING_FAILED;
        try {
            if (bridge.stream && track != bridge.tracks.begin() + bridge.initial) {
                bridge.stream->release_window();
                bridge.stream.reset();
            }
            if (!bridge.stream)
                bridge.stream.emplace(*bridge.session, bridge.handle, track->video);
            bridge.current_index = track->video.index;
            std::fprintf(stderr, "Streaming: %s\n", track->video.path.c_str());
        } catch (const std::exception& error) {
            std::fprintf(stderr, "tormpv: %s\n", error.what());
            bridge.active.clear();
            return MPV_ERROR_LOADING_FAILED;
        }
        info->cookie = data;
        info->read_fn = [](void* ptr, char* out, std::uint64_t length) noexcept -> std::int64_t {
            auto& self = *static_cast<Bridge*>(ptr);
            try {
                if (const auto rate = self.bitrate.exchange(0); rate > 0)
                    self.stream->set_bitrate(rate);
                return self.stream->read({out, length});
            } catch (const std::exception& error) {
                std::fprintf(stderr, "tormpv: %s\n", error.what());
            } catch (...) {
                std::fprintf(stderr, "tormpv: unexpected stream error\n");
            }
            self.failed = true;
            return -1;
        };
        info->seek_fn = [](void* ptr, std::int64_t offset) noexcept {
            return static_cast<Bridge*>(ptr)->stream->seek(offset);
        };
        info->size_fn = [](void* ptr) noexcept {
            return static_cast<Bridge*>(ptr)->stream->size();
        };
        info->cancel_fn = [](void* ptr) noexcept { static_cast<Bridge*>(ptr)->stream->cancel(); };
        info->close_fn = [](void* ptr) noexcept { static_cast<Bridge*>(ptr)->close(); };
        return 0;
    }
};

void show(mpv_handle* player, const std::string& text) {
    const char* command[] = {"show-text", text.c_str(), "1300", nullptr};
    check(mpv_command_async(player, 0, command), "OSD");
}

double number(mpv_handle* player, const char* property) {
    double value = 0;
    if (mpv_get_property(player, property, MPV_FORMAT_DOUBLE, &value) < 0)
        return 0;
    return value;
}

std::string stats(const lt::torrent_status& status, double buffer) {
    return std::format("↓ {:.1f} MiB/s   ↑ {:.1f} MiB/s   {} peers ({} seeds)   {:.1f}s buffered",
                       status.download_payload_rate / 1048576.0,
                       status.upload_payload_rate / 1048576.0, status.num_peers, status.num_seeds,
                       buffer);
}

bool wait_metadata(const lt::torrent_handle& handle, mpv_handle* player) {
    auto update = Clock::now();
    while (!interrupted) {
        const auto status = handle.status({});
        if (status.errc)
            throw std::runtime_error(status.errc.message());
        if (status.has_metadata)
            return true;
        if (Clock::now() >= update) {
            const auto message = std::format("Waiting for metadata · {} peers", status.num_peers);
            if (player)
                show(player, message);
            else
                std::cerr << message << '\n';
            update = Clock::now() + seconds{1};
        }
        if (!player)
            std::this_thread::sleep_for(milliseconds{100});
        else if (mpv_wait_event(player, 0.1)->event_id == MPV_EVENT_SHUTDOWN)
            return false;
    }
    return false;
}
} // namespace

void play(const Options& options, lt::session* session, const lt::torrent_handle& handle) {
    auto start = Clock::now();
    std::optional<Resume> resume;
    std::optional<Position> saved;
    const bool remember = options.resume && !options.headless && !options.source.empty();
    Bridge bridge(session, handle);
    Player player(nullptr, mpv_terminate_destroy);
    if (session) {
        // Magnet metadata can take time. Give the user a cancellable window while waiting.
        if (!options.list && !handle.status({}).has_metadata)
            player = create_player(options, true);
        if (!wait_metadata(handle, player.get()))
            return;
        const auto info = handle.torrent_file();
        if (options.list)
            return list_videos(*info);
        if (remember) {
            const auto hashes = info->info_hashes();
            const auto id = hashes.has_v2() ? hashes.v2.to_string() : hashes.v1.to_string();
            resume.emplace(app_path(Directory::State) / "resume", "torrent:" + id);
            saved = resume->position();
        }
        bridge.prepare(playlist(videos(*info), options.file), saved);
        if (saved && saved->index != bridge.tracks[bridge.initial].video.index)
            saved.reset();
    } else if (remember && options.source.find("://") == std::string::npos) {
        const auto path = std::filesystem::absolute(native_path(options.source)).lexically_normal();
        resume.emplace(app_path(Directory::State) / "resume", "file:" + utf8_path(path));
        saved = resume->position();
    }
    if (!player)
        player = create_player(options, session != nullptr);
    auto* mpv = player.get();
    if (resume)
        check(mpv_observe_property(mpv, 1, "time-pos", MPV_FORMAT_DOUBLE), "observe position");
    if (saved)
        check(mpv_hook_add(mpv, 0, "on_load", 0), "resume hook");
    if (session) {
        check(mpv_stream_cb_add_ro(mpv, "tormpv", &bridge, Bridge::open), "stream registration");
        for (const auto& track : bridge.tracks) {
            const char* append[] = {"loadfile", track.uri.c_str(), "append", nullptr};
            check(mpv_command(mpv, append), "append playlist entry");
        }
        const char* bind[] = {"define-section", "tormpv", "t script-message tormpv-stats", "force",
                              nullptr};
        const char* enable[] = {"enable-section", "tormpv", nullptr};
        check(mpv_command(mpv, bind), "bind stats");
        check(mpv_command(mpv, enable), "enable stats");
        const auto slot = std::to_string(bridge.initial);
        const char* begin[] = {"playlist-play-index", slot.c_str(), nullptr};
        check(mpv_command(mpv, begin), "start playlist");
    } else if (!options.source.empty()) {
        const char* load[] = {"loadfile", options.source.c_str(), nullptr};
        check(mpv_command(mpv, load), "loadfile");
    }
    bool started = false;
    int active_index = 0;
    bool show_stats = false;
    auto update = Clock::now();
    while (!interrupted) {
        auto* event = mpv_wait_event(mpv, 0.1);
        if (bridge.failed)
            throw std::runtime_error("torrent read failed");
        switch (event->event_id) {
        case MPV_EVENT_SHUTDOWN:
            return;
        case MPV_EVENT_HOOK: {
            const auto id = static_cast<mpv_event_hook*>(event->data)->id;
            // A file-local start is applied before decoding, never to later episodes.
            if (saved) {
                const auto start_at = std::format("{:.3f}", saved->seconds);
                if (mpv_set_property_string(mpv, "file-local-options/start", start_at.c_str()) < 0)
                    std::cerr << "Cannot restore playback position\n";
                else
                    std::cerr << "Resuming at " << start_at << "s\n";
                saved.reset();
            }
            check(mpv_hook_continue(mpv, id), "continue load");
            break;
        }
        case MPV_EVENT_PROPERTY_CHANGE: {
            const auto& prop = *static_cast<mpv_event_property*>(event->data);
            if (resume && started && prop.format == MPV_FORMAT_DOUBLE && prop.data)
                resume->update({active_index, *static_cast<double*>(prop.data)});
            break;
        }
        case MPV_EVENT_LOG_MESSAGE:
            std::cerr << static_cast<mpv_event_log_message*>(event->data)->text;
            break;
        case MPV_EVENT_END_FILE: {
            const auto& end = *static_cast<mpv_event_end_file*>(event->data);
            if (end.reason == MPV_END_FILE_REASON_ERROR)
                check(end.error, "playback");
            if (!started && end.reason == MPV_END_FILE_REASON_EOF)
                throw std::runtime_error("end of file before playback started");
            if (resume && started) {
                if (end.reason == MPV_END_FILE_REASON_EOF)
                    resume->finish(active_index);
                else
                    resume->flush();
            }
            // mpv advances the playlist itself. idle=once shuts down after its last entry.
            started = false;
            start = Clock::now();
            update = start;
            continue;
        }
        case MPV_EVENT_PLAYBACK_RESTART:
            if (!started) {
                std::cerr << std::format(
                    "Playback started in {:.2f}s\n",
                    std::chrono::duration<double>(Clock::now() - start).count());
                active_index = bridge.current_index;
                started = true;
                if (session && !options.headless)
                    show(mpv, "");
            }
            break;
        case MPV_EVENT_CLIENT_MESSAGE: {
            const auto& msg = *static_cast<mpv_event_client_message*>(event->data);
            if (msg.num_args && std::string_view(msg.args[0]) == "tormpv-stats") {
                show_stats = !show_stats;
                update = Clock::now();
            }
            break;
        }
        default:
            break;
        }
        if (session && Clock::now() >= update) {
            const auto status = handle.status({});
            if (status.errc)
                throw std::runtime_error(status.errc.message());
            if (started)
                bridge.bitrate = static_cast<std::int64_t>(number(mpv, "video-bitrate") +
                                                           number(mpv, "audio-bitrate"));
            if (!started || show_stats) {
                const auto line = stats(status, number(mpv, "demuxer-cache-duration"));
                if (!options.headless)
                    show(mpv, started ? line : "Buffering…\n" + line);
                else
                    std::cerr << line << '\n';
            }
            update = Clock::now() + seconds{1};
        }
    }
}
} // namespace tormpv
