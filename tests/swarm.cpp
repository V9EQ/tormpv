#include "swarm.hpp"
#include "network.hpp"
#include "paths.hpp"

#include <libtorrent/address.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_flags.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/version.hpp>
#if LIBTORRENT_VERSION_NUM < 20100
#include <libtorrent/file_storage.hpp>
#endif

#include <cstdint>
#include <fstream>

namespace tormpv::test {
namespace {
lt::settings_pack loopback() {
    auto settings = network_settings();
    settings.set_str(lt::settings_pack::listen_interfaces, "127.0.0.1:0");
    settings.set_str(lt::settings_pack::outgoing_interfaces, "127.0.0.1");
    settings.set_bool(lt::settings_pack::enable_dht, false);
    settings.set_bool(lt::settings_pack::enable_lsd, false);
    settings.set_bool(lt::settings_pack::enable_upnp, false);
    settings.set_bool(lt::settings_pack::enable_natpmp, false);
    return settings;
}
} // namespace

Swarm::Swarm()
    : source(utf8_path(root.path() / native_path("Série 02 - 日本語.torrent"))), seed(loopback()),
      client(loopback()) {}

void Swarm::SetUp() {
    for (std::size_t i = 0; i < movie.size(); ++i)
        movie[i] = char((i * 31 + i / 1024) % 251);
    write_torrent(lt::create_torrent::v1_only);
}

void Swarm::write_torrent(lt::create_flags_t mode, const std::string& next, int piece_size) {
    fs::create_directory(root.path() / "show");
    std::ofstream(root.path() / "show/a.txt") << "prefix";
    std::ofstream(root.path() / "show/b.MKV", std::ios::binary) << movie;
    std::ofstream(root.path() / "show/c.mp4", std::ios::binary) << next;
#if LIBTORRENT_VERSION_NUM >= 20100
    lt::create_torrent torrent({{"show/a.txt", 6},
                                {"show/b.MKV", std::int64_t(movie.size())},
                                {"show/c.mp4", std::int64_t(next.size())}},
                               piece_size, mode);
#else
    lt::file_storage files;
    files.add_file("show/a.txt", 6);
    files.add_file("show/b.MKV", movie.size());
    files.add_file("show/c.mp4", next.size());
    lt::create_torrent torrent(files, piece_size, mode);
#endif
    lt::set_piece_hashes(torrent, utf8_path(root.path()));
    auto bytes = torrent.generate_buf();
    std::ofstream(native_path(source), std::ios::binary).write(bytes.data(), bytes.size());
}

void Swarm::limit_upload(int bytes_per_second) {
    const NetworkOptions limit{"", bytes_per_second};
    lt::settings_pack settings;
    configure_network(settings, limit);
    seed.apply_settings(settings);
    configure_peer_classes(seed, limit);
}

void Swarm::start_seed() {
    auto params = lt::load_torrent_file(source);
    params.save_path = utf8_path(root.path());
    params.flags &= ~(lt::torrent_flags::paused | lt::torrent_flags::auto_managed);
    auto seeder = seed.add_torrent(params);
    ASSERT_TRUE(await([&] { return seeder.status().is_seeding && seed.listen_port() != 0; }));
}

void Swarm::connect(bool magnet) {
    ASSERT_NO_FATAL_FAILURE(start_seed());
    auto input = parse_source(magnet ? lt::make_magnet_uri(lt::load_torrent_file(source)) : source);
    input.save_path = utf8_path(cache.path());
    handle = client.add_torrent(input);
    handle.connect_peer({lt::make_address("127.0.0.1"), seed.listen_port()});
    ASSERT_TRUE(await([&] { return handle.status().has_metadata; }));
    ASSERT_EQ(handle.status().total_payload_download, 0);
}
} // namespace tormpv::test
