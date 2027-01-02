#pragma once

#include <mpv/client.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace tormpv {

enum class Phase { Opening, Seeking, Paused, Buffering, Playing };

// Runs only on the player event loop. The player and bridge outlive this object.
class TorrentPlayback {
  public:
    explicit TorrentPlayback(mpv_handle* player);
    void process(const mpv_event& event, int waiting_piece);
    Phase phase() const;

  private:
    struct Restart {
        std::int64_t entry;
        std::string position;
        std::string audio;
        std::string subtitles;
    };
    void on_load(std::uint64_t id);
    void retry_seek();

    mpv_handle* player_;
    std::int64_t entry_ = -1;
    bool ready_ = false;
    int blocked_ = -1;
    std::chrono::steady_clock::time_point deadline_{};
    std::optional<Restart> restart_;
};

} // namespace tormpv
