// SPDX-License-Identifier: AGPL-3.0-or-later
#ifdef BTVOS_DRM_BACKEND
#include "btvos/core/DrmBackend.hpp"
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <iostream>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <vector>

namespace btvos::core {
namespace {

struct DrmFb {
    int fd;
    uint32_t id;
};

void DestroyFb(gbm_bo*, void* data) {
    auto* fb = static_cast<DrmFb*>(data);
    if (!fb) return;
    drmModeRmFB(fb->fd, fb->id);
    delete fb;
}

uint32_t FramebufferFor(int drm_fd, gbm_bo* bo) {
    if (void* have = gbm_bo_get_user_data(bo)) return static_cast<DrmFb*>(have)->id;
    const uint32_t handles[4] = {gbm_bo_get_handle(bo).u32, 0, 0, 0};
    const uint32_t strides[4] = {gbm_bo_get_stride(bo), 0, 0, 0};
    const uint32_t offsets[4] = {0, 0, 0, 0};
    uint32_t id = 0;
    if (drmModeAddFB2(drm_fd, gbm_bo_get_width(bo), gbm_bo_get_height(bo), GBM_FORMAT_XRGB8888,
                      handles, strides, offsets, &id, 0) != 0) return 0;
    gbm_bo_set_user_data(bo, new DrmFb{drm_fd, id}, DestroyFb);
    return id;
}

void OnPageFlip(int, unsigned int, unsigned int, unsigned int, void* data) {
    *static_cast<bool*>(data) = false;
}

bool HasBit(const unsigned long* bits, int bit) {
    constexpr int kWord = 8 * sizeof(unsigned long);
    return (bits[bit / kWord] >> (bit % kWord)) & 1UL;
}

} // namespace

DrmBackend::~DrmBackend() {
    Shutdown();
}

bool DrmBackend::Initialize(int want_width, int want_height) {
    for (int i = 0; i < 8; ++i) {
        const std::string path = "/dev/dri/card" + std::to_string(i);
        if (::access(path.c_str(), F_OK) != 0) continue;
        if (OpenCard(path, want_width, want_height) && StartEgl()) {
            ScanInputDevices();
            std::cout << "[DrmBackend] " << path << " " << mode_.hdisplay << "x" << mode_.vdisplay << "@" << mode_.vrefresh << "Hz\n";
            return true;
        }
        Shutdown();
    }
    std::cerr << "[DrmBackend] No graphics card with a connected screen under /dev/dri\n";
    return false;
}

bool DrmBackend::OpenCard(const std::string& path, int want_width, int want_height) {
    drm_fd_ = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
    if (drm_fd_ < 0) {
        std::cerr << "[DrmBackend] " << path << ": " << std::strerror(errno) << "\n";
        return false;
    }
    drmModeRes* res = drmModeGetResources(drm_fd_);
    if (!res) return false; // a render-only card

    drmModeConnector* conn = nullptr;
    for (int i = 0; i < res->count_connectors && !conn; ++i) {
        conn = drmModeGetConnector(drm_fd_, res->connectors[i]);
        if (conn && (conn->connection != DRM_MODE_CONNECTED || conn->count_modes == 0)) {
            drmModeFreeConnector(conn);
            conn = nullptr;
        }
    }
    if (conn) {
        conn_id_ = conn->connector_id;
        mode_ = conn->modes[0];
        for (int i = 0; i < conn->count_modes; ++i) {
            if (conn->modes[i].type & DRM_MODE_TYPE_PREFERRED) {
                mode_ = conn->modes[i];
                break;
            }
        }
        // The asked-for size at its highest refresh rate, when the screen has it.
        const drmModeModeInfo* best = nullptr;
        for (int i = 0; i < conn->count_modes; ++i) {
            const drmModeModeInfo& m = conn->modes[i];
            if (m.hdisplay != want_width || m.vdisplay != want_height || (m.flags & DRM_MODE_FLAG_INTERLACE)) continue;
            if (!best || m.vrefresh > best->vrefresh) best = &m;
        }
        if (best) mode_ = *best;

        crtc_id_ = 0;
        if (drmModeEncoder* enc = conn->encoder_id ? drmModeGetEncoder(drm_fd_, conn->encoder_id) : nullptr) {
            crtc_id_ = enc->crtc_id;
            drmModeFreeEncoder(enc);
        }
        for (int e = 0; e < conn->count_encoders && crtc_id_ == 0; ++e) {
            drmModeEncoder* enc = drmModeGetEncoder(drm_fd_, conn->encoders[e]);
            if (!enc) continue;
            for (int c = 0; c < res->count_crtcs && crtc_id_ == 0; ++c) {
                if (enc->possible_crtcs & (1u << c)) crtc_id_ = res->crtcs[c];
            }
            drmModeFreeEncoder(enc);
        }
        drmModeFreeConnector(conn);
    }
    drmModeFreeResources(res);
    if (crtc_id_ == 0) return false;
    saved_crtc_ = drmModeGetCrtc(drm_fd_, crtc_id_);
    need_modeset_ = true;
    return true;
}

bool DrmBackend::StartEgl() {
    gbm_dev_ = gbm_create_device(drm_fd_);
    if (!gbm_dev_) return false;
    gbm_surf_ = gbm_surface_create(gbm_dev_, mode_.hdisplay, mode_.vdisplay, GBM_FORMAT_XRGB8888,
                                   GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING);
    if (!gbm_surf_) return false;

    egl_display_ = eglGetDisplay(reinterpret_cast<EGLNativeDisplayType>(gbm_dev_));
    if (egl_display_ == EGL_NO_DISPLAY || !eglInitialize(egl_display_, nullptr, nullptr) || !eglBindAPI(EGL_OPENGL_API)) {
        std::cerr << "[DrmBackend] EGL did not start: 0x" << std::hex << eglGetError() << std::dec << "\n";
        return false;
    }
    const EGLint wanted[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
                             EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE};
    EGLint count = 0;
    eglChooseConfig(egl_display_, wanted, nullptr, 0, &count);
    std::vector<EGLConfig> configs(static_cast<size_t>(std::max(count, 0)));
    eglChooseConfig(egl_display_, wanted, configs.data(), count, &count);
    // The first match may be a 10-bit or alpha format, which would not fit the surface made above.
    EGLConfig config = nullptr;
    for (EGLConfig c : configs) {
        EGLint visual = 0;
        if (eglGetConfigAttrib(egl_display_, c, EGL_NATIVE_VISUAL_ID, &visual) && visual == GBM_FORMAT_XRGB8888) {
            config = c;
            break;
        }
    }
    if (!config) {
        std::cerr << "[DrmBackend] No XRGB8888 configuration\n";
        return false;
    }
    egl_context_ = eglCreateContext(egl_display_, config, EGL_NO_CONTEXT, nullptr);
    egl_surface_ = eglCreateWindowSurface(egl_display_, config, reinterpret_cast<EGLNativeWindowType>(gbm_surf_), nullptr);
    if (egl_context_ == EGL_NO_CONTEXT || egl_surface_ == EGL_NO_SURFACE ||
        !eglMakeCurrent(egl_display_, egl_surface_, egl_surface_, egl_context_)) {
        std::cerr << "[DrmBackend] No OpenGL context: 0x" << std::hex << eglGetError() << std::dec << "\n";
        return false;
    }
    return true;
}

// Looks for remotes, keyboards and gamepads that have appeared since last time.
void DrmBackend::ScanInputDevices() {
    next_scan_ = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    DIR* dir = ::opendir("/dev/input");
    if (!dir) return;
    while (const dirent* ent = ::readdir(dir)) {
        const std::string name = ent->d_name;
        if (name.rfind("event", 0) != 0 || inputs_.count(name)) continue;
        InputDevice dev;
        dev.fd = ::open(("/dev/input/" + name).c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (dev.fd < 0) continue;
        // Only a gamepad's X and Y are a stick; on a touchpad they are where the finger is.
        unsigned long keys[KEY_MAX / (8 * sizeof(unsigned long)) + 1]{};
        if (::ioctl(dev.fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) >= 0 && HasBit(keys, BTN_GAMEPAD)) {
            for (int axis : {ABS_X, ABS_Y}) {
                input_absinfo info{};
                if (::ioctl(dev.fd, EVIOCGABS(axis), &info) >= 0) dev.translator.SetStickRange(axis, info.minimum, info.maximum);
            }
        }
        // Keeps key presses from also reaching the text console underneath.
        ::ioctl(dev.fd, EVIOCGRAB, 1);
        inputs_.emplace(name, dev);
    }
    ::closedir(dir);
}

void DrmBackend::CloseInputDevices() {
    for (auto& [name, dev] : inputs_) ::close(dev.fd);
    inputs_.clear();
}

InputAction DrmBackend::PollInput() {
    if (suspended_) return InputAction::None;
    if (std::chrono::steady_clock::now() >= next_scan_) ScanInputDevices();
    for (auto it = inputs_.begin(); it != inputs_.end();) {
        input_event ev{};
        ssize_t n;
        while ((n = ::read(it->second.fd, &ev, sizeof(ev))) == static_cast<ssize_t>(sizeof(ev))) {
            const InputAction action = it->second.translator.Translate(ev.type, ev.code, ev.value);
            if (action != InputAction::None) return action;
        }
        if (n < 0 && errno == ENODEV) { // unplugged
            ::close(it->second.fd);
            it = inputs_.erase(it);
        } else {
            ++it;
        }
    }
    return InputAction::None;
}

bool DrmBackend::SwapBuffers() {
    if (suspended_ || !eglSwapBuffers(egl_display_, egl_surface_)) return false;
    gbm_bo* bo = gbm_surface_lock_front_buffer(gbm_surf_);
    if (!bo) return false;
    const uint32_t fb = FramebufferFor(drm_fd_, bo);
    bool ok = false;
    if (fb && need_modeset_) {
        ok = drmModeSetCrtc(drm_fd_, crtc_id_, fb, 0, 0, &conn_id_, 1, &mode_) == 0;
        if (!ok) std::cerr << "[DrmBackend] Setting the mode failed: " << std::strerror(errno) << "\n";
        need_modeset_ = !ok;
    } else if (fb) {
        flip_pending_ = true;
        ok = drmModePageFlip(drm_fd_, crtc_id_, fb, DRM_MODE_PAGE_FLIP_EVENT, &flip_pending_) == 0;
        if (!ok) need_modeset_ = true; // the screen was reconfigured under us
        drmEventContext events{};
        events.version = 2;
        events.page_flip_handler = OnPageFlip;
        const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (ok && flip_pending_) {
            pollfd p{drm_fd_, POLLIN, 0};
            if (::poll(&p, 1, 100) > 0) drmHandleEvent(drm_fd_, &events);
            else if (std::chrono::steady_clock::now() > give_up) {
                std::cerr << "[DrmBackend] The screen stopped answering\n";
                need_modeset_ = true;
                break;
            }
        }
    }
    if (!ok) {
        gbm_surface_release_buffer(gbm_surf_, bo);
        return false;
    }
    if (shown_bo_) gbm_surface_release_buffer(gbm_surf_, shown_bo_);
    shown_bo_ = bo;
    return true;
}

void DrmBackend::Suspend() {
    if (suspended_) return;
    suspended_ = true;
    CloseInputDevices();
    drmDropMaster(drm_fd_);
}

void DrmBackend::Resume() {
    if (!suspended_) return;
    suspended_ = false;
    need_modeset_ = true;
    if (drmSetMaster(drm_fd_) != 0) std::cerr << "[DrmBackend] Cannot take the screen back: " << std::strerror(errno) << "\n";
    ScanInputDevices();
}

void DrmBackend::Shutdown() {
    CloseInputDevices();
    if (saved_crtc_) {
        if (!need_modeset_) {
            drmModeSetCrtc(drm_fd_, saved_crtc_->crtc_id, saved_crtc_->buffer_id, saved_crtc_->x, saved_crtc_->y,
                           &conn_id_, 1, &saved_crtc_->mode);
        }
        drmModeFreeCrtc(saved_crtc_);
        saved_crtc_ = nullptr;
    }
    if (egl_display_ != EGL_NO_DISPLAY) {
        eglMakeCurrent(egl_display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (egl_surface_ != EGL_NO_SURFACE) eglDestroySurface(egl_display_, egl_surface_);
        if (egl_context_ != EGL_NO_CONTEXT) eglDestroyContext(egl_display_, egl_context_);
    }
    if (shown_bo_) gbm_surface_release_buffer(gbm_surf_, shown_bo_);
    shown_bo_ = nullptr;
    if (gbm_surf_) gbm_surface_destroy(gbm_surf_);
    gbm_surf_ = nullptr;
    if (egl_display_ != EGL_NO_DISPLAY) eglTerminate(egl_display_);
    egl_display_ = EGL_NO_DISPLAY;
    egl_context_ = EGL_NO_CONTEXT;
    egl_surface_ = EGL_NO_SURFACE;
    if (gbm_dev_) gbm_device_destroy(gbm_dev_);
    gbm_dev_ = nullptr;
    if (drm_fd_ >= 0) ::close(drm_fd_);
    drm_fd_ = -1;
    crtc_id_ = 0;
}

} // namespace btvos::core
#endif
