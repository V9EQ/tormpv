#include "player.hpp"
#include "swarm.hpp"

#include <libtorrent/torrent_status.hpp>

#include <net/if.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <unistd.h>

#include <fstream>
#include <future>
#include <string_view>

namespace tormpv::test {
namespace {
int configure_loopback(bool up) {
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    ifreq request{};
    std::string_view("lo").copy(request.ifr_name, IFNAMSIZ);
    request.ifr_flags = up ? IFF_UP : 0;
    int result = ioctl(fd, SIOCSIFFLAGS, &request);
    if (!up && result == 0) {
        // Taking a link down alone leaves its IPv4 address assigned on Linux.
        request.ifr_addr.sa_family = AF_INET;
        result = ioctl(fd, SIOCSIFADDR, &request);
    }
    close(fd);
    return result;
}

class Isolated : public Swarm {
  protected:
    // Run in a dedicated test process, before either libtorrent session exists.
    static inline bool isolated = false;
    static void SetUpTestSuite() {
        const auto uid = getuid();
        const auto gid = getgid();
        if (unshare(CLONE_NEWUSER | CLONE_NEWNET | CLONE_NEWNS) != 0)
            return;
        // tmpfs needs both IDs mapped to create the torrent part file.
        ASSERT_TRUE(std::ofstream("/proc/self/uid_map") << "0 " << uid << " 1\n" << std::flush);
        ASSERT_TRUE(std::ofstream("/proc/self/setgroups") << "deny\n" << std::flush);
        ASSERT_TRUE(std::ofstream("/proc/self/gid_map") << "0 " << gid << " 1\n" << std::flush);
        ASSERT_EQ(mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr), 0);
        ASSERT_EQ(configure_loopback(true), 0);
        isolated = true;
    }

    void SetUp() override {
        if (!isolated)
            GTEST_SKIP() << "Private user, network and mount namespaces unavailable";
        // A seekable, uncompressed clip long enough to interrupt during transfer.
        movie = "YUV4MPEG2 W320 H180 F24:1 Ip A1:1 C420\n";
        for (int i = 0; i < 72; ++i) {
            movie += "FRAME\n";
            movie.append(320 * 180 * 3 / 2, char(i));
        }
        write_torrent(lt::create_torrent::v1_only);
        limit_upload(1024 * 1024);
    }

    void start_playback() {
        ASSERT_NO_FATAL_FAILURE(connect(false));
        playback = std::async(std::launch::async, [this] {
            Options options{
                .source = source, .file = 1, .headless = true, .network = {"127.0.0.1"}};
            play(options, &client, handle);
        });
        ASSERT_TRUE(await([&] {
            return playback.wait_for(seconds{0}) == std::future_status::ready ||
                   handle.status({}).total_payload_download >= 3 * 1024 * 1024;
        }));
        if (playback.wait_for(seconds{0}) == std::future_status::ready) {
            playback.get();
            FAIL() << "Playback ended before the interruption";
        }
        ASSERT_FALSE(handle.status({}).is_finished);
    }

    void TearDown() override {
        if (playback.valid()) {
            interrupted = 1;
            playback.wait();
            interrupted = 0;
        }
        if (mounted) {
            EXPECT_EQ(umount2(cache.path().c_str(), MNT_DETACH), 0);
        }
    }

    std::future<void> playback;
    bool mounted = false;
};

TEST_F(Isolated, StopsWhenOtherWritesConsumeTheCacheReserve) {
    ASSERT_EQ(mount("tmpfs", cache.path().c_str(), "tmpfs", MS_NOSUID | MS_NODEV, "size=264m"), 0);
    mounted = true;
    ASSERT_NO_FATAL_FAILURE(start_playback());
    ASSERT_GE(fs::space(cache.path()).available, cache_reserve);
    // Cross the reserve with real allocated pages, not a sparse resize or a host disk write.
    std::ofstream other(cache.path() / "other", std::ios::binary);
    other << std::string(9 * 1024 * 1024, 'x');
    other.close();
    ASSERT_TRUE(other);
    ASSERT_LT(fs::space(cache.path()).available, cache_reserve);
    ASSERT_EQ(playback.wait_for(seconds{4}), std::future_status::ready);
    try {
        playback.get();
        FAIL() << "Playback ignored low disk space";
    } catch (const CacheError& error) {
        EXPECT_TRUE(std::string_view(error.what()).starts_with("Low disk space:")) << error.what();
        EXPECT_TRUE(handle.status({}).flags & lt::torrent_flags::paused);
    }
}

TEST_F(Isolated, StopsWhenTheBoundInterfaceDisappears) {
    ASSERT_NO_FATAL_FAILURE(start_playback());
    ASSERT_TRUE(client.is_listening());
    ASSERT_EQ(configure_loopback(false), 0);
    // Trigger libtorrent's interface rescan without waiting for platform notifications.
    client.reopen_network_sockets();
    ASSERT_EQ(playback.wait_for(seconds{4}), std::future_status::ready);
    try {
        playback.get();
        FAIL() << "Playback ignored a lost interface";
    } catch (const std::runtime_error& error) {
        EXPECT_STREQ(error.what(), "cannot bind torrent interface: 127.0.0.1");
        EXPECT_FALSE(client.is_listening());
    }
}
} // namespace
} // namespace tormpv::test
