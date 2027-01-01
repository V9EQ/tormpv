#include "paths.hpp"
#include "player.hpp"
#include "stream.hpp"
#include "torrent.hpp"

#include <gtest/gtest.h>
#include <libtorrent/address.hpp>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/download_priority.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_flags.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/version.hpp>
#if LIBTORRENT_VERSION_NUM < 20100
#include <libtorrent/file_storage.hpp>
#endif

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <ios>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {
namespace lt = libtorrent;
namespace fs = std::filesystem;
using namespace tormpv;
using std::chrono::milliseconds;
using std::chrono::seconds;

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

template <class Predicate> bool await(Predicate ready) {
    const auto end = std::chrono::steady_clock::now() + seconds{8};
    while (!ready()) {
        if (std::chrono::steady_clock::now() > end)
            return false;
        std::this_thread::sleep_for(milliseconds{20});
    }
    return true;
}

TEST(Cache, SeparatePrivateDirectories) {
    CacheDir first(fs::temp_directory_path());
    fs::path other;
    {
        CacheDir second(first.path());
        other = second.path();
        EXPECT_NE(first.path(), other);
#ifndef _WIN32
        EXPECT_EQ(fs::status(other).permissions() & fs::perms::others_all, fs::perms::none);
#endif
        std::ofstream(other / "data") << "temporary";
    }
    EXPECT_FALSE(fs::exists(other));
    EXPECT_TRUE(fs::exists(first.path()));
}

TEST(Paths, HandlesNonAsciiFilenamesAndAbsoluteAppPaths) {
    const auto name = "Série 02 - 日本語.torrent";
    EXPECT_EQ(utf8_path(native_path(name)), name);
    EXPECT_TRUE(is_torrent(name));
    for (const auto dir : {Directory::Config, Directory::Cache, Directory::State})
        EXPECT_TRUE(app_path(dir).is_absolute());
}

TEST(Cache, RestoresOnlyDhtEndpointsAndIgnoresCorruptState) {
    CacheDir root(fs::temp_directory_path());
    auto state = session_settings(root.path());
    EXPECT_TRUE(state.dht_state.nodes.empty());
    state.dht_state.nodes.emplace_back(lt::make_address("127.0.0.1"), 6543);
    state.settings.set_bool(lt::settings_pack::ssrf_mitigation, false);
    save_bootstrap_nodes(root.path(), state);
    auto restored = session_settings(root.path());
    EXPECT_EQ(restored.dht_state.nodes, state.dht_state.nodes);
    EXPECT_TRUE(restored.settings.get_bool(lt::settings_pack::ssrf_mitigation));
    std::ofstream(root.path() / "dht.dat") << "corrupt";
    EXPECT_TRUE(session_settings(root.path()).dht_state.nodes.empty());
}

TEST(Selection, NaturalPlaylistOrExplicitTorrentIndex) {
    const std::vector<Video> files{{2, "Season 1/Episode 10.mp4", 0, 10},
                                   {4, "Season 1/Episode 2.mkv", 10, 100},
                                   {7, "Season 2/Episode 2.mkv", 110, 100}};
    const auto all = playlist(files);
    ASSERT_EQ(all.size(), 3U);
    EXPECT_EQ(all[0].index, 4);
    EXPECT_EQ(all[1].index, 2);
    EXPECT_EQ(all[2].index, 7);
    const auto one = playlist(files, 2);
    ASSERT_EQ(one.size(), 1U);
    EXPECT_EQ(one.front().index, 2);
    EXPECT_THROW(playlist(files, 1), std::runtime_error);
    EXPECT_THROW(playlist({}), std::runtime_error);
    EXPECT_TRUE(is_torrent("film.TORRENT"));
    EXPECT_TRUE(is_torrent("MAGNET:?xt=urn:btih:abc"));
    EXPECT_FALSE(is_torrent("movie.mkv"));
}

class Swarm : public ::testing::Test {
  protected:
    CacheDir root{fs::temp_directory_path()};
    CacheDir cache{root.path()};
    const std::string source = utf8_path(root.path() / native_path("Série 02 - 日本語.torrent"));
    std::string movie = std::string(6 * 1024 * 1024 + 51, ' ');
    lt::session seed{loopback()};
    lt::session client{loopback()};
    lt::torrent_handle handle;

    void SetUp() override {
        for (std::size_t i = 0; i < movie.size(); ++i)
            movie[i] = char((i * 31 + i / 1024) % 251);
        write_torrent(lt::create_torrent::v1_only);
    }

    void write_torrent(lt::create_flags_t mode,
                       const std::string& next = std::string(512 * 1024, 'x')) {
        fs::create_directory(root.path() / "show");
        std::ofstream(root.path() / "show/a.txt") << "prefix";
        std::ofstream(root.path() / "show/b.MKV", std::ios::binary) << movie;
        std::ofstream(root.path() / "show/c.mp4", std::ios::binary) << next;
#if LIBTORRENT_VERSION_NUM >= 20100
        lt::create_torrent torrent({{"show/a.txt", 6},
                                    {"show/b.MKV", std::int64_t(movie.size())},
                                    { "show/c.mp4",
                                      std::int64_t(next.size()) }},
                                   16384, mode);
#else
        lt::file_storage files;
        files.add_file("show/a.txt", 6);
        files.add_file("show/b.MKV", movie.size());
        files.add_file("show/c.mp4", next.size());
        lt::create_torrent torrent(files, 16384, mode);
#endif
        lt::set_piece_hashes(torrent, utf8_path(root.path()));
        auto bytes = torrent.generate_buf();
        std::ofstream(native_path(source), std::ios::binary).write(bytes.data(), bytes.size());
    }

    void check_late_seed(bool magnet);

    void start_seed() {
        auto params = lt::load_torrent_file(source);
        params.save_path = utf8_path(root.path());
        params.flags &= ~(lt::torrent_flags::paused | lt::torrent_flags::auto_managed);
        auto seeder = seed.add_torrent(params);
        ASSERT_TRUE(await([&] { return seeder.status().is_seeding && seed.listen_port() != 0; }));
    }

    void connect(bool magnet) {
        ASSERT_NO_FATAL_FAILURE(start_seed());
        auto input =
            parse_source(magnet ? lt::make_magnet_uri(lt::load_torrent_file(source)) : source);
        input.save_path = utf8_path(cache.path());
        handle = client.add_torrent(input);
        handle.connect_peer({lt::make_address("127.0.0.1"), seed.listen_port()});
        ASSERT_TRUE(await([&] { return handle.status().has_metadata; }));
        ASSERT_EQ(handle.status().total_payload_download, 0);
    }
};

TEST_F(Swarm, ReadsUnalignedFileAndSeeksWithoutDownloadingTheMiddle) {
    ASSERT_NO_FATAL_FAILURE(connect(false));
    auto files = videos(*handle.torrent_file());
    ASSERT_EQ(files.size(), 2U);
    const auto file = playlist(files).front();
    ASSERT_EQ(file.offset, 6);
    Stream stream(client, handle, file);
    std::array<char, 32768> buffer{};
    const auto n = stream.read(buffer);
    ASSERT_EQ(n, 16384 - 6);
    EXPECT_EQ(std::string_view(buffer.data(), n), std::string_view(movie).substr(0, n));
    EXPECT_EQ(stream.seek(file.size - 40), file.size - 40);
    ASSERT_EQ(stream.read(buffer), 40);
    EXPECT_EQ(std::string_view(buffer.data(), 40),
              std::string_view(movie).substr(movie.size() - 40));
    EXPECT_EQ(stream.read(buffer), 0);
    EXPECT_EQ(stream.seek(-1), -1);
    EXPECT_EQ(stream.seek(file.size + 1), -1);
    EXPECT_EQ(stream.seek(11), 11);
    EXPECT_EQ(stream.read(buffer), n - 11);
    EXPECT_FALSE(handle.have_piece(lt::piece_index_t{200}));
    EXPECT_EQ(handle.piece_priority(lt::piece_index_t{200}), lt::dont_download);
    EXPECT_EQ(handle.piece_priority(lt::piece_index_t{400}), lt::dont_download);

    const auto distant = 300 * 16384 + 7;
    ASSERT_FALSE(handle.have_piece(lt::piece_index_t{300}));
    ASSERT_EQ(stream.seek(distant), distant);
    const auto read = stream.read(buffer);
    ASSERT_GT(read, 0);
    EXPECT_EQ(std::string_view(buffer.data(), read), std::string_view(movie).substr(distant, read));
    EXPECT_FALSE(handle.have_piece(lt::piece_index_t{200}));
    EXPECT_EQ(handle.piece_priority(lt::piece_index_t{5}), lt::dont_download);
    stream.release_window();
    for (const auto priority : handle.get_piece_priorities())
        EXPECT_EQ(priority, lt::dont_download);
}

TEST_F(Swarm, ResolvesMagnetAndReadsFromSeed) {
    ASSERT_NO_FATAL_FAILURE(connect(true));
    Stream stream(client, handle, playlist(videos(*handle.torrent_file())).front());
    std::array<char, 100> buffer{};
    ASSERT_EQ(stream.read(buffer), 100);
    EXPECT_EQ(std::string_view(buffer.data(), 100), std::string_view(movie).substr(0, 100));
}

TEST_F(Swarm, SlidesWindowAcrossAnEntireFile) {
    ASSERT_NO_FATAL_FAILURE(connect(false));
    Stream stream(client, handle, playlist(videos(*handle.torrent_file())).front());
    std::array<char, 65536> buffer{};
    std::size_t position = 0;
    while (position < movie.size()) {
        const auto n = stream.read(buffer);
        ASSERT_GT(n, 0);
        ASSERT_EQ(std::string_view(buffer.data(), n), std::string_view(movie).substr(position, n));
        position += n;
    }
    EXPECT_EQ(stream.read(buffer), 0);
    EXPECT_FALSE(handle.have_piece(lt::piece_index_t{400}));
}

TEST_F(Swarm, DecodesSelectedVideoWithLibmpv) {
    std::ifstream fixture(FIXTURE_PATH, std::ios::binary);
    ASSERT_TRUE(fixture);
    movie.assign(std::istreambuf_iterator<char>(fixture), {});
    write_torrent({}); // Hybrid v1/v2 with pad files.
    ASSERT_NO_FATAL_FAILURE(connect(false));
    const auto files = videos(*handle.torrent_file());
    ASSERT_EQ(files.size(), 2U);
    Options options{.source = source, .file = files.front().index, .headless = true};
    ASSERT_NO_THROW(play(options, &client, handle));
    EXPECT_GT(handle.status().total_payload_download, 0);
    EXPECT_FALSE(handle.have_piece(lt::piece_index_t{handle.torrent_file()->num_pieces() - 1}));
}

TEST_F(Swarm, PlaysBothEpisodesInOneMagnetSession) {
    std::ifstream fixture(FIXTURE_PATH, std::ios::binary);
    ASSERT_TRUE(fixture);
    movie.assign(std::istreambuf_iterator<char>(fixture), {});
    write_torrent(lt::create_torrent::v1_only, movie);
    ASSERT_NO_FATAL_FAILURE(connect(true));
    Options options{.source = source, .file = {}, .headless = true};
    ASSERT_NO_THROW(play(options, &client, handle));
    EXPECT_TRUE(handle.have_piece(lt::piece_index_t{0}));
    EXPECT_TRUE(handle.have_piece(lt::piece_index_t{handle.torrent_file()->num_pieces() - 1}));
    // With both short clips read in full, libtorrent retires the piece picker.
    EXPECT_TRUE(handle.status().is_seeding);
}

#ifdef TORMPV_TEST_GUI
TEST_F(Swarm, ResumesSecondEpisodeWithMpvWatchLater) {
    const auto state = app_path(Directory::State);
    const auto isolated = fs::path(FIXTURE_PATH).parent_path() / "test-state";
    const auto relative = state.lexically_relative(isolated);
    if (relative.empty() || *relative.begin() != "tormpv")
        GTEST_SKIP() << "Run through CTest with isolated playback state";
    const auto dir = state / "watch_later";
    std::ifstream fixture(FIXTURE_PATH, std::ios::binary);
    ASSERT_TRUE(fixture);
    const std::string episode(std::istreambuf_iterator<char>{fixture}, {});
    write_torrent(lt::create_torrent::v1_only, episode);
    ASSERT_NO_FATAL_FAILURE(connect(true));
    Options options{.source = source, .file = 2};
    const auto last = lt::piece_index_t{handle.torrent_file()->num_pieces() - 1};
    std::jthread stop([&] {
        if (await([&] { return handle.have_piece(last); }))
            std::this_thread::sleep_for(seconds{5});
        interrupted = 1;
    });
    EXPECT_NO_THROW(play(options, &client, handle));
    stop.join();
    interrupted = 0;
    ASSERT_TRUE(fs::exists(dir));
    ASSERT_FALSE(fs::is_empty(dir));
    std::ifstream saved(fs::directory_iterator(dir)->path());
    std::string line;
    ASSERT_TRUE(std::getline(saved, line));
    ASSERT_TRUE(line.starts_with("start="));
    EXPECT_GT(std::stod(line.substr(6)), 0);
    EXPECT_FALSE(std::getline(saved, line));
    saved.close();

    // The first episode is intentionally not media. Opening it would fail.
    options.file.reset();
    ASSERT_NO_THROW(play(options, &client, handle));
    EXPECT_FALSE(handle.have_piece(lt::piece_index_t{0}));
    EXPECT_TRUE(fs::is_empty(dir));
}
#endif

TEST_F(Swarm, ReadsV2Torrent) {
    write_torrent(lt::create_torrent::v2_only);
    ASSERT_NO_FATAL_FAILURE(connect(false));
    Stream stream(client, handle, playlist(videos(*handle.torrent_file())).front());
    std::array<char, 100> buffer{};
    ASSERT_EQ(stream.read(buffer), 100);
    EXPECT_EQ(std::string_view(buffer.data(), 100), std::string_view(movie).substr(0, 100));
}

void Swarm::check_late_seed(bool magnet) {
    std::ifstream fixture(FIXTURE_PATH, std::ios::binary);
    ASSERT_TRUE(fixture);
    movie.assign(std::istreambuf_iterator<char>(fixture), {});
    write_torrent(lt::create_torrent::v1_only);
    ASSERT_NO_FATAL_FAILURE(start_seed());
    const auto uri = magnet ? lt::make_magnet_uri(lt::load_torrent_file(source)) : source;
    auto input = parse_source(uri);
    input.save_path = utf8_path(cache.path());
    handle = client.add_torrent(input);
    Options options{.source = uri, .file = 1, .headless = true};
    auto playback = std::async(std::launch::async, [&] { play(options, &client, handle); });
    // The long variant crosses the former metadata and piece timeouts.
    const auto delay = std::getenv("TORMPV_TEST_LONG_STALL") ? seconds{92} : milliseconds{500};
    EXPECT_EQ(playback.wait_for(delay), std::future_status::timeout);
    EXPECT_EQ(handle.status().total_payload_download, 0);
    EXPECT_EQ(handle.status().has_metadata, !magnet);
    handle.connect_peer({lt::make_address("127.0.0.1"), seed.listen_port()});
    if (playback.wait_for(seconds{10}) != std::future_status::ready) {
        interrupted = 1;
        playback.wait();
        interrupted = 0;
        FAIL() << "Playback did not recover when the seed connected";
    }
    EXPECT_NO_THROW(playback.get());
    EXPECT_GT(handle.status().total_payload_download, 0);
}

TEST_F(Swarm, ContinuesAfterLateMetadata) { check_late_seed(true); }
TEST_F(Swarm, ContinuesAfterLatePiece) { check_late_seed(false); }

TEST_F(Swarm, ShutsDownLibmpvDuringBuffering) {
    auto input = parse_source(source);
    input.save_path = utf8_path(cache.path());
    handle = client.add_torrent(input);
    Options options{.source = source, .file = {}, .headless = true};
    auto playback = std::async(std::launch::async, [&] { play(options, &client, handle); });
    EXPECT_EQ(playback.wait_for(milliseconds{300}), std::future_status::timeout);
    interrupted = 1;
    EXPECT_EQ(playback.wait_for(seconds{2}), std::future_status::ready);
    interrupted = 0;
    EXPECT_NO_THROW(playback.get());
}

TEST_F(Swarm, CancelsBlockedReadWithoutPeers) {
    auto input = parse_source(source);
    input.save_path = utf8_path(cache.path());
    handle = client.add_torrent(input);
    Stream stream(client, handle, playlist(videos(*input.ti)).front());
    auto read = std::async(std::launch::async, [&] {
        std::array<char, 10> buffer{};
        return stream.read(buffer);
    });
    EXPECT_EQ(read.wait_for(milliseconds{100}), std::future_status::timeout);
    stream.cancel();
    EXPECT_EQ(read.wait_for(seconds{1}), std::future_status::ready);
    EXPECT_EQ(read.get(), -1);
}
} // namespace
