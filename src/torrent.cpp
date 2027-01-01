#include "torrent.hpp"

#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/torrent_flags.hpp>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <system_error>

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

Video select_video(const std::vector<Video>& files, std::optional<int> index) {
    if (files.empty())
        throw std::runtime_error("no supported video files in this torrent");
    if (!index)
        return *std::ranges::max_element(files, {}, &Video::size);
    const auto it = std::ranges::find(files, *index, &Video::index);
    if (it == files.end())
        throw std::runtime_error("invalid video index; check --list");
    return *it;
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
