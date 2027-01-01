#include "network.hpp"

#include <libtorrent/address.hpp>
#include <libtorrent/ip_filter.hpp>

#include <charconv>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace tormpv {
namespace lt = libtorrent;

int parse_upload_limit(std::string_view value) {
    int multiplier = 1;
    if (value.ends_with('K') || value.ends_with('k')) {
        multiplier = 1024;
        value.remove_suffix(1);
    } else if (value.ends_with('M') || value.ends_with('m')) {
        multiplier = 1024 * 1024;
        value.remove_suffix(1);
    }
    int rate = 0;
    const auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), rate);
    if (ec != std::errc{} || end != value.data() + value.size() || rate < 0 ||
        rate > std::numeric_limits<int>::max() / multiplier)
        throw std::invalid_argument("expected --upload-limit in bytes/s, e.g. 512K, 2M or 0");
    return rate * multiplier;
}

void configure_network(lt::settings_pack& settings, const NetworkOptions& options) {
    using pack = lt::settings_pack;
    settings.set_int(pack::upload_rate_limit, options.upload_limit);
    const auto& name = options.interface_name;
    if (name.empty())
        return;

    // Accept one adapter or unicast address, never a list, wildcard or port.
    lt::error_code ec;
    const auto address = lt::make_address(name, ec);
    // Windows address parsing can also accept an IPv4 endpoint with a port.
    if (name.find_first_of(",[]* \t\r\n") != std::string::npos ||
        (name.find(':') != std::string::npos && (ec || !address.is_v6())) ||
        (!ec && (address.is_unspecified() || address.is_multicast())))
        throw std::invalid_argument("expected one network interface or local IP address");
    const auto listen = !ec && address.is_v6() ? "[" + name + "]:0" : name + ":0";
    settings.set_str(pack::listen_interfaces, listen);
    settings.set_str(pack::outgoing_interfaces, name);
    settings.set_bool(pack::enable_lsd, false);
    settings.set_bool(pack::enable_upnp, false);
    settings.set_bool(pack::enable_natpmp, false);
}

void check_interface(const lt::session_handle& session, const NetworkOptions& options) {
    if (!options.interface_name.empty() && !session.is_listening())
        throw std::runtime_error("cannot bind torrent interface: " + options.interface_name);
}

void configure_peer_classes(lt::session_handle& session, const NetworkOptions& options) {
    if (!options.upload_limit)
        return;
    // LAN peers normally bypass the global rate limit. Include them in the same
    // budget, not a second independent pool. Do this before adding any torrents.
    lt::ip_filter peers;
    constexpr auto global = 1u << static_cast<unsigned>(lt::session_handle::global_peer_class_id);
    peers.add_rule(lt::make_address("0.0.0.0"), lt::make_address("255.255.255.255"), global);
    peers.add_rule(lt::make_address("::"),
                   lt::make_address("ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff"), global);
    session.set_peer_class_filter(peers);
}

} // namespace tormpv
