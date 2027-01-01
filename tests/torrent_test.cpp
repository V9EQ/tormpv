#include "cache.hpp"
#include "paths.hpp"
#include "torrent.hpp"

#include <gtest/gtest.h>
#include <libtorrent/address.hpp>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace tormpv::test {
namespace lt = libtorrent;
namespace fs = std::filesystem;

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
    const std::vector<Video> files{{2, "Season 1/Episode 10.mp4", 10},
                                   {4, "Season 1/Episode 2.mkv", 100},
                                   {7, "Season 2/Episode 2.mkv", 100}};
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
} // namespace tormpv::test
