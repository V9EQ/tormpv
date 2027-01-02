#include "network.hpp"
#include "stream.hpp"
#include "swarm.hpp"

#include <libtorrent/address.hpp>
#include <libtorrent/ip_filter.hpp>
#include <libtorrent/torrent_status.hpp>

#include <stdexcept>

namespace tormpv::test {
TEST(Network, ParsesBinaryUploadUnitsWithoutOverflow) {
    EXPECT_EQ(parse_upload_limit("0"), 0);
    EXPECT_EQ(parse_upload_limit("10240"), 10240);
    EXPECT_EQ(parse_upload_limit("512K"), 512 * 1024);
    EXPECT_EQ(parse_upload_limit("2M"), 2 * 1024 * 1024);
    for (const auto* invalid : {"", "K", "-1", "1.2M", "2MB", "2048M", "4294967296"})
        EXPECT_THROW(parse_upload_limit(invalid), std::invalid_argument);
}

TEST(Network, BindsOneInterfaceAndDoesNotLimitDownloads) {
    using pack = lt::settings_pack;
    auto settings = network_settings();
    const NetworkOptions options{"127.0.0.1", 2 * 1024 * 1024};
    configure_network(settings, options);
    EXPECT_EQ(settings.get_str(pack::outgoing_interfaces), "127.0.0.1");
    EXPECT_EQ(settings.get_str(pack::listen_interfaces), "127.0.0.1:0");
    EXPECT_FALSE(settings.get_bool(pack::enable_lsd));
    EXPECT_FALSE(settings.get_bool(pack::enable_upnp));
    EXPECT_FALSE(settings.get_bool(pack::enable_natpmp));
    settings.set_bool(pack::enable_dht, false);
    lt::session session(settings);
    EXPECT_NO_THROW(check_interface(session, options));
    configure_peer_classes(session, options);
    EXPECT_EQ(session.get_settings().get_int(pack::upload_rate_limit), options.upload_limit);
    EXPECT_EQ(session.get_settings().get_int(pack::download_rate_limit), 0);
    const auto peers = session.get_peer_class_filter();
    EXPECT_EQ(peers.access(lt::make_address("127.0.0.1")), 1U);
    EXPECT_EQ(peers.access(lt::make_address("::1")), 1U);
    pack disconnected;
    disconnected.set_str(pack::listen_interfaces, "");
    session.apply_settings(disconnected);
    ASSERT_TRUE(await([&] { return !session.is_listening(); }));
    EXPECT_THROW(check_interface(session, options), std::runtime_error);
}

TEST_F(Swarm, CapsActualLoopbackUploads) {
    const int rate = parse_upload_limit("1M");
    limit_upload(rate);
    ASSERT_NO_FATAL_FAILURE(connect(false));
    const auto video = playlist(videos(*handle.torrent_file())).front();
    Stream stream(client, handle, video);
    // Start after the handshake. Include the first sample in the budget so a
    // transfer that finishes between two polls cannot pass as a slow one.
    ASSERT_TRUE(await([&] { return handle.status({}).total_payload_download > 0; }));
    const auto start = std::chrono::steady_clock::now();
    std::int64_t received = 0;
    ASSERT_TRUE(await([&] {
        received = handle.status({}).total_payload_download;
        return received >= 4 * 1024 * 1024;
    }));
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    // Allow one second of initial quota plus scheduler and polling jitter.
    EXPECT_LE(received, rate * (elapsed.count() + 1.5));
    stream.release_window();
}

TEST(Network, RejectsWildcardAndMultipleInterfaces) {
    auto settings = network_settings();
    for (const auto* invalid : {"0.0.0.0", "::", "*", "eth0,eth1", "127.0.0.1:1", "[::1]:80",
                                "127.0.0.1,::1", "127.0.0.1 "}) {
        SCOPED_TRACE(invalid);
        EXPECT_THROW(configure_network(settings, {invalid}), std::invalid_argument);
    }
    configure_network(settings, {"::1"});
    EXPECT_EQ(settings.get_str(lt::settings_pack::listen_interfaces), "[::1]:0");
    configure_network(settings, {"wg0"});
    EXPECT_EQ(settings.get_str(lt::settings_pack::outgoing_interfaces), "wg0");
    EXPECT_EQ(settings.get_str(lt::settings_pack::listen_interfaces), "wg0:0");
}

TEST(Network, MissingAdapterDoesNotFallBackToWildcard) {
    const NetworkOptions options{"missing-tormpv-adapter"};
    auto settings = network_settings();
    configure_network(settings, options);
    settings.set_bool(lt::settings_pack::enable_dht, false);
    lt::session session(settings);
    EXPECT_THROW(check_interface(session, options), std::runtime_error);
}
} // namespace tormpv::test
