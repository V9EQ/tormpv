#include "cache.hpp"
#include "paths.hpp"
#include "status.hpp"

#include <gtest/gtest.h>
#include <libtorrent/torrent_flags.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>

namespace tormpv::test {
namespace fs = std::filesystem;
namespace lt = libtorrent;

TEST(Cache, ReclaimsOnlyUnlockedSessionsInTheSelectedRoot) {
    CacheDir root(fs::temp_directory_path());
    const auto selected = root.path() / native_path("Série 02 - 日本語");
    SessionCache active(selected);
    std::ofstream(active.path() / "video") << "playing";
    const auto stale = selected / "session-123456";
    fs::create_directories(stale / "data");
    std::ofstream(stale / ".tormpv-session-v1.lock");
    std::ofstream(stale / "data/part") << "abandoned";
    const auto legacy = selected / "session-legacy";
    fs::create_directories(legacy / "data");
    std::ofstream(legacy / "data/keep") << "unknown";
    std::ofstream(selected / "dht.dat") << "persistent";
    SessionCache other(root.path());
    ASSERT_TRUE(fs::exists(stale));
    SessionCache next(selected);
    EXPECT_FALSE(fs::exists(stale));
    EXPECT_TRUE(fs::exists(active.path() / "video"));
    EXPECT_TRUE(fs::exists(legacy / "data/keep"));
    EXPECT_TRUE(fs::exists(selected / "dht.dat"));
    EXPECT_NE(next.path(), active.path());
}

TEST(Cache, RecoversAfterAProcessExitsWithoutDestructors) {
    // Windows re-executes the test instead of forking. Pass only the generated
    // ASCII directory name so the child also works with a Unicode temp path.
    constexpr auto key = "TORMPV_TEST_CRASH_DIR";
    std::optional<CacheDir> root;
    if (!std::getenv(key)) {
        root.emplace(fs::temp_directory_path());
        const auto name = root->path().filename().string();
#ifdef _WIN32
        ASSERT_EQ(_putenv_s(key, name.c_str()), 0);
#else
        ASSERT_EQ(setenv(key, name.c_str(), 1), 0);
#endif
    }
    EXPECT_EXIT(
        {
            const fs::path name = std::getenv(key);
            const auto cache = fs::temp_directory_path() / name / "crash-test";
            // Never run recovery on pre-existing contents supplied via the environment.
            if (name != name.filename() || !name.string().starts_with("session-") ||
                !fs::create_directory(cache))
                std::_Exit(1);
            SessionCache session(cache);
            std::ofstream(session.path() / "partial") << "data";
            std::_Exit(42);
        },
        ::testing::ExitedWithCode(42), "");
    ASSERT_TRUE(root);
#ifdef _WIN32
    _putenv_s(key, "");
#else
    unsetenv(key);
#endif
    const auto cache = root->path() / "crash-test";
    ASSERT_FALSE(fs::is_empty(cache));
    const auto abandoned = fs::directory_iterator(cache)->path();
    ASSERT_TRUE(fs::exists(abandoned / "data/partial"));
    SessionCache next(cache);
    EXPECT_FALSE(fs::exists(abandoned));
}

#ifndef _WIN32
TEST(Cache, SkipsSymlinkedSessionsDataAndLocks) {
    CacheDir root(fs::temp_directory_path());
    CacheDir outside(fs::temp_directory_path());
    fs::create_directories(outside.path() / "data");
    std::ofstream(outside.path() / ".tormpv-session-v1.lock");
    std::ofstream(outside.path() / "data/keep");
    fs::create_directory_symlink(outside.path(), root.path() / "session-abcdef");
    const auto linked = root.path() / "session-123456";
    fs::create_directory(linked);
    fs::create_directory_symlink(outside.path() / "data", linked / "data");
    std::ofstream(linked / ".tormpv-session-v1.lock");
    const auto spoof = root.path() / "session-654321";
    fs::create_directories(spoof / "data");
    fs::create_symlink(outside.path() / ".tormpv-session-v1.lock",
                       spoof / ".tormpv-session-v1.lock");
    SessionCache session(root.path());
    EXPECT_TRUE(fs::exists(outside.path() / "data/keep"));
    EXPECT_TRUE(fs::is_symlink(linked / "data"));
    EXPECT_TRUE(fs::exists(spoof / "data"));
}
#endif

TEST(Cache, RejectsOversizedDownloadsAndStorageFailures) {
    CacheDir root(fs::temp_directory_path());
    EXPECT_THROW(check_cache_space(root.path(), std::numeric_limits<std::uintmax_t>::max()),
                 CacheError);
    lt::torrent_status status;
    status.save_path = utf8_path(root.path() / "missing");
    EXPECT_THROW(check_storage(status), CacheError);
    status.is_finished = true;
    EXPECT_NO_THROW(check_storage(status));
    status.flags |= lt::torrent_flags::upload_mode;
    EXPECT_THROW(check_storage(status), CacheError);
}
} // namespace tormpv::test
