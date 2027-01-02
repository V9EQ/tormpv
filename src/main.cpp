#include "cache.hpp"
#include "network.hpp"
#include "paths.hpp"
#include "player.hpp"
#include "torrent.hpp"

#include <libtorrent/session.hpp>

#include <charconv>
#include <clocale>
#include <csignal>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#ifdef _WIN32
#include <vector>
#endif

namespace {
using namespace tormpv;

void usage() {
    std::cout << R"(Usage: tormpv [OPTIONS] [SOURCE]

With no source, open an idle player window. Drop a local .torrent onto it to play.
Play a local .torrent, a quoted magnet link, a video file or a direct media URL.
Torrent videos play in natural path order. Use --file to play just one.
The active video can download in full, even when playback is paused.

  --list            List videos and torrent file indexes without playing
  --file N          Play the video at index N from --list
  --cache-dir PATH  Store temporary torrent data here (256 MiB free space reserve)
  --interface NAME  Bind BitTorrent to one adapter or local IP (not a VPN kill switch)
  --upload-limit N  Torrent upload bytes/s; K = KiB/s, M = MiB/s, 0 = unlimited
  --no-resume       Ignore and leave saved playback positions unchanged
  --headless        Decode without display, sound or playback checkpoints
  --help            Show this help
  --version         Print version
  --                End option parsing

Player keys: Space pause, arrows seek, f fullscreen, t torrent stats and diagnostics, q quit.
A seek blocked on the same piece for 2 seconds retries once in the same torrent session.
Playlist: F8 list, > next, < previous, g then p to select a video.
)";
}

Options parse_args(int argc, char** argv) {
    Options options;
    bool positional = false;
    bool upload_set = false;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (!positional && arg == "--") {
            positional = true;
        } else if (!positional && arg == "--list") {
            options.list = true;
        } else if (!positional && arg == "--no-resume") {
            options.resume = false;
        } else if (!positional && arg == "--headless") {
            options.headless = true;
        } else if (!positional && arg == "--interface") {
            if (++i == argc || !options.network.interface_name.empty() || !*argv[i] ||
                argv[i][0] == '-')
                throw std::invalid_argument("expected one --interface NAME");
            options.network.interface_name = argv[i];
        } else if (!positional && arg == "--upload-limit") {
            if (++i == argc || upload_set)
                throw std::invalid_argument("expected one --upload-limit N");
            options.network.upload_limit = parse_upload_limit(argv[i]);
            upload_set = true;
        } else if (!positional && arg == "--cache-dir") {
            if (++i == argc || !options.cache_dir.empty() || !*argv[i] || argv[i][0] == '-')
                throw std::invalid_argument("expected one --cache-dir PATH");
            options.cache_dir = argv[i];
        } else if (!positional && arg == "--file") {
            if (++i == argc || options.file)
                throw std::invalid_argument("expected one --file INDEX");
            std::string_view value(argv[i]);
            int index = 0;
            auto [end, error] = std::from_chars(value.begin(), value.end(), index);
            if (error != std::errc{} || end != value.end() || index < 0)
                throw std::invalid_argument("expected a nonnegative file index");
            options.file = index;
        } else if (!positional && arg.starts_with('-')) {
            throw std::invalid_argument("unknown option: " + std::string(arg));
        } else if (arg.empty()) {
            throw std::invalid_argument("source must not be empty");
        } else if (options.source.empty()) {
            options.source = arg;
        } else {
            throw std::invalid_argument("expected exactly one source");
        }
    }
    if (options.source.empty() && (options.list || options.file || options.headless))
        throw std::invalid_argument("missing source; see --help");
    if ((options.list || options.file) && !is_torrent(options.source))
        throw std::invalid_argument("--list and --file require a torrent or magnet link");
    if (options.list && (options.file || options.headless))
        throw std::invalid_argument("--list cannot be combined with playback options");
    if (!options.cache_dir.empty() && (options.list || !is_torrent(options.source)))
        throw std::invalid_argument("--cache-dir requires torrent playback");
    if ((upload_set || !options.network.interface_name.empty()) && !is_torrent(options.source))
        throw std::invalid_argument("network options require a torrent or magnet link");
    return options;
}

std::optional<TorrentDrop> play_torrent(const Options& options,
                                        libtorrent::add_torrent_params params) {
    if (options.list && params.ti) {
        list_videos(*params.ti);
        return std::nullopt;
    }
    const auto root = app_path(Directory::Cache);
    auto settings = session_settings(root);
    configure_network(settings.settings, options.network);
    SessionCache cache(options.cache_dir.empty() ? root : native_path(options.cache_dir));
    params.save_path = utf8_path(cache.path());
    libtorrent::session session(std::move(settings));
    check_interface(session, options.network);
    configure_peer_classes(session, options.network);
    auto handle = session.add_torrent(std::move(params));
    auto next = play(options, &session, handle);
    save_bootstrap_nodes(root, session.session_state(libtorrent::session::save_dht_state));
    return next;
}

void run(Options options) {
    auto next = is_torrent(options.source) ? play_torrent(options, parse_source(options.source))
                                           : play(options);
    // Close the old player, bridge, session and cache before starting a replacement.
    while (next && !interrupted) {
        options.source = std::move(next->source);
        options.file.reset();
        next = play_torrent(options, std::move(next->params));
    }
}
} // namespace

static int cli(int argc, char** argv) {
    std::setlocale(LC_NUMERIC, "C");
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        usage();
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--version") {
        std::cout << "tormpv " TORMPV_VERSION "\n";
        return 0;
    }
    std::signal(SIGINT, [](int sig) { tormpv::interrupted = sig; });
    std::signal(SIGTERM, [](int sig) { tormpv::interrupted = sig; });
    try {
        run(parse_args(argc, argv));
        return tormpv::interrupted ? 128 + tormpv::interrupted : 0;
    } catch (const std::exception& error) {
        std::cerr << "tormpv: " << error.what() << '\n';
        return 1;
    }
}

#ifdef _WIN32
extern "C" __declspec(dllexport) int tormpv_main(int argc, wchar_t** argv) {
    // Bypass the ANSI code page: both magnet parameters and filenames may be Unicode.
    std::vector<std::string> args;
    for (int i = 0; i < argc; ++i)
        args.push_back(tormpv::utf8_path(argv[i]));
    std::vector<char*> pointers;
    for (auto& arg : args)
        pointers.push_back(arg.data());
    return cli(argc, pointers.data());
}
#else
int main(int argc, char** argv) { return cli(argc, argv); }
#endif
