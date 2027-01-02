#pragma once

#include "cache.hpp"
#include "torrent.hpp"

#include <gtest/gtest.h>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/torrent_handle.hpp>

#include <chrono>
#include <filesystem>
#include <string>
#include <thread>

namespace tormpv::test {
namespace lt = libtorrent;
namespace fs = std::filesystem;
using std::chrono::milliseconds;
using std::chrono::seconds;

template <class Predicate> bool await(Predicate ready) {
    const auto end = std::chrono::steady_clock::now() + seconds{8};
    while (!ready()) {
        if (std::chrono::steady_clock::now() > end)
            return false;
        std::this_thread::sleep_for(milliseconds{20});
    }
    return true;
}

class Swarm : public ::testing::Test {
  protected:
    Swarm();
    void SetUp() override;
    void write_torrent(lt::create_flags_t mode,
                       const std::string& next = std::string(512 * 1024, 'x'),
                       int piece_size = 16384);
    void limit_upload(int bytes_per_second);
    void start_seed();
    void connect(bool magnet);
    void check_late_seed(bool magnet);
    enum class GapAction { Play, Pause, Refill, Next };
    void seek_past_gap(GapAction action);

    CacheDir root{fs::temp_directory_path()};
    CacheDir cache{root.path()};
    const std::string source;
    std::string movie = std::string(6 * 1024 * 1024 + 51, ' ');
    lt::session seed;
    lt::session client;
    lt::torrent_handle handle;
};
} // namespace tormpv::test
