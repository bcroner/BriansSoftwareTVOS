// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "btvos/media/SurroundProtocol.hpp"
#include <algorithm>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace btvos::media {

// Evens out packets that arrive early, late, twice or not at all, for one stereo output.
class JitterBuffer {
public:
    static constexpr size_t kPrimeFrames = kSampleRate * 40 / 1000;
    static constexpr size_t kMaxFrames = kSampleRate * 160 / 1000;
    static constexpr uint64_t kMaxGapFrames = kSampleRate * 80 / 1000;
    static constexpr uint64_t kStragglers = 2000;

    // Whether to use the packet; silence is put in for any lost just before it.
    bool Accept(uint64_t sequence, size_t frames_per_packet) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (have_sequence_) {
            // Within a short window behind us it is a straggler; further back the sender has restarted.
            if (sequence < next_ && next_ - sequence <= kStragglers) return false;
            const uint64_t gap = sequence > next_ ? sequence - next_ : 0;
            if (gap > 0 && gap <= kMaxGapFrames / frames_per_packet) {
                lost_ += gap;
                samples_.insert(samples_.end(), static_cast<size_t>(gap) * frames_per_packet * 2, 0.0f);
            }
        }
        have_sequence_ = true;
        next_ = sequence + 1;
        return true;
    }

    void Push(const float* stereo, size_t frames) {
        std::lock_guard<std::mutex> lock(mutex_);
        samples_.insert(samples_.end(), stereo, stereo + frames * 2);
        // The sender's clock runs a little fast, or a burst came in: jump back to the normal delay.
        if (samples_.size() > kMaxFrames * 2) {
            samples_.erase(samples_.begin(), samples_.end() - static_cast<std::ptrdiff_t>(kPrimeFrames * 2));
        }
        if (samples_.size() >= kPrimeFrames * 2) primed_ = true;
    }

    // Always fills `out`; returns how many frames were real.
    size_t Pop(float* out, size_t frames) {
        std::lock_guard<std::mutex> lock(mutex_);
        const size_t got = primed_ ? std::min(frames, samples_.size() / 2) : 0;
        std::copy_n(samples_.begin(), got * 2, out);
        std::fill(out + got * 2, out + frames * 2, 0.0f);
        samples_.erase(samples_.begin(), samples_.begin() + static_cast<std::ptrdiff_t>(got * 2));
        if (got < frames) primed_ = false;
        return got;
    }

    void NewSource() {
        std::lock_guard<std::mutex> lock(mutex_);
        have_sequence_ = false;
    }
    uint64_t Lost() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return lost_;
    }

private:
    mutable std::mutex mutex_;
    std::deque<float> samples_;
    uint64_t next_{0};
    uint64_t lost_{0};
    bool have_sequence_{false};
    bool primed_{false};
};

} // namespace btvos::media
