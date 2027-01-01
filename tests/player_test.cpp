#include "cache.hpp"
#include "paths.hpp"
#include "player.hpp"
#include "swarm.hpp"

#include <libtorrent/address.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/torrent_status.hpp>

#include <fstream>
#include <future>
#include <iterator>

namespace tormpv::test {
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
#ifdef TORMPV_TEST_LONG_STALL
    constexpr auto delay = seconds{92};
#else
    constexpr auto delay = milliseconds{500};
#endif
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

TEST_F(Swarm, StopsInsteadOfWaitingForeverAfterADiskWriteFailure) {
    auto input = parse_source(source);
    input.save_path = utf8_path(cache.path());
    handle = client.add_torrent(input);
    Options options{.source = source, .file = 1, .headless = true};
    auto playback = std::async(std::launch::async, [&] { play(options, &client, handle); });
    EXPECT_EQ(playback.wait_for(milliseconds{300}), std::future_status::timeout);
    // Simulate libtorrent's persistent state after a disk-full or permission error.
    handle.set_flags(lt::torrent_flags::upload_mode);
    if (playback.wait_for(seconds{4}) != std::future_status::ready) {
        interrupted = 1;
        playback.wait();
        interrupted = 0;
        FAIL() << "Write failure did not stop the player";
    }
    EXPECT_THROW(playback.get(), CacheError);
}

TEST_F(Swarm, ShutsDownLibmpvDuringBuffering) {
    auto input = parse_source(source);
    input.save_path = utf8_path(cache.path());
    handle = client.add_torrent(input);
    Options options{.source = source, .file = {}, .headless = true};
    auto playback = std::async(std::launch::async, [&] { play(options, &client, handle); });
    EXPECT_EQ(playback.wait_for(milliseconds{300}), std::future_status::timeout);
    interrupted = 1;
    EXPECT_EQ(playback.wait_for(seconds{2}), std::future_status::ready);
    playback.wait();
    interrupted = 0;
    EXPECT_NO_THROW(playback.get());
}
} // namespace tormpv::test
