#include "resume.hpp"
#include "torrent.hpp"

#include <libtorrent/hasher.hpp>

#include <chrono>
#include <cmath>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace tormpv {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

static bool valid(Position p) {
    return p.index >= 0 && std::isfinite(p.seconds) && p.seconds > 0 && p.seconds < 1e9;
}

Resume::Resume(const fs::path& root, const std::string& identity) {
    std::ostringstream name;
    name << libtorrent::hasher256(identity.data(), static_cast<int>(identity.size())).final();
    path_ = root / name.str();
    std::ifstream file(path_);
    Position p{};
    if (file >> p.index >> p.seconds && valid(p) && (file >> std::ws).eof())
        position_ = p;
}

Resume::~Resume() { flush(); }

void Resume::update(Position p) {
    if (!valid(p))
        return;
    position_ = p;
    dirty_ = true;
    if (Clock::now() >= next_save_)
        flush();
}

void Resume::finish(int index) {
    if (position_ && position_->index == index) {
        position_.reset();
        dirty_ = true;
        flush();
    }
}

void Resume::flush() noexcept {
    if (!dirty_)
        return;
    next_save_ = Clock::now() + std::chrono::seconds{5};
    try {
        if (position_) {
            CacheDir staging(path_.parent_path());
            const auto temp = staging.path() / "position";
            std::ofstream file;
            file.exceptions(std::ios::badbit | std::ios::failbit);
            file.open(temp);
            file << std::format("{} {:.3f}\n", position_->index, position_->seconds);
            file.close();
            fs::permissions(temp, fs::perms::owner_read | fs::perms::owner_write);
            fs::rename(temp, path_);
        } else {
            fs::remove(path_);
        }
        dirty_ = false;
    } catch (const std::exception& error) {
        std::cerr << "Cannot save playback position: " << error.what() << '\n';
    }
}

} // namespace tormpv
