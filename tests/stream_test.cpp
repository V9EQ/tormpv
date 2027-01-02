#include "paths.hpp"
#include "status.hpp"
#include "stream.hpp"
#include "swarm.hpp"

#include <libtorrent/address.hpp>
#include <libtorrent/download_priority.hpp>
#include <libtorrent/torrent_status.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <future>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace tormpv::test {
TEST_F(Swarm, ReadsOnlySelectedBytesAcrossUnalignedBoundaries) {
    ASSERT_NO_FATAL_FAILURE(connect(false));
    auto files = videos(*handle.torrent_file());
    ASSERT_EQ(files.size(), 2U);
    const auto file = playlist(files).front();
    ASSERT_EQ(layout(*handle.torrent_file()).file_offset(lt::file_index_t{file.index}), 6);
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
    EXPECT_EQ(handle.piece_priority(lt::piece_index_t{400}), lt::dont_download);
}

TEST_F(Swarm, PromotesColdSeekBeforeTheSeedConnects) {
    ASSERT_NO_FATAL_FAILURE(start_seed());
    auto input = parse_source(source);
    input.save_path = utf8_path(cache.path());
    handle = client.add_torrent(input);
    const auto video = playlist(videos(*input.ti)).front();
    Stream stream(client, handle, video);
    const lt::piece_index_t cold{300};
    ASSERT_FALSE(handle.have_piece(cold));
    ASSERT_EQ(handle.piece_priority(cold), lt::low_priority);
    const auto distant = 300 * 16384 + 7;
    ASSERT_EQ(stream.seek(distant), distant);
    std::array<char, 32768> buffer{};
    std::atomic<int> waiting{-1};
    auto read = std::async(std::launch::async, [&] { return stream.read(buffer, &waiting); });
    EXPECT_TRUE(await([&] { return handle.piece_priority(cold) == lt::top_priority; }));
    EXPECT_EQ(waiting.load(), int(cold));
    const auto progress = [&] {
        return download_progress(*input.ti, video, handle.status(lt::torrent_handle::query_pieces));
    };
    EXPECT_TRUE(progress().starts_with("Downloaded: 0.0 / 6.0 MiB"));
    EXPECT_EQ(handle.piece_priority(lt::piece_index_t{5}), lt::low_priority);
    handle.connect_peer({lt::make_address("127.0.0.1"), seed.listen_port()});
    if (read.wait_for(seconds{8}) != std::future_status::ready)
        stream.cancel();
    const auto n = read.get();
    ASSERT_GT(n, 0);
    EXPECT_EQ(waiting.load(), -1);
    // Piece 300 of 385 falls in column 31 of the 40-column byte map.
    const auto map = progress();
    const auto start = map.find('[');
    ASSERT_NE(start, std::string::npos);
    auto cells = std::string_view(map).substr(start + 1);
    constexpr std::string_view symbols[] = {"·", "▒", "█"};
    for (int i = 0; i < 31; ++i) {
        const auto symbol =
            std::ranges::find_if(symbols, [&](auto s) { return cells.starts_with(s); });
        ASSERT_NE(symbol, std::end(symbols)) << map;
        cells.remove_prefix(symbol->size());
    }
    EXPECT_TRUE(cells.starts_with("▒") || cells.starts_with("█")) << map;
    EXPECT_EQ(std::string_view(buffer.data(), n), std::string_view(movie).substr(distant, n));
    stream.release_window();
    for (const auto priority : handle.get_piece_priorities())
        EXPECT_EQ(priority, lt::dont_download);
}

TEST_F(Swarm, DownloadsActiveVideoBeyondReadAheadWithoutPlayerReads) {
    ASSERT_NO_FATAL_FAILURE(connect(false));
    Stream stream(client, handle, playlist(videos(*handle.torrent_file())).front());
    // A full demuxer cache or paused player should not stop the transfer.
    ASSERT_TRUE(await(
        [&] { return handle.have_piece(lt::piece_index_t{200}) && handle.status().is_finished; }));
    EXPECT_FALSE(handle.have_piece(lt::piece_index_t{400}));
    EXPECT_EQ(handle.piece_priority(lt::piece_index_t{400}), lt::dont_download);
    stream.release_window();
    for (const auto priority : handle.get_piece_priorities())
        EXPECT_EQ(priority, lt::dont_download);
}

TEST_F(Swarm, SwitchesProgressAtASharedEpisodeBoundary) {
    ASSERT_NO_FATAL_FAILURE(connect(false));
    const auto info = handle.torrent_file();
    const auto files = playlist(videos(*info));
    ASSERT_EQ(files.size(), 2U);
    const auto progress = [&](const Video& file) {
        return download_progress(*info, file, handle.status(lt::torrent_handle::query_pieces));
    };
    {
        Stream first(client, handle, files[0]);
        ASSERT_TRUE(await([&] {
            return handle.status({}).is_finished && handle.have_piece(lt::piece_index_t{300});
        }));
        first.release_window();
    }
    const auto complete = progress(files[0]);
    EXPECT_TRUE(complete.starts_with("Downloaded: 6.0 / 6.0 MiB"));
    // Only the last piece of the first episode overlaps the second episode.
    const auto next = progress(files[1]);
    EXPECT_TRUE(next.starts_with("Downloaded: 0.0 / 0.5 MiB\nFile [█·")) << next;
    Stream second(client, handle, files[1]);
    ASSERT_TRUE(await([&] { return handle.status({}).is_seeding; }));
    EXPECT_TRUE(progress(files[1]).starts_with("Downloaded: 0.5 / 0.5 MiB"));
    second.release_window();
    EXPECT_EQ(progress(files[0]), complete);
}

TEST_F(Swarm, ReportsOnlyVerifiedBytesOfTheCurrentVideo) {
    const auto input = parse_source(source);
    const auto file = playlist(videos(*input.ti)).front();
    lt::torrent_status status;
    status.pieces.resize(input.ti->num_pieces(), false);
    status.pieces.set_bit(lt::piece_index_t{400});
    const auto empty = download_progress(*input.ti, file, status);
    EXPECT_TRUE(empty.starts_with("Downloaded: 0.0 / 6.0 MiB"));
    EXPECT_EQ(empty.find("█"), std::string::npos);
    status.pieces.set_bit(lt::piece_index_t{0});
    EXPECT_NE(download_progress(*input.ti, file, status).find("▒"), std::string::npos);
    status.pieces.set_all();
    const auto full = download_progress(*input.ti, file, status);
    EXPECT_TRUE(full.starts_with("Downloaded: 6.0 / 6.0 MiB"));
    EXPECT_NE(full.find("█"), std::string::npos);
    EXPECT_EQ(full.find("·"), std::string::npos);
    EXPECT_EQ(buffering_reason({}, status, -1), "Waiting for peers…");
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
    stream.set_bitrate(std::numeric_limits<double>::max());
    stream.set_bitrate(std::numeric_limits<double>::quiet_NaN());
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

TEST_F(Swarm, ReadsAcrossLargePiecesAndStopsAtSharedTail) {
    constexpr int size = 16 * 1024 * 1024;
    movie.resize(size + 1024, 'z');
    movie.replace(size - 6, 4, "next");
    write_torrent(lt::create_torrent::v1_only, std::string(size, 'x'), size);
    ASSERT_NO_FATAL_FAILURE(connect(false));
    ASSERT_EQ(handle.torrent_file()->piece_length(), size);
    Stream stream(client, handle, playlist(videos(*handle.torrent_file())).front());
    ASSERT_TRUE(await([&] { return handle.status({}).is_finished; }));
    ASSERT_EQ(stream.seek(size - 10), size - 10);
    std::array<char, 2048> buffer{};
    ASSERT_EQ(stream.read(buffer), 4);
    ASSERT_EQ(stream.read(buffer), 1030);
    EXPECT_EQ(std::string_view(buffer.data(), 1030), std::string_view(movie).substr(size - 6));
    EXPECT_EQ(stream.read(buffer), 0);
    EXPECT_FALSE(handle.have_piece(lt::piece_index_t{2}));
}

TEST_F(Swarm, ReportsHashFailureAndReadsVerifiedReplacement) {
    ASSERT_NO_FATAL_FAILURE(start_seed());
    auto input = parse_source(source);
    input.save_path = utf8_path(cache.path());
    handle = client.add_torrent(input);
    Diagnostics diagnostics;
    Stream stream(client, handle, playlist(videos(*input.ti)).front(), &diagnostics);
    ASSERT_TRUE(await([&] { return handle.status({}).state == lt::torrent_status::downloading; }));
    std::array<char, 100> buffer{};
    auto read = std::async(std::launch::async, [&] { return stream.read(buffer); });
    handle.add_piece(lt::piece_index_t{0}, std::vector<char>(input.ti->piece_length(), 'x'));
    EXPECT_TRUE(await([&] { return diagnostics.summary() == "Hash failures: 1"; }));
    EXPECT_FALSE(handle.have_piece(lt::piece_index_t{0}));
    handle.connect_peer({lt::make_address("127.0.0.1"), seed.listen_port()});
    if (read.wait_for(seconds{8}) != std::future_status::ready)
        stream.cancel();
    ASSERT_EQ(read.get(), 100);
    EXPECT_EQ(std::string_view(buffer.data(), buffer.size()),
              std::string_view(movie).substr(0, 100));
    EXPECT_EQ(diagnostics.summary(), "Hash failures: 1");
}

TEST_F(Swarm, ReadsV2Torrent) {
    write_torrent(lt::create_torrent::v2_only);
    ASSERT_NO_FATAL_FAILURE(connect(false));
    Stream stream(client, handle, playlist(videos(*handle.torrent_file())).front());
    std::array<char, 100> buffer{};
    ASSERT_EQ(stream.read(buffer), 100);
    EXPECT_EQ(std::string_view(buffer.data(), 100), std::string_view(movie).substr(0, 100));
}

TEST_F(Swarm, RejectsMismatchedFileBoundsBeforeScheduling) {
    auto input = parse_source(source);
    input.save_path = utf8_path(cache.path());
    handle = client.add_torrent(input);
    auto video = videos(*input.ti).front();
    ++video.size;
    EXPECT_THROW(Stream(client, handle, video), std::invalid_argument);
    video.index = input.ti->num_files();
    EXPECT_THROW(Stream(client, handle, video), std::invalid_argument);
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

TEST_F(Swarm, CancellationFlagOutlivesClosedStream) {
    auto input = parse_source(source);
    input.save_path = utf8_path(cache.path());
    handle = client.add_torrent(input);
    const auto video = playlist(videos(*input.ti)).front();
    std::atomic<bool> cancelled = false;
    std::array<char, 8> buffer{};
    {
        Stream stream(client, handle, video, nullptr, &cancelled);
        auto read = std::async(std::launch::async, [&] { return stream.read(buffer); });
        EXPECT_EQ(read.wait_for(milliseconds{100}), std::future_status::timeout);
        cancelled = true;
        if (read.wait_for(seconds{1}) != std::future_status::ready) {
            stream.cancel();
            FAIL() << "External cancellation did not interrupt the reader";
        }
        EXPECT_EQ(read.get(), -1);
        EXPECT_EQ(stream.seek(0), -1);
        stream.release_window();
    }
    // A late mpv cancel notification must not need a live Stream.
    cancelled = true;
    cancelled = false;
    Stream next(client, handle, video, nullptr, &cancelled);
    EXPECT_EQ(next.seek(0), 0);
}

TEST_F(Swarm, ReopensSamePieceAfterCancellingBlockedRead) {
    ASSERT_NO_FATAL_FAILURE(start_seed());
    auto input = parse_source(source);
    input.save_path = utf8_path(cache.path());
    handle = client.add_torrent(input);
    const auto video = playlist(videos(*input.ti)).front();
    std::array<char, 100> buffer{};
    {
        Stream first(client, handle, video);
        auto read = std::async(std::launch::async, [&] { return first.read(buffer); });
        EXPECT_EQ(read.wait_for(milliseconds{200}), std::future_status::timeout);
        first.cancel();
        EXPECT_EQ(read.get(), -1);
        first.release_window();
    }
    Stream reopened(client, handle, video);
    handle.connect_peer({lt::make_address("127.0.0.1"), seed.listen_port()});
    ASSERT_EQ(reopened.read(buffer), 100);
    EXPECT_EQ(std::string_view(buffer.data(), 100), std::string_view(movie).substr(0, 100));
}
} // namespace tormpv::test
