// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#ifdef BTVOS_DRM_BACKEND
#include "btvos/core/InputRouter.hpp"
#include <EGL/egl.h>
#include <cstdint>
#include <gbm.h>
#include <vector>
#include <xf86drm.h>
#include <xf86drmMode.h>

namespace btvos::core {

class DrmBackend {
public:
    DrmBackend() = default;
    ~DrmBackend();

    bool Initialize(const char* card_path = "/dev/dri/card0");
    void SwapBuffers();
    InputAction PollInput();
    void Shutdown();

    int Width() const { return static_cast<int>(mode_.hdisplay); }
    int Height() const { return static_cast<int>(mode_.vdisplay); }

private:
    void OpenEvdevDevices();

    int drm_fd_{-1};
    uint32_t conn_id_{0};
    uint32_t crtc_id_{0};
    drmModeModeInfo mode_{};
    drmModeCrtc* saved_crtc_{nullptr};

    gbm_device* gbm_dev_{nullptr};
    gbm_surface* gbm_surf_{nullptr};
    gbm_bo* prev_bo_{nullptr};
    uint32_t prev_fb_{0};

    EGLDisplay egl_display_{EGL_NO_DISPLAY};
    EGLContext egl_context_{EGL_NO_CONTEXT};
    EGLSurface egl_surface_{EGL_NO_SURFACE};

    std::vector<int> evdev_fds_;
};

} // namespace btvos::core
#endif
