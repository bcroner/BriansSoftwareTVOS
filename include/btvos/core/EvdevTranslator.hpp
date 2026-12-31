// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#ifdef __linux__
#include "btvos/core/InputRouter.hpp"
#include <cstdint>

namespace btvos::core {

// Turns one Linux input device's events into actions: remotes, keyboards and gamepads.
class EvdevTranslator {
public:
    // The range of the left stick, for a gamepad. Other devices report no stick.
    void SetStickRange(int axis_code, int minimum, int maximum);
    InputAction Translate(uint16_t type, uint16_t code, int32_t value);

private:
    struct Axis {
        int center{0};
        int half{0}; // 0: not a stick
        int side{0}; // -1, 0 or 1: where it was last
    };
    Axis stick_[2];
};

} // namespace btvos::core
#endif
