// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/media/AudioBus.hpp"
#include <algorithm>
#include <cstring>

namespace btvos::media {
namespace {
// Sound held back before starting, so that a hiccup does not become a stutter.
constexpr size_t kPrimeFrames = kSampleRate / 8;
// How far the clock may run past the last sound heard while waiting for more.
constexpr double kMaxCoastSeconds = 0.25;
}

AudioBus::AudioBus(size_t capacity_frames)
    : ring_(capacity_frames * kNumChannels, 0.0f), capacity_(capacity_frames) {}

void AudioBus::Reset(uint64_t serial) {
    std::lock_guard<std::mutex> lock(mutex_);
    serial_ = serial;
    read_ = size_ = 0;
    primed_ = ended_ = false;
    clock_valid_ = clock_free_running_ = false;
    space_.notify_all();
}

bool AudioBus::Write(const float* in, size_t frames, double pts, uint64_t serial, const std::atomic<bool>& abort) {
    size_t done = 0;
    while (done < frames) {
        std::unique_lock<std::mutex> lock(mutex_);
        // A timed wait, because `abort` belongs to the caller and may be set without a notify.
        space_.wait_for(lock, std::chrono::milliseconds(50),
                        [&] { return size_ < capacity_ || serial != serial_ || abort.load(); });
        if (serial != serial_ || abort.load()) return false;
        const size_t n = std::min(frames - done, capacity_ - size_);
        for (size_t i = 0; i < n;) {
            const size_t at = (read_ + size_ + i) % capacity_;
            const size_t run = std::min(n - i, capacity_ - at);
            std::memcpy(&ring_[at * kNumChannels], in + (done + i) * kNumChannels, run * kNumChannels * sizeof(float));
            i += run;
        }
        size_ += n;
        done += n;
        tail_pts_ = pts + static_cast<double>(done) / kSampleRate;
    }
    return true;
}

void AudioBus::EndOfStream(uint64_t serial) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (serial == serial_) ended_ = true;
}

size_t AudioBus::Read(float* out, size_t frames) {
    size_t got = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!primed_ && (size_ >= std::min(kPrimeFrames, capacity_) || (ended_ && size_ > 0))) primed_ = true;
        if (!paused_ && primed_) {
            const double head_pts = tail_pts_ - static_cast<double>(size_) / kSampleRate;
            got = std::min(frames, size_);
            for (size_t i = 0; i < got;) {
                const size_t run = std::min(got - i, capacity_ - read_);
                std::memcpy(out + i * kNumChannels, &ring_[read_ * kNumChannels], run * kNumChannels * sizeof(float));
                read_ = (read_ + run) % capacity_;
                i += run;
            }
            size_ -= got;
            if (got > 0) {
                clock_pts_ = head_pts - latency_;
                clock_at_ = SteadyClock::now();
                clock_valid_ = true;
                clock_free_running_ = false;
            }
            if (size_ == 0) {
                primed_ = false;
                if (ended_) clock_free_running_ = true; // let the last pictures play out
            }
        }
    }
    if (got > 0) space_.notify_all();
    std::fill(out + got * kNumChannels, out + frames * kNumChannels, 0.0f);
    return got;
}

void AudioBus::StartWallClock(double pts, uint64_t serial) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (serial != serial_ || clock_valid_) return;
    clock_pts_ = pts;
    clock_at_ = SteadyClock::now();
    clock_valid_ = clock_free_running_ = true;
}

double AudioBus::ClockLocked() const {
    if (paused_) return clock_pts_;
    double since = std::chrono::duration<double>(SteadyClock::now() - clock_at_).count();
    if (!clock_free_running_) since = std::min(since, kMaxCoastSeconds);
    return clock_pts_ + since;
}

void AudioBus::SetPaused(bool paused) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (paused == paused_) return;
    if (clock_valid_) clock_pts_ = ClockLocked();
    clock_at_ = SteadyClock::now();
    paused_ = paused;
}

void AudioBus::SetOutputLatency(double seconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    latency_ = std::clamp(seconds, 0.0, 1.0);
}

bool AudioBus::Clock(double& out_pts) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!clock_valid_) return false;
    out_pts = ClockLocked();
    return true;
}

size_t AudioBus::BufferedFrames() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return size_;
}

} // namespace btvos::media
