#include "bridge.hpp"
#include "cache.hpp"
#include "paths.hpp"
#include "playback.hpp"
#include "player.hpp"
#include "swarm.hpp"

#include <libtorrent/address.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/torrent_status.hpp>

#include <fstream>
#include <future>
#include <iterator>
#include <stdexcept>

namespace tormpv::test {
TEST_F(Swarm, RoutesDroppedTorrentBeforeDemuxAndPlaysOverLoopback) {
    std::ifstream fixture(FIXTURE_PATH, std::ios::binary);
    ASSERT_TRUE(fixture);
    movie.assign(std::istreambuf_iterator<char>(fixture), {});
    write_torrent(lt::create_torrent::v1_only, movie);

    // Bypass main's CLI dispatch: send the same loadfile command as a native drop.
    Options options{.source = source, .file = {}, .headless = true};
    auto drop = play(options);
    ASSERT_TRUE(drop);
    EXPECT_EQ(drop->source, source);
    ASSERT_NO_FATAL_FAILURE(start_seed());
    drop->params.save_path = utf8_path(cache.path());
    handle = client.add_torrent(std::move(drop->params));
    handle.connect_peer({lt::make_address("127.0.0.1"), seed.listen_port()});
    EXPECT_FALSE(play(options, &client, handle));
    EXPECT_TRUE(handle.status({}).is_seeding);
}

TEST_F(Swarm, DoesNotStartTorrentFromMediaPlaylist) {
    const auto list = root.path() / "media.m3u";
    std::ofstream(list) << "#EXTM3U\n" << source << '\n';
    Options options{.source = utf8_path(list), .file = {}, .headless = true};
    EXPECT_THROW(play(options), std::runtime_error);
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

TEST_F(Swarm, PlaysMatroskaAndTransportStreamFromOneTorrent) {
    std::ifstream mkv(MKV_PATH, std::ios::binary);
    std::ifstream ts(TS_PATH, std::ios::binary);
    ASSERT_TRUE(mkv && ts);
    movie.assign(std::istreambuf_iterator<char>(mkv), {});
    const std::string transport(std::istreambuf_iterator<char>{ts}, {});
    ASSERT_TRUE(movie.starts_with("\x1a\x45\xdf\xa3"));
    ASSERT_TRUE(transport.starts_with('\x47'));
    write_torrent(lt::create_torrent::v1_only, transport);
    ASSERT_NO_FATAL_FAILURE(connect(false));
    Options options{.source = source, .file = {}, .headless = true};
    ASSERT_NO_THROW(play(options, &client, handle));
    EXPECT_TRUE(handle.status({}).is_seeding);
}

void Swarm::seek_past_gap(GapAction action) {
    const bool paused = action == GapAction::Pause;
    std::ifstream clip(SEEK_PATH, std::ios::binary);
    ASSERT_TRUE(clip);
    movie.assign(std::istreambuf_iterator<char>(clip), {});
    write_torrent(lt::create_torrent::v1_only, movie);
    auto input = parse_source(source);
    input.save_path = utf8_path(cache.path());
    handle = client.add_torrent(input);
    ASSERT_TRUE(await([&] { return handle.status({}).state == lt::torrent_status::finished; }));

    // A faststart MP4 with a hole well before the target. No seed can fill it.
    const auto payload = "prefix" + movie + movie;
    const int size = input.ti->piece_length();
    const int count = int(input.ti->map_file(lt::file_index_t{1}, movie.size() - 1, 1).piece) + 1;
    const int gap = count / 3;
    const int supplied = action == GapAction::Next ? input.ti->num_pieces() : count;
    for (int i = 0; i < supplied; ++i) {
        if (i != gap)
            handle.add_piece(lt::piece_index_t{i}, payload.data() + i * size);
    }
    ASSERT_TRUE(await([&] { return handle.status({}).num_pieces == supplied - 1; }));
    Options options{.source = source, .file = {}, .headless = true};
    Bridge bridge(client, handle, *input.ti, options.file);
    auto player = create_player(options, true);
    auto* mpv = player.get();
    TorrentPlayback playback(mpv);
    ASSERT_GE(mpv_set_property_string(mpv, "untimed", "no"), 0);
    ASSERT_GE(mpv_set_property_string(mpv, "pause", paused ? "yes" : "no"), 0);
    ASSERT_GE(mpv_set_property_string(mpv, "aid", "2"), 0);
    ASSERT_GE(bridge.load(mpv), 0);
    int opens = 0;
    auto pump = [&] {
        auto* event = mpv_wait_event(mpv, 0.05);
        bridge.check_error();
        playback.process(*event, bridge.waiting_piece());
        if (event->event_id == MPV_EVENT_START_FILE)
            ++opens;
        if (event->event_id == MPV_EVENT_SHUTDOWN)
            throw std::runtime_error("unexpected player shutdown");
        return event->event_id;
    };
    ASSERT_TRUE(await([&] { return pump() == MPV_EVENT_PLAYBACK_RESTART; }));
    ASSERT_TRUE(await([&] { return bridge.waiting_piece() == gap; }));
    EXPECT_EQ(playback.phase(), paused ? Phase::Paused : Phase::Playing);
    const char* seek[] = {"seek", "17", "absolute+exact", nullptr};
    ASSERT_GE(mpv_command(mpv, seek), 0);
    ASSERT_TRUE(await([&] { return pump() == MPV_EVENT_SEEK; }));
    EXPECT_EQ(playback.phase(), Phase::Seeking);
    if (action == GapAction::Next) {
        const char* next[] = {"playlist-next", "force", nullptr};
        ASSERT_GE(mpv_command(mpv, next), 0);
    } else if (action == GapAction::Refill) {
        handle.add_piece(lt::piece_index_t{gap}, payload.data() + gap * size);
    } else {
        seek[1] = "19";
        ASSERT_GE(mpv_command(mpv, seek), 0);
    }
    ASSERT_TRUE(await([&] { return pump() == MPV_EVENT_PLAYBACK_RESTART; }));
    EXPECT_EQ(opens, action == GapAction::Refill ? 1 : 2);
    EXPECT_EQ(playback.phase(), paused ? Phase::Paused : Phase::Playing);
    ASSERT_NE(bridge.active_video(), nullptr);
    EXPECT_EQ(bridge.active_video()->index, action == GapAction::Next ? 2 : 1);
    double position = 0;
    ASSERT_GE(mpv_get_property(mpv, "time-pos", MPV_FORMAT_DOUBLE, &position), 0);
    const int target = action == GapAction::Next ? 0 : action == GapAction::Refill ? 17 : 19;
    EXPECT_NEAR(position, target, 0.5);
    std::int64_t audio = 0;
    ASSERT_GE(mpv_get_property(mpv, "aid", MPV_FORMAT_INT64, &audio), 0);
    EXPECT_EQ(audio, 2);
    EXPECT_EQ(handle.have_piece(lt::piece_index_t{gap}), action == GapAction::Refill);
}

TEST_F(Swarm, SeeksPastUnavailablePieceDuringPlayback) { seek_past_gap(GapAction::Play); }
TEST_F(Swarm, SeeksPastUnavailablePieceWhilePaused) { seek_past_gap(GapAction::Pause); }
TEST_F(Swarm, AvoidsReloadWhenBlockedReadCompletes) { seek_past_gap(GapAction::Refill); }
TEST_F(Swarm, DropsPendingSeekWhenSwitchingEpisodes) { seek_past_gap(GapAction::Next); }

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
