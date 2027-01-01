#pragma once

#include <libtorrent/session_handle.hpp>
#include <libtorrent/settings_pack.hpp>

#include <string>
#include <string_view>

namespace tormpv {

struct NetworkOptions {
    std::string interface_name;
    int upload_limit = 0;
};

int parse_upload_limit(std::string_view value);
void configure_network(libtorrent::settings_pack& settings, const NetworkOptions& options);
void check_interface(const libtorrent::session_handle& session, const NetworkOptions& options);
void configure_peer_classes(libtorrent::session_handle& session, const NetworkOptions& options);

} // namespace tormpv
