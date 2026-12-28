// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/core/InputRouter.hpp"
#include <cmath>
#include <iostream>

namespace btvos::core {

InputRouter::InputRouter() {
    OpenConnectedControllers();
}

InputRouter::~InputRouter() {
    for (auto* gc : controllers_) {
        if (gc) SDL_GameControllerClose(gc);
    }
    controllers_.clear();
}

void InputRouter::OpenConnectedControllers() {
    int count = SDL_NumJoysticks();
    for (int i = 0; i < count; ++i) {
        if (SDL_IsGameController(i)) {
            if (SDL_GameController* gc = SDL_GameControllerOpen(i)) {
                controllers_.push_back(gc);
                std::cout << "[InputRouter] Connected controller: " << SDL_GameControllerName(gc) << "\n";
            }
        }
    }
}

InputAction InputRouter::TranslateEvent(const SDL_Event& ev) {
    if (ev.type == SDL_QUIT) return InputAction::Quit;

    if (ev.type == SDL_CONTROLLERDEVICEADDED) {
        if (SDL_IsGameController(ev.cdevice.which)) {
            if (SDL_GameController* gc = SDL_GameControllerOpen(ev.cdevice.which)) {
                controllers_.push_back(gc);
                std::cout << "[InputRouter] Hot-plugged controller: " << SDL_GameControllerName(gc) << "\n";
            }
        }
        return InputAction::None;
    }

    if (ev.type == SDL_KEYDOWN) {
        switch (ev.key.keysym.sym) {
            case SDLK_ESCAPE:       return InputAction::Quit;
            case SDLK_BACKSPACE:    return InputAction::Back;
            case SDLK_UP:           return InputAction::NavUp;
            case SDLK_DOWN:         return InputAction::NavDown;
            case SDLK_LEFT:         return InputAction::NavLeft;
            case SDLK_RIGHT:        return InputAction::NavRight;
            case SDLK_RETURN:       return InputAction::Select;
            case SDLK_SPACE:        return InputAction::PlayPause;
            case SDLK_f:            return InputAction::ToggleFullscreen;
            case SDLK_EQUALS:
            case SDLK_PLUS:         return InputAction::VolumeUp;
            case SDLK_MINUS:        return InputAction::VolumeDown;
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
