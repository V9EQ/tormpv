#include "paths.hpp"

#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

namespace tormpv {
namespace fs = std::filesystem;

fs::path native_path(std::string_view utf8) {
    return fs::path(std::u8string(utf8.begin(), utf8.end()));
}

std::string utf8_path(const fs::path& path) {
    const auto bytes = path.u8string();
    return {bytes.begin(), bytes.end()};
}

fs::path app_path(Directory directory) {
#ifdef _WIN32
    const auto* root = _wgetenv(directory == Directory::Config ? L"APPDATA" : L"LOCALAPPDATA");
    if (!root || !fs::path(root).is_absolute())
        throw std::runtime_error("Windows application data directory is unavailable");
    return fs::path(root) / "tormpv" /
           (directory == Directory::Cache    ? "Cache"
            : directory == Directory::Config ? "Config"
                                             : "State");
#else
    const auto* home = std::getenv("HOME");
#ifdef __APPLE__
    if (!home || !fs::path(home).is_absolute())
        throw std::runtime_error("HOME must be an absolute path");
    const auto library = fs::path(home) / "Library";
    if (directory == Directory::Cache)
        return library / "Caches" / "tormpv";
    return library / "Application Support" / "tormpv" /
           (directory == Directory::Config ? "config" : "state");
#else
    const auto* variable = directory == Directory::Cache    ? "XDG_CACHE_HOME"
                           : directory == Directory::Config ? "XDG_CONFIG_HOME"
                                                            : "XDG_STATE_HOME";
    if (const auto* root = std::getenv(variable); root && fs::path(root).is_absolute())
        return fs::path(root) / "tormpv";
    if (!home || !fs::path(home).is_absolute())
        throw std::runtime_error(std::string("set HOME or ") + variable);
    const auto* fallback = directory == Directory::Cache    ? ".cache"
                           : directory == Directory::Config ? ".config"
                                                            : ".local/state";
    return fs::path(home) / fallback / "tormpv";
#endif
#endif
}

} // namespace tormpv
