// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/media/MediaEngine.hpp"
#include <iostream>

namespace btvos::media {

bool MediaEngine::OpenStream(const std::string& uri) {
    active_uri_ = uri;
    playing_ = true;
    std::cout << "[MediaEngine] Launching URI: " << active_uri_ << "\n";
    return true;
}

void MediaEngine::TogglePlayPause() {
    if (!active_uri_.empty()) {
        playing_ = !playing_;
        std::cout << "[MediaEngine] " << (playing_ ? "Playing" : "Paused") << ": " << active_uri_ << "\n";
    }
}

void MediaEngine::Stop() {
    playing_ = false;
    active_uri_.clear();
}

} // namespace btvos::media
