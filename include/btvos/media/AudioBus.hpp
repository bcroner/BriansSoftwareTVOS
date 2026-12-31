// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "btvos/media/SurroundProtocol.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <vector>

namespace btvos::media {

// Carries decoded 14-channel sound from the decoder to whichever output is active, and keeps the
// playback clock. Video is shown against Clock(), so the picture follows the sound that is heard.
class AudioBus {
public:
    explicit AudioBus(size_t capacity_frames = kSampleRate);

    // Starts a new stream or a new position. Writes that carry an older serial are refused.
    void Reset(uint64_t serial);
    // Blocks while full. False if the stream moved on or `abort` was set.
    bool Write(const float* interleaved, size_t frames, double pts, uint64_t serial, const std::atomic<bool>& abort);
    // No more sound is coming for this stream; play out what is left.
    void EndOfStream(uint64_t serial);
    // Never blocks. Fills the rest of `out` with silence and returns the real frames delivered.
    size_t Read(float* out, size_t frames);

    // For streams without sound: run the clock from now.
    void StartWallClock(double pts, uint64_t serial);
    void SetPaused(bool paused);
    void SetOutputLatency(double seconds);

    bool Clock(double& out_pts) const;
    size_t BufferedFrames() const;

private:
    using SteadyClock = std::chrono::steady_clock;
    double ClockLocked() const;

    mutable std::mutex mutex_;
    std::condition_variable space_;
    std::vector<float> ring_;
    size_t capacity_;
    size_t read_{0};
    size_t size_{0};
    double tail_pts_{0.0};
    uint64_t serial_{0};
    bool primed_{false};
    bool ended_{false};
    bool paused_{false};

    bool clock_valid_{false};
    bool clock_free_running_{false};
    double clock_pts_{0.0};
    SteadyClock::time_point clock_at_{};
    double latency_{0.0};
};

} // namespace btvos::media
