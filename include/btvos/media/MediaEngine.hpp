// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "btvos/media/AudioBus.hpp"
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace btvos::media {

enum class PlaybackState { Idle, Opening, Playing, Paused, Ended, Failed };

struct VideoFrame {
    std::vector<uint8_t> rgba;
    int width{0};
    int height{0};
    float aspect{16.0f / 9.0f}; // as it should be shown, which differs from width/height for odd-shaped pixels
    double pts{0.0};
};

// Plays one stream (HLS, files, anything FFmpeg opens) with sound and picture in sync.
// Every public function is called from the UI thread.
class MediaEngine {
public:
    explicit MediaEngine(AudioBus& bus);
    ~MediaEngine();
    MediaEngine(const MediaEngine&) = delete;
    MediaEngine& operator=(const MediaEngine&) = delete;

    void Open(const std::string& uri, const std::string& title = "", bool fullscreen = false);
    void TogglePlayPause();
    void SeekBy(double seconds);
    void Stop();
    // Decoded pictures larger than the screen are scaled down before they are copied around.
    void SetMaxFrameSize(int width, int height);

    PlaybackState State() const { return state_.load(); }
    bool HasMedia() const { return !uri_.empty(); }
    bool IsPlaying() const { return State() == PlaybackState::Playing; }
    bool IsFullscreen() const { return fullscreen_; }
    void SetFullscreen(bool fs) { fullscreen_ = fs; }
    bool HasVideo() const { return has_video_.load(); }
    double Position() const;
    double Duration() const { return duration_.load(); } // 0 when unknown, as for live streams

    const std::string& Uri() const { return uri_; }
    const std::string& Title() const { return title_; }
    std::string DecoderName() const;
    std::string Error() const;
    std::string StatusLine() const;

    // Moves the picture that is due now into `out`. False when the one on screen is still right.
    bool AcquireLatestFrame(VideoFrame& out);

private:
    struct Session;
    void Run();
    void Fail(const std::string& why);
    void SetDecoderName(std::string name);

    AudioBus& bus_;
    std::string uri_;
    std::string title_;
    bool fullscreen_{false};

    std::atomic<PlaybackState> state_{PlaybackState::Idle};
    std::atomic<bool> has_video_{false};
    std::atomic<double> duration_{0.0};
    std::atomic<double> last_position_{0.0};
    std::atomic<int> max_w_{1920};
    std::atomic<int> max_h_{1080};
    uint64_t next_serial_{1};

    std::unique_ptr<Session> session_;
    std::thread thread_;

    mutable std::mutex text_mutex_;
    std::string decoder_name_;
    std::string error_;
};

} // namespace btvos::media
