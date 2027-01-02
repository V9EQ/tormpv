#include "player.hpp"
#include "bridge.hpp"
#include "cache.hpp"
#include "paths.hpp"
#include "playback.hpp"
#include "status.hpp"
#include "torrent.hpp"

#include <libtorrent/session.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>
#include <mpv/client.h>

#include <chrono>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace tormpv {
static_assert(MPV_CLIENT_API_VERSION >= MPV_MAKE_VERSION(2, 2), "libmpv API 2.2 or newer required");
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
} // namespace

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
    // mpv creates parent directories by splitting on '/' even on Windows.
    auto directory = [&](const char* key, const std::filesystem::path& path) {
        const auto utf8 = path.generic_u8string();
        option(key, std::string(utf8.begin(), utf8.end()).c_str());
    };
    option("config", "no");
    directory("config-dir", app_path(Directory::Config));
    directory("watch-later-dir", app_path(Directory::State) / "watch_later");
    directory("gpu-shader-cache-dir", app_path(Directory::Cache) / "shaders");
    option("load-scripts", "no");
    const bool resume = options.resume && !options.headless && !options.source.empty();
    option("resume-playback", resume ? "yes" : "no");
    option("save-position-on-quit", resume ? "yes" : "no");
    option("watch-later-options", "start");
    option("write-filename-in-watch-later-config", "no");
    optional_option("save-watch-history", "no");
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
        if (torrent)
            option("script-opts", "osc-seekrangestyle=line,osc-seekrangeseparate=yes");
        option("hwdec", "auto-safe");
        option("force-window", "immediate");
    }
    if (torrent) {
        option("prefetch-playlist", "no");
        optional_option("osd-playlist-entry", "filename");
        option("autoload-files", "no");
        // Custom streams are not necessarily recognized as network inputs. Let
        // mpv manage its own demuxer buffers independently of torrent downloading.
        option("cache", "yes");
    }
    check(mpv_request_log_messages(player.get(), "error"), "logging");
    check(mpv_initialize(player.get()), "mpv initialization");
    return player;
}

namespace {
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

constexpr std::uint64_t drop_hook = 1;

struct Playback {
    // Destruction order matters: mpv closes its streams before the bridge goes away.
    Diagnostics diagnostics;
    std::optional<Bridge> bridge;
    Player player{nullptr, mpv_terminate_destroy};
    std::optional<TorrentDrop> drop;
    mpv_event* next_event();
    bool wait_metadata(const lt::torrent_handle& handle, lt::session& session,
                       const NetworkOptions& network);
    void run(const Options& options, lt::session* session, const lt::torrent_handle& handle);
};

// mpv turns a native file drop into a loadfile command. Intercept it before demux,
// including while waiting for magnet metadata. Never start BitTorrent from a playlist.
mpv_event* Playback::next_event() {
    auto* mpv = player.get();
    for (;;) {
        auto* event = mpv_wait_event(mpv, 0.1);
        if (event->event_id != MPV_EVENT_HOOK || event->reply_userdata != drop_hook)
            return event;
        const auto id = static_cast<mpv_event_hook*>(event->data)->id;
        auto property = [mpv](const char* name) {
            return std::unique_ptr<char, decltype(&mpv_free)>(mpv_get_property_string(mpv, name),
                                                              mpv_free);
        };
        const auto path = property("path");
        if (path && native_path(path.get()).is_absolute() && is_torrent(path.get()) &&
            !property("playlist-path")) {
            const char* stop[] = {"stop", nullptr};
            check(mpv_command(mpv, stop), "stop media load");
            try {
                auto params = parse_source(path.get());
                if (videos(*params.ti).empty())
                    throw std::runtime_error("no supported video files in this torrent");
                drop.emplace(path.get(), std::move(params));
            } catch (const std::exception& error) {
                std::cerr << "Cannot open torrent: " << error.what() << '\n';
                check(mpv_set_property_string(mpv, "idle", "yes"), "stay open");
                show(mpv, "Cannot open torrent. Drop a .torrent file containing video.");
            }
        }
        check(mpv_hook_continue(mpv, id), "continue media load");
        if (drop)
            return nullptr;
    }
}

bool Playback::wait_metadata(const lt::torrent_handle& handle, lt::session& session,
                             const NetworkOptions& network) {
    auto update = Clock::now();
    std::vector<lt::alert*> alerts;
    while (!interrupted) {
        const auto status = handle.status({});
        if (status.errc)
            throw std::runtime_error(status.errc.message());
        if (status.has_metadata)
            return true;
        if (Clock::now() >= update) {
            check_interface(session, network);
            session.pop_alerts(&alerts);
            for (auto* alert : alerts)
                diagnostics.record(*alert);
            auto message = std::format("Waiting for metadata · {} peers", status.num_peers);
            if (auto details = diagnostics.summary(); !details.empty())
                message += '\n' + details;
            if (player)
                show(player.get(), message);
            else
                std::cerr << message << '\n';
            update = Clock::now() + seconds{1};
        }
        if (!player)
            std::this_thread::sleep_for(milliseconds{100});
        else if (auto* event = next_event(); !event || event->event_id == MPV_EVENT_SHUTDOWN)
            return false;
    }
    return false;
}

void Playback::run(const Options& options, lt::session* session, const lt::torrent_handle& handle) {
    auto start = Clock::now();
    auto open_player = [&] {
        player = create_player(options, session != nullptr);
        check(mpv_hook_add(player.get(), drop_hook, "on_load", -10), "register drop handler");
    };
    std::shared_ptr<const lt::torrent_info> info;
    if (session) {
        // Magnet metadata can take time. Give the user a cancellable window while waiting.
        if (!options.list && !handle.status({}).has_metadata)
            open_player();
        if (!wait_metadata(handle, *session, options.network))
            return;
        info = handle.torrent_file();
        if (options.list)
            return list_videos(*info);
        bridge.emplace(*session, handle, *info, options.file, &diagnostics);
    }
    if (!player)
        open_player();
    auto* mpv = player.get();
    std::optional<TorrentPlayback> torrent;
    if (bridge) {
        torrent.emplace(mpv);
        const char* bind[] = {"define-section", "tormpv", "t script-message tormpv-stats", "force",
                              nullptr};
        const char* enable[] = {"enable-section", "tormpv", nullptr};
        check(mpv_command(mpv, bind), "bind stats");
        check(mpv_command(mpv, enable), "enable stats");
        check(bridge->load(mpv), "load torrent");
    } else if (!options.source.empty()) {
        const char* load[] = {"loadfile", options.source.c_str(), nullptr};
        check(mpv_command(mpv, load), "loadfile");
    }
    bool started = false;
    bool show_stats = false;
    int previous_wait = -1;
    auto update = Clock::now();
    while (!interrupted) {
        auto* event = next_event();
        if (!event)
            return;
        if (bridge) {
            bridge->check_error();
            torrent->process(*event, bridge->waiting_piece());
        }
        switch (event->event_id) {
        case MPV_EVENT_SHUTDOWN:
            return;
        case MPV_EVENT_SEEK:
            update = Clock::now();
            break;
        case MPV_EVENT_LOG_MESSAGE:
            std::cerr << static_cast<mpv_event_log_message*>(event->data)->text;
            break;
        case MPV_EVENT_END_FILE: {
            const auto& end = *static_cast<mpv_event_end_file*>(event->data);
            if (end.reason == MPV_END_FILE_REASON_ERROR)
                check(end.error, "playback");
            if (!started && end.reason == MPV_END_FILE_REASON_EOF)
                throw std::runtime_error("end of file before playback started");
            // mpv advances the playlist itself. idle=once shuts down after its last entry.
            started = false;
            previous_wait = -1;
            start = Clock::now();
            update = start;
            continue;
        }
        case MPV_EVENT_PLAYBACK_RESTART:
            if (!started) {
                std::cerr << std::format(
                    "Playback started in {:.2f}s\n",
                    std::chrono::duration<double>(Clock::now() - start).count());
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
        if (bridge && Clock::now() >= update) {
            check_interface(*session, options.network);
            auto flags = lt::torrent_handle::query_save_path;
            if (show_stats)
                flags |= lt::torrent_handle::query_pieces;
            const auto status = handle.status(flags);
            check_storage(status);
            if (started)
                bridge->set_bitrate(number(mpv, "video-bitrate") + number(mpv, "audio-bitrate"));
            const int waiting = bridge->waiting_piece();
            const auto phase = torrent->phase();
            const bool same_piece = waiting >= 0 && previous_wait == waiting;
            previous_wait = waiting;
            if (show_stats || phase == Phase::Opening || phase == Phase::Buffering ||
                (phase == Phase::Seeking && same_piece)) {
                auto line = playback_stats(status, number(mpv, "demuxer-cache-duration"));
                if (phase == Phase::Seeking)
                    line = "Seeking…\n" + line;
                else if (phase == Phase::Paused)
                    line = "Paused\n" + line;
                else if (phase == Phase::Opening || phase == Phase::Buffering) {
                    const auto reason =
                        waiting >= 0 ? buffering_reason(handle, status, same_piece ? waiting : -1)
                                     : (phase == Phase::Opening ? "Opening…" : "Buffering…");
                    line = reason + '\n' + line;
                }
                if (auto details = diagnostics.summary(); !details.empty())
                    line += '\n' + details;
                if (const auto* video = bridge->active_video(); show_stats && video)
                    line += '\n' + download_progress(*info, *video, status);
                if (!options.headless)
                    show(mpv, line);
                else
                    std::cerr << line << '\n';
            }
            update = Clock::now() + seconds{1};
        }
    }
}
} // namespace

std::optional<TorrentDrop> play(const Options& options, lt::session* session,
                                const lt::torrent_handle& handle) {
    Playback playback;
    try {
        playback.run(options, session, handle);
        return std::move(playback.drop);
    } catch (const CacheError& error) {
        handle.pause();
        if (!options.headless && !interrupted) {
            if (!playback.player)
                playback.player = create_player(options, true);
            auto* mpv = playback.player.get();
            const char* command[] = {"show-text", error.what(), "4000", nullptr};
            mpv_command_async(mpv, 0, command);
            const auto until = Clock::now() + seconds{4};
            while (!interrupted && Clock::now() < until) {
                if (mpv_wait_event(mpv, 0.1)->event_id == MPV_EVENT_SHUTDOWN)
                    break;
            }
        }
        throw;
    }
}
} // namespace tormpv
