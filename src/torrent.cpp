#include "torrent.hpp"

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/session_handle.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_flags.hpp>
#include <libtorrent/torrent_info.hpp>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace tormpv {
namespace lt = libtorrent;
namespace fs = std::filesystem;

static std::string lowercase(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    }
    return text;
}

bool is_magnet(const std::string& source) { return lowercase(source.substr(0, 8)) == "magnet:?"; }

bool is_torrent(const std::string& source) {
    return is_magnet(source) || lowercase(fs::path(source).extension()) == ".torrent";
}

lt::add_torrent_params parse_source(const std::string& source) {
    auto params = is_magnet(source) ? lt::parse_magnet_uri("magnet:?" + source.substr(8))
                                    : lt::load_torrent_file(source);
    // Ignore magnet `so` selections: only the active read window may request data.
    params.file_priorities.clear();
    params.piece_priorities.clear();
    params.flags |= lt::torrent_flags::default_dont_download;
    params.flags &= ~(lt::torrent_flags::paused | lt::torrent_flags::auto_managed);
    return params;
}

lt::settings_pack network_settings() {
    lt::settings_pack settings;
    // A filled read window looks like a finished torrent. Keep seed connections for seeks.
    settings.set_bool(lt::settings_pack::close_redundant_connections, false);
    settings.set_bool(lt::settings_pack::ssrf_mitigation, true);
    return settings;
}

lt::session_params session_settings(const fs::path& root) {
    lt::session_params params(network_settings());
    std::ifstream file(root / "dht.dat", std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size <= 0 || size > 1024 * 1024)
        return params;
    std::vector<char> bytes(static_cast<std::size_t>(size));
    if (file.seekg(0).read(bytes.data(), size)) {
        try {
            auto saved = lt::read_session_params(bytes, lt::session_handle::save_dht_state);
            params.dht_state.nodes = std::move(saved.dht_state.nodes);
            params.dht_state.nodes6 = std::move(saved.dht_state.nodes6);
        } catch (const std::exception&) {
            // A stale or corrupt routing cache must never block a cold start.
        }
    }
    return params;
}

void save_bootstrap_nodes(const fs::path& root, lt::session_params state) {
    if (state.dht_state.nodes.empty() && state.dht_state.nodes6.empty())
        return;
    try {
        state.dht_state.nids.clear(); // Retain bootstrap endpoints, not our node identities.
        const auto bytes = lt::write_session_params_buf(state, lt::session_handle::save_dht_state);
        // Publish a complete file atomically, even with several players running.
        CacheDir staging(root);
        const auto path = staging.path() / "dht.dat";
        std::ofstream file;
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file.open(path, std::ios::binary);
        file.write(bytes.data(), bytes.size());
        file.close();
        fs::permissions(path, fs::perms::owner_read | fs::perms::owner_write);
        fs::rename(path, root / "dht.dat");
    } catch (const std::exception& error) {
        std::cerr << "Cannot save DHT cache: " << error.what() << '\n';
    }
}

std::vector<Video> videos(const lt::torrent_info& info) {
    static constexpr std::string_view formats[] = {
        ".mkv",  ".mp4", ".webm", ".avi", ".mov", ".m4v", ".mpg", ".mpeg", ".ts",
        ".m2ts", ".mts", ".flv",  ".wmv", ".ogv", ".vob", ".3gp", ".mxf",  ".asf"};
    std::vector<Video> result;
    const auto& files = info.layout();
    for (auto i : files.file_range()) {
        if (files.file_size(i) <= 0 || files.pad_file_at(i) ||
            (files.file_flags(i) & lt::file_storage::flag_symlink))
            continue;
        auto path = files.file_path(i);
        const auto ext = lowercase(fs::path(path).extension());
        if (std::ranges::find(formats, ext) == std::end(formats))
            continue;
        // Metadata is untrusted. Do not print terminal escape sequences from filenames.
        for (char& c : path) {
            if (static_cast<unsigned char>(c) < 32 || c == 127)
                c = '?';
        }
        result.push_back({int(i), std::move(path), files.file_offset(i), files.file_size(i)});
    }
    return result;
}

std::vector<Video> playlist(std::vector<Video> files, std::optional<int> index) {
    if (files.empty())
        throw std::runtime_error("no supported video files in this torrent");
    if (index) {
        const auto it = std::ranges::find(files, *index, &Video::index);
        if (it == files.end())
            throw std::runtime_error("invalid video index; check --list");
        return {*it};
    }
    // Compare full paths so seasons stay grouped and episode 2 precedes episode 10.
    std::ranges::sort(files, [](const Video& a, const Video& b) {
        return strverscmp(a.path.c_str(), b.path.c_str()) < 0;
    });
    return files;
}

CacheDir::CacheDir(const fs::path& root) {
    fs::create_directories(root);
    auto name = (fs::absolute(root) / "session-XXXXXX").string();
    if (!mkdtemp(name.data()))
        throw std::system_error(errno, std::generic_category(), "creating cache directory");
    path_ = name;
}

CacheDir::~CacheDir() {
    std::error_code ec;
    fs::remove_all(path_, ec);
    if (ec)
        std::cerr << "Cannot remove " << path_ << ": " << ec.message() << '\n';
}

} // namespace tormpv
