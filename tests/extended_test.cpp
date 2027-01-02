#include "bridge.hpp"
#include "paths.hpp"
#include "playback.hpp"
#include "player.hpp"
#include "swarm.hpp"

#include <libtorrent/address.hpp>
#include <libtorrent/torrent_status.hpp>

#include <sys/resource.h>

#include <algorithm>
#include <array>
#include <ctime>
#include <format>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <optional>
#include <random>
#include <stdexcept>
#include <string_view>

namespace tormpv::test {
namespace {
using Clock = std::chrono::steady_clock;

long rss_kib() {
    std::ifstream status("/proc/self/status");
    std::string key;
    long value = 0;
    while (status >> key) {
        if (key == "VmRSS:" && status >> value)
            return value;
        std::getline(status, key);
    }
    throw std::runtime_error("cannot read VmRSS");
}

// Exercise the actual headless player and bridge. Pause at the first frame so
// each command can be paired with its own seek/load and restart events.
class Playback {
  public:
    Playback(lt::session& client, const lt::torrent_handle& handle, const Options& options)
        : bridge(client, handle, *handle.torrent_file(), options.file),
          player(create_player(options, true)) {
        check(mpv_set_property_string(player.get(), "pause", "yes"));
        check(bridge.load(player.get()));
        wait_for(MPV_EVENT_FILE_LOADED);
        wait_for(MPV_EVENT_PLAYBACK_RESTART);
    }

    void wait_for(mpv_event_id expected) {
        const auto deadline = Clock::now() + seconds{12};
        while (Clock::now() < deadline) {
            const auto* event = mpv_wait_event(player.get(), 0.1);
            bridge.check_error();
            if (event->event_id == expected)
                return;
            if (event->event_id == MPV_EVENT_END_FILE) {
                const auto& end = *static_cast<mpv_event_end_file*>(event->data);
                if (end.reason == MPV_END_FILE_REASON_ERROR)
                    check(end.error);
            }
            if (event->event_id == MPV_EVENT_SHUTDOWN)
                throw std::runtime_error("unexpected player shutdown");
        }
        throw std::runtime_error(std::string("timeout waiting for ") + mpv_event_name(expected));
    }

    void command(const char* name, const char* value, const char* flag = nullptr) {
        const char* args[] = {name, value, flag, nullptr};
        check(mpv_command(player.get(), args));
    }

    double position() const {
        double value = 0;
        check(mpv_get_property(player.get(), "time-pos", MPV_FORMAT_DOUBLE, &value));
        return value;
    }

    Bridge bridge;
    Player player;

  private:
    static void check(int result) {
        if (result < 0)
            throw std::runtime_error(mpv_error_string(result));
    }
};

class Stress : public Swarm {
  protected:
    Options options{.source = source, .file = 1, .headless = true};
    void cache_profile(const char* name, bool initial, const char* wait, bool capped = false);

    // Background downloads are not sequential. Do not time an already cached
    // piece, an outstanding request, the urgent window or the prefetched tail.
    lt::piece_index_t cold_piece() const {
        const auto priorities = handle.get_piece_priorities();
        const auto pending = handle.get_download_queue();
        const auto status = handle.status(lt::torrent_handle::query_pieces);
        for (int i = 0; i < status.pieces.size(); ++i) {
            const lt::piece_index_t piece{i};
            if (priorities.at(i) == lt::low_priority && !status.pieces[piece] &&
                std::ranges::find(pending, piece, &lt::partial_piece_info::piece_index) ==
                    pending.end())
                return piece;
        }
        throw std::runtime_error("no cold piece left in the active video");
    }

    std::int64_t offset_of(lt::piece_index_t piece) const {
        const auto info = handle.torrent_file();
        const auto start = layout(*info).file_offset(lt::file_index_t{options.file.value()});
        return std::int64_t{int(piece)} * info->piece_length() - start;
    }

    void SetUp() override {
        std::ifstream clip(FIXTURE_PATH, std::ios::binary);
        ASSERT_TRUE(clip);
        movie.assign(std::istreambuf_iterator<char>(clip), {});
        ASSERT_GT(movie.size(), 5U * 1024 * 1024);
        write_torrent(lt::create_torrent::v1_only, movie);
    }
};

TEST_F(Stress, RandomSeeksReturnExactBytes) {
    ASSERT_NO_FATAL_FAILURE(connect(false));
    Stream stream(client, handle, playlist(videos(*handle.torrent_file())).front());
    std::mt19937 rng(0x746f72);
    std::uniform_int_distribution<std::int64_t> offset(0, stream.size() - 1);
    std::array<char, 4096> bytes{};
    for (int i = 0; i < 500; ++i) {
        const auto pos = offset(rng);
        SCOPED_TRACE(pos);
        ASSERT_EQ(stream.seek(pos), pos);
        const auto count = stream.read(bytes);
        ASSERT_GT(count, 0);
        ASSERT_EQ(std::string_view(bytes.data(), count),
                  std::string_view(movie).substr(pos, count));
    }
    stream.release_window();
}

TEST_F(Stress, AlternatesEpisodes) {
    ASSERT_NO_FATAL_FAILURE(connect(false));
    options.file.reset();
    Playback playback(client, handle, options);
    for (int i = 0; i < 100; ++i) {
        SCOPED_TRACE(i);
        playback.command(i % 2 ? "playlist-prev" : "playlist-next", "force");
        playback.wait_for(MPV_EVENT_FILE_LOADED);
        playback.wait_for(MPV_EVENT_PLAYBACK_RESTART);
        const auto* active = playback.bridge.active_video();
        ASSERT_NE(active, nullptr);
        ASSERT_EQ(active->index, i % 2 ? 1 : 2);
    }
}

TEST_F(Stress, RepeatedPlayerShutdown) {
    ASSERT_NO_FATAL_FAILURE(connect(false));
    for (int i = 0; i < 25; ++i) {
        SCOPED_TRACE(i);
        ASSERT_NO_THROW(play(options, &client, handle));
        for (const auto priority : handle.get_piece_priorities())
            ASSERT_EQ(priority, lt::dont_download);
    }
}

TEST_F(Stress, ReconnectsDuringColdReads) {
    limit_upload(512 * 1024);
    ASSERT_NO_FATAL_FAILURE(connect(false));
    Stream stream(client, handle, playlist(videos(*handle.torrent_file())).front());
    std::array<char, 256> bytes{};
    ASSERT_EQ(stream.read(bytes), 256);
    for (int i = 0; i < 3; ++i) {
        SCOPED_TRACE(i);
        handle.clear_peers();
        ASSERT_TRUE(await([&] { return handle.status({}).num_peers == 0; }));
        const auto pos = offset_of(cold_piece());
        ASSERT_EQ(stream.seek(pos), pos);
        auto pending = std::async(std::launch::async, [&] { return stream.read(bytes); });
        EXPECT_EQ(pending.wait_for(milliseconds{250}), std::future_status::timeout);
        handle.connect_peer({lt::make_address("127.0.0.1"), seed.listen_port()});
        if (pending.wait_for(seconds{10}) != std::future_status::ready)
            stream.cancel();
        ASSERT_EQ(pending.get(), 256);
        EXPECT_EQ(std::string_view(bytes.data(), bytes.size()),
                  std::string_view(movie).substr(pos, bytes.size()));
    }
    stream.release_window();
}

TEST_F(Stress, SustainedPlayback) {
    ASSERT_NO_FATAL_FAILURE(connect(false));
    Playback playback(client, handle, options);
    playback.command("set", "untimed", "no");
    playback.command("set", "loop-file", "inf");
    playback.command("set", "pause", "no");
    const auto start = Clock::now();
    long baseline = 0;
    long peak = 0;
    int loops = 0;
    double previous = 0;
    while (Clock::now() - start < seconds{120}) {
        std::this_thread::sleep_for(seconds{2});
        playback.bridge.check_error();
        const auto current = playback.position();
        ASSERT_NE(current, previous) << "Playback stopped advancing";
        if (current < previous)
            ++loops;
        previous = current;
        // Sample only once the demuxer and decoder have played one complete loop.
        if (loops > 0) {
            const auto rss = rss_kib();
            if (!baseline)
                baseline = rss;
            peak = std::max(peak, rss);
        }
    }
    ASSERT_GE(loops, 3);
    std::cout << "RSS after warm-up: " << baseline << " KiB, peak: " << peak << " KiB\n";
    EXPECT_LT(peak - baseline, 64 * 1024);
}

using Benchmark = Stress;

void metric(const char* name, double value) {
    std::cout << std::format("METRIC {} {:.3f}\n", name, value);
}

double elapsed_ms(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

TEST_F(Benchmark, FirstFrameAndCachedSeeks) {
    ASSERT_NO_FATAL_FAILURE(connect(false));
    // Start after adding the torrent, before enabling any video pieces.
    ASSERT_EQ(handle.status({}).total_payload_download, 0);
    const auto start = Clock::now();
    Playback playback(client, handle, options);
    metric("first_playback_restart_ms", elapsed_ms(start));
    ASSERT_TRUE(await([&] { return handle.status({}).is_finished; }));

    std::array<double, 50> samples{};
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const int target = 1 + (i * 13) % 22;
        const auto timestamp = std::to_string(target);
        const auto seek = Clock::now();
        playback.command("seek", timestamp.c_str(), "absolute+exact");
        playback.wait_for(MPV_EVENT_SEEK);
        playback.wait_for(MPV_EVENT_PLAYBACK_RESTART);
        samples[i] = elapsed_ms(seek);
        ASSERT_NEAR(playback.position(), target, 1.0 / 24);
    }
    std::ranges::sort(samples);
    metric("cached_seek_p50_ms", samples[24]);
    metric("cached_seek_p95_ms", samples[47]);
}

TEST_F(Benchmark, ColdStreamSeek) {
    limit_upload(1024 * 1024);
    ASSERT_NO_FATAL_FAILURE(connect(false));
    const auto info = handle.torrent_file();
    Stream stream(client, handle, playlist(videos(*info)).front());
    std::array<char, 4096> buffer{};
    ASSERT_EQ(stream.read(buffer), 4096);
    const auto target = cold_piece();
    const auto offset = offset_of(target);
    ASSERT_EQ(handle.piece_priority(target), lt::low_priority);
    const auto before = handle.status(lt::torrent_handle::query_pieces);
    ASSERT_FALSE(before.pieces[target]);
    const auto start = Clock::now();
    ASSERT_EQ(stream.seek(offset), offset);
    ASSERT_EQ(stream.read(buffer), 4096);
    const auto duration = elapsed_ms(start);
    const auto after = handle.status(lt::torrent_handle::query_pieces);
    ASSERT_TRUE(after.pieces[target]);
    ASSERT_EQ(std::string_view(buffer.data(), buffer.size()),
              std::string_view(movie).substr(offset, buffer.size()));
    // Data verified behind the new position can include in-flight requests.
    // It's not necessarily wasted: this session can still seek backwards.
    std::int64_t behind = 0;
    for (lt::piece_index_t i{0}; i < target; ++i) {
        if (!before.pieces[i] && after.pieces[i])
            behind += info->piece_size(i);
    }
    metric("cold_seek_to_verified_read_ms", duration);
    metric("seek_payload_bytes", after.total_payload_download - before.total_payload_download);
    metric("seek_new_verified_behind_bytes", behind);
    stream.release_window();
}

// Replay the same delivery schedule for every profile. Rate-limiting a seed
// alone leaves different holes in the file on every run, masking mpv's effect.
void Stress::cache_profile(const char* name, bool initial, const char* wait, bool capped) {
    auto input = parse_source(source);
    input.save_path = utf8_path(cache.path());
    handle = client.add_torrent(input);
    ASSERT_TRUE(await([&] { return handle.status({}).state == lt::torrent_status::finished; }));
    const auto payload = "prefix" + movie + movie;
    const auto size = input.ti->piece_length();
    const int last = int(input.ti->map_file(lt::file_index_t{1}, movie.size() - 1, 1).piece);
    int next = 0;
    Bridge bridge(client, handle, *handle.torrent_file(), options.file);
    auto player = create_player(options, true);
    auto* mpv = player.get();
    TorrentPlayback playback(mpv);
    ASSERT_GE(mpv_set_property_string(mpv, "untimed", "no"), 0);
    ASSERT_GE(mpv_set_property_string(mpv, "cache-pause-initial", initial ? "yes" : "no"), 0);
    ASSERT_GE(mpv_set_property_string(mpv, "cache-pause-wait", wait), 0);
    if (capped) {
        ASSERT_GE(mpv_set_property_string(mpv, "cache-secs", "5"), 0);
    }
    const auto start = Clock::now();
    ASSERT_GE(bridge.load(mpv), 0);
    double first_frame = -1;
    double stalled_ms = 0;
    int stalls = 0;
    std::optional<Clock::time_point> stall, seek;
    while (Clock::now() - start < seconds{24}) {
        auto* event = mpv_wait_event(mpv, 0.05);
        bridge.check_error();
        playback.process(*event, bridge.waiting_piece());
        ASSERT_NE(event->event_id, MPV_EVENT_END_FILE);
        const auto elapsed = Clock::now() - start;
        // 512 KiB up front, then 256 KiB/s for 3s, 32 KiB/s for 6s and
        // 1 MiB/s until complete. Pieces still go through libtorrent verification.
        const double t = std::chrono::duration<double>(elapsed).count();
        const int available = 32 + int(16 * std::min(t, 3.0) + 2 * std::clamp(t - 3, 0.0, 6.0) +
                                       64 * std::max(t - 9, 0.0));
        while (next < available && next <= last) {
            handle.add_piece(lt::piece_index_t{next}, payload.data() + next * size);
            ++next;
        }
        if (seek) {
            if (event->event_id != MPV_EVENT_PLAYBACK_RESTART)
                continue;
            const auto seek_ms = elapsed_ms(*seek);
            rusage usage{};
            ASSERT_EQ(getrusage(RUSAGE_SELF, &usage), 0);
            auto report = [&](const char* key, double value) {
                metric(std::format("cache_{}_{}", name, key).c_str(), value);
            };
            report("start_ms", first_frame);
            report("stalls", stalls);
            report("stalled_ms", stalled_ms);
            report("seek_ms", seek_ms);
            report("peak_rss_kib", usage.ru_maxrss);
            return;
        }
        // PLAYBACK_RESTART may precede the end of initial cache buffering.
        if (first_frame < 0) {
            double position = 0;
            if (mpv_get_property(mpv, "time-pos", MPV_FORMAT_DOUBLE, &position) >= 0 &&
                position > 0)
                first_frame = elapsed_ms(start);
            continue;
        }
        if (playback.phase() == Phase::Buffering) {
            if (!stall) {
                stall = Clock::now();
                ++stalls;
            }
        } else if (stall) {
            stalled_ms += elapsed_ms(*stall);
            stall.reset();
        }
        if (elapsed >= seconds{14} && !stall && handle.status({}).is_finished) {
            seek = Clock::now();
            const char* command[] = {"seek", "18", "absolute+exact", nullptr};
            ASSERT_GE(mpv_command(mpv, command), 0);
        }
    }
    FAIL() << "Timed out measuring cache profile " << name;
}

TEST_F(Benchmark, CacheDefault) { cache_profile("default", false, "1"); }
TEST_F(Benchmark, CacheRefill) { cache_profile("refill", false, "3"); }
TEST_F(Benchmark, CacheInitial) { cache_profile("initial", true, "3"); }
TEST_F(Benchmark, CacheCapped) { cache_profile("capped", true, "3", true); }

TEST_F(Benchmark, HeadlessDecode) {
    ASSERT_NO_FATAL_FAILURE(connect(false));
    const auto start = Clock::now();
    const auto cpu = std::clock();
    ASSERT_NO_THROW(play(options, &client, handle));
    const auto cpu_ms = 1000.0 * (std::clock() - cpu) / CLOCKS_PER_SEC;
    const auto wall_ms = elapsed_ms(start);
    rusage usage{};
    ASSERT_EQ(getrusage(RUSAGE_SELF, &usage), 0);
    metric("decode_wall_ms", wall_ms);
    metric("process_cpu_ms", cpu_ms);
    metric("process_cpu_percent", 100 * cpu_ms / wall_ms);
    metric("process_peak_rss_kib", usage.ru_maxrss);
}
} // namespace
} // namespace tormpv::test
