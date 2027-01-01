#pragma once

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>

namespace tormpv {

struct Position {
    int index;
    double seconds;
};

// One checkpoint per source, never a list of reopenable URLs or filenames.
class Resume {
  public:
    Resume(const std::filesystem::path& root, const std::string& identity);
    ~Resume();
    Resume(const Resume&) = delete;
    Resume& operator=(const Resume&) = delete;

    std::optional<Position> position() const { return position_; }
    void update(Position position);
    void finish(int index);
    void flush() noexcept;

  private:
    std::filesystem::path path_;
    std::optional<Position> position_;
    std::chrono::steady_clock::time_point next_save_{};
    bool dirty_ = false;
};

} // namespace tormpv
