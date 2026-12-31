// SPDX-License-Identifier: AGPL-3.0-or-later
#ifdef __linux__
#include "btvos/core/EvdevTranslator.hpp"
#include <cstdlib>
#include <linux/input.h>

namespace btvos::core {

void EvdevTranslator::SetStickRange(int axis_code, int minimum, int maximum) {
    if ((axis_code != ABS_X && axis_code != ABS_Y) || maximum <= minimum) return;
    stick_[axis_code == ABS_Y] = {(minimum + maximum) / 2, (maximum - minimum) / 2, 0};
}

InputAction EvdevTranslator::Translate(uint16_t type, uint16_t code, int32_t value) {
    if (type == EV_ABS) {
        // Many gamepads report the D-pad as a hat.
        if (code == ABS_HAT0X && value != 0) return value < 0 ? InputAction::NavLeft : InputAction::NavRight;
        if (code == ABS_HAT0Y && value != 0) return value < 0 ? InputAction::NavUp : InputAction::NavDown;
        if (code != ABS_X && code != ABS_Y) return InputAction::None;
        Axis& axis = stick_[code == ABS_Y];
        if (axis.half == 0) return InputAction::None;
        const int off = value - axis.center;
        if (std::abs(off) * 100 < axis.half * 25) axis.side = 0;
        if (axis.side != 0 || std::abs(off) * 100 < axis.half * 60) return InputAction::None;
        axis.side = off < 0 ? -1 : 1;
        if (code == ABS_X) return off < 0 ? InputAction::NavLeft : InputAction::NavRight;
        return off < 0 ? InputAction::NavUp : InputAction::NavDown;
    }
    if (type != EV_KEY || value == 0) return InputAction::None;

    switch (code) { // held down, these repeat
        case KEY_UP: case BTN_DPAD_UP:                  return InputAction::NavUp;
        case KEY_DOWN: case BTN_DPAD_DOWN:              return InputAction::NavDown;
        case KEY_LEFT: case BTN_DPAD_LEFT:              return InputAction::NavLeft;
        case KEY_RIGHT: case BTN_DPAD_RIGHT:            return InputAction::NavRight;
        case KEY_VOLUMEUP: case KEY_EQUAL: case KEY_KPPLUS: case BTN_TR:    return InputAction::VolumeUp;
        case KEY_VOLUMEDOWN: case KEY_MINUS: case KEY_KPMINUS: case BTN_TL: return InputAction::VolumeDown;
        case KEY_FASTFORWARD:                           return InputAction::SeekForward;
        case KEY_REWIND:                                return InputAction::SeekBack;
        default: break;
    }
    if (value != 1) return InputAction::None;
    switch (code) {
        case KEY_ENTER: case KEY_KPENTER: case KEY_OK: case KEY_SELECT: case BTN_SOUTH: return InputAction::Select;
        case KEY_BACKSPACE: case KEY_BACK: case KEY_EXIT: case BTN_EAST:                return InputAction::Back;
        case KEY_ESC:                                                                   return InputAction::Escape;
        case KEY_SPACE: case KEY_PLAYPAUSE: case KEY_PLAY: case KEY_PAUSE: case KEY_PLAYCD:
        case KEY_PAUSECD: case BTN_START:                                               return InputAction::PlayPause;
        case KEY_STOP: case KEY_STOPCD:                                                 return InputAction::Stop;
        case KEY_NEXTSONG:                                                              return InputAction::SeekForward;
        case KEY_PREVIOUSSONG:                                                          return InputAction::SeekBack;
        case KEY_F: case BTN_X:                                                         return InputAction::ToggleFullscreen;
        case KEY_O: case BTN_Y:                                                         return InputAction::CycleAudioOutput;
        case KEY_M: case KEY_MENU: case KEY_HOMEPAGE: case KEY_POWER: case BTN_MODE: case BTN_SELECT:
                                                                                        return InputAction::ToggleControlCenter;
        case KEY_R: case KEY_REFRESH:                                                   return InputAction::Refresh;
        default:                                                                        return InputAction::None;
    }
}

} // namespace btvos::core
#endif
