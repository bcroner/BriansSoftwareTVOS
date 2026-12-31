// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#ifndef BTVOS_DRM_BACKEND
#include <SDL.h>
#include <vector>
#endif

namespace btvos::core {

enum class InputAction {
    None,
    NavUp,
    NavDown,
    NavLeft,
    NavRight,
    Select,
    Back,
    PlayPause,
    ToggleFullscreen,
    VolumeUp,
    VolumeDown,
    CycleAudioOutput,
    ToggleControlCenter,
    SeekForward,
    SeekBack,
    Stop,
    Refresh,
    Escape,   // Back, and out of the shell when there is nothing left to go back from
    Quit      // the window was closed
};

#ifndef BTVOS_DRM_BACKEND
class InputRouter {
public:
    InputRouter();
    ~InputRouter();

    InputAction TranslateEvent(const SDL_Event& ev);

private:
    void OpenController(int device_index);
    void CloseController(SDL_JoystickID id);

    std::vector<SDL_GameController*> controllers_;
    bool touch_active_{false};
    float touch_start_x_{0.0f};
    float touch_start_y_{0.0f};
    bool stick_neutral_x_{true};
    bool stick_neutral_y_{true};
};
#endif

} // namespace btvos::core
