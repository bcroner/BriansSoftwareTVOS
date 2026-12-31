// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/core/InputRouter.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>

namespace btvos::core {

// SDL announces controllers that are already plugged in as "added", so there is nothing to look for here.
InputRouter::InputRouter() = default;

InputRouter::~InputRouter() {
    for (auto* gc : controllers_) SDL_GameControllerClose(gc);
}

void InputRouter::OpenController(int device_index) {
    if (!SDL_IsGameController(device_index)) return;
    SDL_GameController* gc = SDL_GameControllerOpen(device_index);
    if (!gc) return;
    if (std::find(controllers_.begin(), controllers_.end(), gc) != controllers_.end()) {
        SDL_GameControllerClose(gc); // opened twice; give back the extra reference
        return;
    }
    controllers_.push_back(gc);
    const char* name = SDL_GameControllerName(gc);
    std::cout << "[InputRouter] Controller connected: " << (name ? name : "unnamed") << "\n";
}

void InputRouter::CloseController(SDL_JoystickID id) {
    std::erase_if(controllers_, [&](SDL_GameController* gc) {
        if (SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gc)) != id) return false;
        SDL_GameControllerClose(gc);
        return true;
    });
    stick_neutral_x_ = stick_neutral_y_ = true;
    touch_active_ = false;
}

InputAction InputRouter::TranslateEvent(const SDL_Event& ev) {
    if (ev.type == SDL_QUIT) return InputAction::Quit;
    if (ev.type == SDL_CONTROLLERDEVICEADDED) {
        OpenController(ev.cdevice.which);
        return InputAction::None;
    }
    if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
        CloseController(ev.cdevice.which);
        return InputAction::None;
    }

    if (ev.type == SDL_KEYDOWN) {
        switch (ev.key.keysym.sym) { // held down, these repeat
            case SDLK_UP:           return InputAction::NavUp;
            case SDLK_DOWN:         return InputAction::NavDown;
            case SDLK_LEFT:         return InputAction::NavLeft;
            case SDLK_RIGHT:        return InputAction::NavRight;
            case SDLK_EQUALS:
            case SDLK_PLUS:
            case SDLK_KP_PLUS:      return InputAction::VolumeUp;
            case SDLK_MINUS:
            case SDLK_KP_MINUS:     return InputAction::VolumeDown;
            default:                break;
        }
        if (ev.key.repeat) return InputAction::None;
        switch (ev.key.keysym.sym) {
            case SDLK_ESCAPE:       return InputAction::Escape;
            case SDLK_BACKSPACE:
            case SDLK_AC_BACK:      return InputAction::Back;
            case SDLK_RETURN:
            case SDLK_KP_ENTER:     return InputAction::Select;
            case SDLK_SPACE:
            case SDLK_AUDIOPLAY:    return InputAction::PlayPause;
            case SDLK_AUDIOSTOP:    return InputAction::Stop;
            case SDLK_AUDIONEXT:    return InputAction::SeekForward;
            case SDLK_AUDIOPREV:    return InputAction::SeekBack;
            case SDLK_f:            return InputAction::ToggleFullscreen;
            case SDLK_o:            return InputAction::CycleAudioOutput;
            case SDLK_m:            return InputAction::ToggleControlCenter;
            case SDLK_r:            return InputAction::Refresh;
            default:                return InputAction::None;
        }
    }

    if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
        switch (ev.cbutton.button) {
            case SDL_CONTROLLER_BUTTON_DPAD_UP:       return InputAction::NavUp;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN:     return InputAction::NavDown;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT:     return InputAction::NavLeft;
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:    return InputAction::NavRight;
            case SDL_CONTROLLER_BUTTON_A:
            case SDL_CONTROLLER_BUTTON_TOUCHPAD:     return InputAction::Select;
            case SDL_CONTROLLER_BUTTON_B:            return InputAction::Back;
            case SDL_CONTROLLER_BUTTON_START:        return InputAction::PlayPause;
            case SDL_CONTROLLER_BUTTON_X:            return InputAction::ToggleFullscreen;
            case SDL_CONTROLLER_BUTTON_Y:            return InputAction::CycleAudioOutput;
            case SDL_CONTROLLER_BUTTON_GUIDE:
            case SDL_CONTROLLER_BUTTON_BACK:         return InputAction::ToggleControlCenter;
            case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return InputAction::VolumeDown;
            case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:return InputAction::VolumeUp;
            default:                                 return InputAction::None;
        }
    }

    if (ev.type == SDL_CONTROLLERAXISMOTION) {
        constexpr int kDeadzone = 18000;
        if (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX) {
            if (std::abs(ev.caxis.value) < 6000) stick_neutral_x_ = true;
            else if (stick_neutral_x_ && ev.caxis.value > kDeadzone) { stick_neutral_x_ = false; return InputAction::NavRight; }
            else if (stick_neutral_x_ && ev.caxis.value < -kDeadzone) { stick_neutral_x_ = false; return InputAction::NavLeft; }
        } else if (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY) {
            if (std::abs(ev.caxis.value) < 6000) stick_neutral_y_ = true;
            else if (stick_neutral_y_ && ev.caxis.value > kDeadzone) { stick_neutral_y_ = false; return InputAction::NavDown; }
            else if (stick_neutral_y_ && ev.caxis.value < -kDeadzone) { stick_neutral_y_ = false; return InputAction::NavUp; }
        }
    }

    if (ev.type == SDL_CONTROLLERTOUCHPADDOWN || ev.type == SDL_FINGERDOWN) {
        touch_active_ = true;
        touch_start_x_ = (ev.type == SDL_CONTROLLERTOUCHPADDOWN) ? ev.ctouchpad.x : ev.tfinger.x;
        touch_start_y_ = (ev.type == SDL_CONTROLLERTOUCHPADDOWN) ? ev.ctouchpad.y : ev.tfinger.y;
        return InputAction::None;
    }

    if (touch_active_ && (ev.type == SDL_CONTROLLERTOUCHPADMOTION || ev.type == SDL_FINGERMOTION)) {
        float cur_x = (ev.type == SDL_CONTROLLERTOUCHPADMOTION) ? ev.ctouchpad.x : ev.tfinger.x;
        float cur_y = (ev.type == SDL_CONTROLLERTOUCHPADMOTION) ? ev.ctouchpad.y : ev.tfinger.y;
        float dx = cur_x - touch_start_x_;
        float dy = cur_y - touch_start_y_;
        constexpr float kSwipeThreshold = 0.14f;

        if (std::abs(dx) > kSwipeThreshold || std::abs(dy) > kSwipeThreshold) {
            touch_start_x_ = cur_x;
            touch_start_y_ = cur_y;
            if (std::abs(dx) > std::abs(dy)) {
                return (dx > 0.0f) ? InputAction::NavRight : InputAction::NavLeft;
            }
            return (dy > 0.0f) ? InputAction::NavDown : InputAction::NavUp;
        }
    }

    if (ev.type == SDL_CONTROLLERTOUCHPADUP || ev.type == SDL_FINGERUP) {
        touch_active_ = false;
    }

    return InputAction::None;
}

} // namespace btvos::core
