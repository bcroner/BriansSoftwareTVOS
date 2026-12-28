// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <string>

namespace btvos::media {

class MediaEngine {
public:
    bool OpenStream(const std::string& uri);
    void TogglePlayPause();
    void Stop();
    bool IsPlaying() const { return playing_; }
    const std::string& ActiveUri() const { return active_uri_; }

private:
    std::string active_uri_;
    bool playing_{false};
};

} // namespace btvos::media
