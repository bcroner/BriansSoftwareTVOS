// SPDX-License-Identifier: AGPL-3.0-or-later
// Fold-downs from the 14-channel 9.1.4 bed to what a room actually has.
#pragma once
#include "btvos/media/SurroundProtocol.hpp"
#include <cmath>

namespace btvos::media {

struct MixTrims {
    float left{1.0f};
    float right{1.0f};
    float center{1.0f};
    float lfe{1.0f};
};

// Transparent below 0.8, then bends towards 1.0 instead of clipping.
inline float SoftLimit(float x) {
    constexpr float knee = 0.8f;
    const float mag = std::fabs(x);
    if (!(mag > knee)) return std::isfinite(x) ? x : 0.0f;
    if (!std::isfinite(mag)) return 0.0f;
    return std::copysign(knee + (1.0f - knee) * std::tanh((mag - knee) / (1.0f - knee)), x);
}

// One 14-channel frame to left/right.
inline void DownmixStereo(const float* in, float* out, float gain = 1.0f, const MixTrims& t = {}) {
    constexpr float k = 0.7071f;
    const float shared = k * in[2] * t.center + 0.5f * in[3] * t.lfe;
    out[0] = SoftLimit(gain * (in[0] * t.left + shared + k * (in[4] + in[6] + in[12]) + 0.5f * (in[8] + in[10])));
    out[1] = SoftLimit(gain * (in[1] * t.right + shared + k * (in[5] + in[7] + in[13]) + 0.5f * (in[9] + in[11])));
}

// One 14-channel frame to L R C LFE LS RS.
inline void Downmix51(const float* in, float* out, float gain = 1.0f) {
    constexpr float k = 0.7071f;
    out[0] = SoftLimit(gain * (in[0] + k * in[12] + 0.5f * in[8]));
    out[1] = SoftLimit(gain * (in[1] + k * in[13] + 0.5f * in[9]));
    out[2] = SoftLimit(gain * in[2]);
    out[3] = SoftLimit(gain * in[3]);
    out[4] = SoftLimit(gain * (in[4] + k * in[6] + 0.5f * in[10]));
    out[5] = SoftLimit(gain * (in[5] + k * in[7] + 0.5f * in[11]));
}

} // namespace btvos::media
