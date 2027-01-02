#include "cache.hpp"
#include "paths.hpp"

#include <cerrno>
#include <filesystem>
#include <format>
#include <iostream>
#include <limits>
#include <system_error>
#ifdef _WIN32
#include <random>
#include <windows.h>
#else
#include <fcntl.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace tormpv {
namespace fs = std::filesystem;

CacheDir::CacheDir(const fs::path& root) {
    fs::create_directories(root);
#ifdef _WIN32
    // Create atomically and inherit the selected cache directory's ACL.
    std::random_device random;
    for (int attempt = 0; attempt < 32; ++attempt) {
        path_ = fs::absolute(root) /
                ("session-" + std::to_string(random()) + "-" + std::to_string(random()));
        if (fs::create_directory(path_))
            return;
    }
    throw std::runtime_error("cannot allocate a unique session directory");
#else
    auto name = (fs::absolute(root) / "session-XXXXXX").string();
    if (!mkdtemp(name.data()))
        throw std::system_error(errno, std::generic_category(), "creating cache directory");
    path_ = name;
#endif
}

CacheDir::~CacheDir() {
    std::error_code ec;
    fs::remove_all(path_, ec);
    if (ec)
        std::cerr << "Cannot remove " << path_ << ": " << ec.message() << '\n';
}

namespace {
constexpr auto marker = ".tormpv-session-v1.lock";

bool plain_directory(const fs::path& path) {
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) &&
           !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    struct stat info = {};
    return lstat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode) && info.st_uid == geteuid();
#endif
}
} // namespace

// The marker lives outside libtorrent's save path. Never create a missing marker
// during recovery: an unmarked directory may belong to a user or an older player.
class SessionCache::Lock {
  public:
    Lock(const fs::path& directory, bool create) {
        const auto file = directory / marker;
#ifdef _WIN32
        handle_ =
            CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                        create ? CREATE_NEW : OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            if (create)
                throw std::system_error(GetLastError(), std::system_category(), "locking cache");
            return;
        }
        BY_HANDLE_FILE_INFORMATION info{};
        locked = GetFileInformationByHandle(handle_, &info) &&
                 !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                 info.nNumberOfLinks == 1 && info.nFileSizeHigh == 0 && info.nFileSizeLow == 0;
#else
        const int flags = O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
        fd_ = open(file.c_str(), flags | (create ? O_CREAT | O_EXCL : 0), 0600);
        if (fd_ < 0) {
            if (create)
                throw std::system_error(errno, std::generic_category(), "opening cache lock");
            return;
        }
        struct stat info = {};
        locked = fstat(fd_, &info) == 0 && S_ISREG(info.st_mode) && info.st_uid == geteuid() &&
                 info.st_nlink == 1 && info.st_size == 0 && flock(fd_, LOCK_EX | LOCK_NB) == 0;
#endif
    }

    ~Lock() {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE)
            CloseHandle(handle_);
#else
        if (fd_ >= 0)
            close(fd_);
#endif
    }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    bool locked = false;

  private:
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
};

fs::path SessionCache::reclaim(const fs::path& root) {
    std::error_code scan;
    const auto prefix = fs::path("session-").native();
    for (fs::directory_iterator it(root, scan), end; !scan && it != end; it.increment(scan)) {
        const auto& dir = it->path();
        if (!dir.filename().native().starts_with(prefix) || !plain_directory(dir))
            continue;
        const auto data = dir / "data";
        if (!plain_directory(data))
            continue;
        std::error_code ec;
        {
            Lock lock(dir, false);
            if (!lock.locked)
                continue;
            fs::remove_all(data, ec);
            if (ec) {
                std::cerr << "Cannot reclaim " << data << ": " << ec.message() << '\n';
                continue;
            }
        }
        // Windows cannot unlink an exclusively open file. Never recursively
        // remove the parent: leave any unrelated contents alone.
        fs::remove(dir / marker, ec);
        fs::remove(dir, ec);
    }
    return root;
}

SessionCache::SessionCache(const fs::path& root)
    : directory_(reclaim(root)), lock_(std::make_unique<Lock>(directory_.path(), true)) {
    if (!lock_->locked)
        throw CacheError("Cannot lock the cache. Choose a local disk with --cache-dir.");
    // Publish the data directory only after acquiring the lock.
    if (!fs::create_directory(path()))
        throw CacheError("Cannot create the torrent data directory");
}

SessionCache::~SessionCache() = default;

void check_cache_space(const fs::path& path, std::uintmax_t remaining) {
    std::error_code ec;
    const auto available = fs::space(path, ec).available;
    if (ec || available == std::numeric_limits<std::uintmax_t>::max())
        throw CacheError("Cannot check free space in " + utf8_path(path) + ". Check --cache-dir.");
    constexpr auto mib = 1024 * 1024;
    if (available < cache_reserve)
        throw CacheError(std::format(
            "Low disk space: less than {} MiB free. Choose another disk with --cache-dir.",
            cache_reserve / mib));
    if (remaining > available - cache_reserve)
        throw CacheError(std::format(
            "Insufficient cache space: {} MiB available, {} MiB to download plus a {} MiB reserve. "
            "Free space or choose another disk with --cache-dir.",
            available / mib, remaining / mib + (remaining % mib != 0), cache_reserve / mib));
}

} // namespace tormpv
