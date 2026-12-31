// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#ifdef BTVOS_DRM_BACKEND
#include "btvos/core/EvdevTranslator.hpp"
#include "btvos/core/InputRouter.hpp"
#include <EGL/egl.h>
#include <chrono>
#include <cstdint>
#include <gbm.h>
#include <map>
#include <string>
#include <xf86drm.h>
#include <xf86drmMode.h>

namespace btvos::core {

// Owns the screen and the input devices directly, with no X11 or Wayland in between.
class DrmBackend {
public:
    DrmBackend() = default;
    ~DrmBackend();
    DrmBackend(const DrmBackend&) = delete;
    DrmBackend& operator=(const DrmBackend&) = delete;

    // Uses the first graphics card with a screen attached. A wanted size of 0 means the screen's own mode.
    bool Initialize(int want_width = 0, int want_height = 0);
    // False when the frame could not be shown; the caller should slow down and try again.
    bool SwapBuffers();
    InputAction PollInput();
    // Hands the screen and the input to another program, and takes them back.
    void Suspend();
    void Resume();
    void Shutdown();

    int Width() const { return mode_.hdisplay; }
    int Height() const { return mode_.vdisplay; }

private:
    struct InputDevice {
        int fd{-1};
        EvdevTranslator translator;
    };
    bool OpenCard(const std::string& path, int want_width, int want_height);
    bool StartEgl();
    void ScanInputDevices();
    void CloseInputDevices();

    int drm_fd_{-1};
    uint32_t conn_id_{0};
    uint32_t crtc_id_{0};
    drmModeModeInfo mode_{};
    drmModeCrtc* saved_crtc_{nullptr};
    bool need_modeset_{true};
    bool suspended_{false};
    bool flip_pending_{false}; // a member, because the kernel may report a flip late

    gbm_device* gbm_dev_{nullptr};
    gbm_surface* gbm_surf_{nullptr};
    gbm_bo* shown_bo_{nullptr};

    EGLDisplay egl_display_{EGL_NO_DISPLAY};
    EGLContext egl_context_{EGL_NO_CONTEXT};
    EGLSurface egl_surface_{EGL_NO_SURFACE};

    std::map<std::string, InputDevice> inputs_;
    std::chrono::steady_clock::time_point next_scan_{};
};

} // namespace btvos::core
#endif
