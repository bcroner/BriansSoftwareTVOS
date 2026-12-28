// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace btvos::media {

class MediaEngine {
public:
    MediaEngine() = default;
    ~MediaEngine();

    bool OpenStream(const std::string& uri);
    void TogglePlayPause();
    void Stop();

    bool IsPlaying() const { return playing_.load(); }
    bool IsFullscreen() const { return fullscreen_.load(); }
    void SetFullscreen(bool fs) { fullscreen_.store(fs); }
    const std::string& ActiveUri() const { return active_uri_; }
    const std::string& HardwareBackend() const { return hw_backend_; }

    bool AcquireLatestFrame(std::vector<uint8_t>& out_rgba, int& out_w, int& out_h);

private:
    static std::string ResolveStreamUrl(const std::string& uri);
    void DecodeLoop(std::string resolved_url);

    std::string active_uri_;
    std::string hw_backend_{"IDLE"};
    std::atomic<bool> playing_{false};
    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> fullscreen_{false};
    std::thread decode_thread_;

    std::mutex frame_mutex_;
    std::vector<uint8_t> frame_rgba_;
    int frame_w_{0};
    int frame_h_{0};
    bool frame_dirty_{false};
};

} // namespace btvos::media
