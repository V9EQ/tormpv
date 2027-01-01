#pragma once

#include <functional>

namespace tormpv {
void run_with_cocoa(const std::function<void()>& playback);
} // namespace tormpv
