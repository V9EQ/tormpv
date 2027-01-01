#pragma once

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_info.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace tormpv {

struct Video {
    int index;
    std::string path;
    std::int64_t size;
};

bool is_magnet(const std::string& source);
bool is_torrent(const std::string& source);
libtorrent::add_torrent_params parse_source(const std::string& source);
libtorrent::settings_pack network_settings();
libtorrent::session_params session_settings(const std::filesystem::path& root);
void save_bootstrap_nodes(const std::filesystem::path& root, libtorrent::session_params state);
const libtorrent::file_storage& layout(const libtorrent::torrent_info& info);
std::vector<Video> videos(const libtorrent::torrent_info& info);
std::vector<Video> playlist(std::vector<Video> files, std::optional<int> index = {});

} // namespace tormpv
