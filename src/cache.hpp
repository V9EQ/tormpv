#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>

namespace tormpv {

// A private scratch directory, also used to stage atomic DHT updates.
class CacheDir {
  public:
    explicit CacheDir(const std::filesystem::path& root);
    ~CacheDir();
    CacheDir(const CacheDir&) = delete;
    CacheDir& operator=(const CacheDir&) = delete;
    const std::filesystem::path& path() const { return path_; }

  private:
    std::filesystem::path path_;
};

// Construct before libtorrent: the OS lock must outlive all torrent disk I/O.
class SessionCache {
  public:
    explicit SessionCache(const std::filesystem::path& root);
    ~SessionCache();
    std::filesystem::path path() const { return directory_.path() / "data"; }

  private:
    class Lock;
    static std::filesystem::path reclaim(const std::filesystem::path& root);
    CacheDir directory_;
    std::unique_ptr<Lock> lock_;
};

class CacheError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

inline constexpr std::uintmax_t cache_reserve = 256ULL * 1024 * 1024;
void check_cache_space(const std::filesystem::path& path, std::uintmax_t remaining = 0);

} // namespace tormpv
