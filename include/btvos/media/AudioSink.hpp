// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <cstddef>
#include <memory>
#include <string>

namespace btvos::media {

// Sound hardware on this machine: ALSA in the DRM build, SDL2 otherwise.
class AudioSink {
public:
    virtual ~AudioSink() = default;
    // `channels` is 2 (L R) or 6 (L R C LFE LS RS) of interleaved float at 48 kHz.
    virtual bool Open(int channels, std::string& error) = 0;
    // Blocks for as long as the device needs. False means the device is gone.
    virtual bool Write(const float* interleaved, size_t frames) = 0;
    virtual double LatencySeconds() const = 0;
};

std::unique_ptr<AudioSink> CreateSystemAudioSink();

} // namespace btvos::media
