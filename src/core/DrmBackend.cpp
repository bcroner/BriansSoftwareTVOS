// SPDX-License-Identifier: AGPL-3.0-or-later
#ifdef BTVOS_DRM_BACKEND
#include "btvos/core/DrmBackend.hpp"
#include <dirent.h>
#include <fcntl.h>
#include <iostream>
#include <linux/input.h>
#include <sys/select.h>
#include <unistd.h>

namespace btvos::core {
namespace {

struct DrmFb {
    int fd;
    uint32_t fb_id;
};

void DrmFbDestroyCallback(gbm_bo* bo, void* data) {
    (void)bo;
    auto* fb = static_cast<DrmFb*>(data);
    if (fb) {
        if (fb->fb_id) drmModeRmFB(fb->fd, fb->fb_id);
        delete fb;
    }
}

uint32_t GetOrCreateFb(int drm_fd, gbm_bo* bo) {
    if (void* existing = gbm_bo_get_user_data(bo)) {
        return static_cast<DrmFb*>(existing)->fb_id;
    }
    uint32_t w = gbm_bo_get_width(bo);
    uint32_t h = gbm_bo_get_height(bo);
    uint32_t stride = gbm_bo_get_stride(bo);
    uint32_t handle = gbm_bo_get_handle(bo).u32;

    uint32_t fb_id = 0;
    if (drmModeAddFB(drm_fd, w, h, 24, 32, stride, handle, &fb_id) != 0) {
        return 0;
    }
    auto* fb = new DrmFb{drm_fd, fb_id};
    gbm_bo_set_user_data(bo, fb, DrmFbDestroyCallback);
    return fb_id;
}

void PageFlipHandler(int fd, unsigned int frame, unsigned int sec, unsigned int usec, void* data) {
    (void)fd; (void)frame; (void)sec; (void)usec;
    *static_cast<int*>(data) = 0;
}

} // namespace

DrmBackend::~DrmBackend() {
    Shutdown();
}

bool DrmBackend::Initialize(const char* card_path) {
    drm_fd_ = ::open(card_path, O_RDWR | O_CLOEXEC);
    if (drm_fd_ < 0) {
        std::cerr << "[DrmBackend] Failed to open " << card_path << "\n";
        return false;
    }

    drmModeRes* res = drmModeGetResources(drm_fd_);
    if (!res) return false;

    drmModeConnector* conn = nullptr;
    for (int i = 0; i < res->count_connectors; ++i) {
        conn = drmModeGetConnector(drm_fd_, res->connectors[i]);
        if (conn && conn->connection == DRM_MODE_CONNECTED && conn->count_modes > 0) {
            break;
        }
        if (conn) drmModeFreeConnector(conn);
        conn = nullptr;
    }
    if (!conn) {
        drmModeFreeResources(res);
        return false;
    }

    conn_id_ = conn->connector_id;
    mode_ = conn->modes[0];

    drmModeEncoder* enc = conn->encoder_id ? drmModeGetEncoder(drm_fd_, conn->encoder_id) : nullptr;
    if (enc && enc->crtc_id) {
        crtc_id_ = enc->crtc_id;
    } else if (res->count_crtcs > 0) {
        crtc_id_ = res->crtcs[0];
    }
    if (enc) drmModeFreeEncoder(enc);
    drmModeFreeConnector(conn);
    drmModeFreeResources(res);

    saved_crtc_ = drmModeGetCrtc(drm_fd_, crtc_id_);
    gbm_dev_ = gbm_create_device(drm_fd_);
    gbm_surf_ = gbm_surface_create(gbm_dev_, mode_.hdisplay, mode_.vdisplay,
                                   GBM_FORMAT_XRGB8888, GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING);

    egl_display_ = eglGetDisplay(reinterpret_cast<EGLNativeDisplayType>(gbm_dev_));
    eglInitialize(egl_display_, nullptr, nullptr);
    eglBindAPI(EGL_OPENGL_API);

    const EGLint cfg_attribs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
        EGL_NONE
    };
    EGLConfig cfg{};
    EGLint num_cfg = 0;
    eglChooseConfig(egl_display_, cfg_attribs, &cfg, 1, &num_cfg);

    egl_context_ = eglCreateContext(egl_display_, cfg, EGL_NO_CONTEXT, nullptr);
    egl_surface_ = eglCreateWindowSurface(egl_display_, cfg, reinterpret_cast<EGLNativeWindowType>(gbm_surf_), nullptr);
    eglMakeCurrent(egl_display_, egl_surface_, egl_surface_, egl_context_);

    OpenEvdevDevices();
    std::cout << "[DrmBackend] KMS mode active: " << mode_.hdisplay << "x" << mode_.vdisplay << "@" << mode_.vrefresh << "Hz\n";
    return true;
}

void DrmBackend::OpenEvdevDevices() {
    DIR* dir = ::opendir("/dev/input");
    if (!dir) return;
    while (dirent* ent = ::readdir(dir)) {
        if (std::string_view(ent->d_name).rfind("event", 0) == 0) {
            std::string path = std::string("/dev/input/") + ent->d_name;
            int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd >= 0) evdev_fds_.push_back(fd);
        }
    }
    ::closedir(dir);
}

InputAction DrmBackend::PollInput() {
    input_event ev{};
    for (int fd : evdev_fds_) {
        while (::read(fd, &ev, sizeof(ev)) == static_cast<ssize_t>(sizeof(ev))) {
            if (ev.type == EV_KEY && ev.value == 1) {
                switch (ev.code) {
                    case KEY_UP:
                    case BTN_DPAD_UP:     return InputAction::NavUp;
                    case KEY_DOWN:
                    case BTN_DPAD_DOWN:   return InputAction::NavDown;
                    case KEY_LEFT:
                    case BTN_DPAD_LEFT:   return InputAction::NavLeft;
                    case KEY_RIGHT:
                    case BTN_DPAD_RIGHT:  return InputAction::NavRight;
                    case KEY_ENTER:
                    case BTN_SOUTH:       return InputAction::Select;
                    case KEY_BACKSPACE:
                    case BTN_EAST:        return InputAction::Back;
                    case KEY_SPACE:
                    case KEY_PLAYPAUSE:   return InputAction::PlayPause;
                    case KEY_F:           return InputAction::ToggleFullscreen;
                    case KEY_VOLUMEUP:
                    case KEY_EQUAL:       return InputAction::VolumeUp;
                    case KEY_VOLUMEDOWN:
                    case KEY_MINUS:       return InputAction::VolumeDown;
                    case KEY_O:           return InputAction::CycleAudioOutput;
                    case KEY_M:
                    case KEY_MENU:        return InputAction::ToggleControlCenter;
                    case KEY_ESC:         return InputAction::Quit;
                    default:              break;
                }
            }
        }
    }
    return InputAction::None;
}

void DrmBackend::SwapBuffers() {
    eglSwapBuffers(egl_display_, egl_surface_);
    gbm_bo* next_bo = gbm_surface_lock_front_buffer(gbm_surf_);
    uint32_t fb_id = GetOrCreateFb(drm_fd_, next_bo);

    if (!prev_bo_) {
        drmModeSetCrtc(drm_fd_, crtc_id_, fb_id, 0, 0, &conn_id_, 1, &mode_);
    } else {
        int waiting = 1;
        drmModePageFlip(drm_fd_, crtc_id_, fb_id, DRM_MODE_PAGE_FLIP_EVENT, &waiting);
        drmEventContext ev_ctx{};
        ev_ctx.version = 2;
        ev_ctx.page_flip_handler = PageFlipHandler;
        while (waiting) {
            fd_set fds;
            FD_ZERO(&fds);
            FD_SET(drm_fd_, &fds);
            ::select(drm_fd_ + 1, &fds, nullptr, nullptr, nullptr);
            drmHandleEvent(drm_fd_, &ev_ctx);
        }
        gbm_surface_release_buffer(gbm_surf_, prev_bo_);
    }
    prev_bo_ = next_bo;
    prev_fb_ = fb_id;
}

void DrmBackend::Shutdown() {
    for (int fd : evdev_fds_) ::close(fd);
    evdev_fds_.clear();
    if (saved_crtc_ && drm_fd_ >= 0) {
        drmModeSetCrtc(drm_fd_, saved_crtc_->crtc_id, saved_crtc_->buffer_id,
                       saved_crtc_->x, saved_crtc_->y, &conn_id_, 1, &saved_crtc_->mode);
        drmModeFreeCrtc(saved_crtc_);
        saved_crtc_ = nullptr;
    }
    if (egl_display_ != EGL_NO_DISPLAY) {
        eglMakeCurrent(egl_display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (egl_surface_ != EGL_NO_SURFACE) eglDestroySurface(egl_display_, egl_surface_);
        if (egl_context_ != EGL_NO_CONTEXT) eglDestroyContext(egl_display_, egl_context_);
        eglTerminate(egl_display_);
        egl_display_ = EGL_NO_DISPLAY;
    }
    if (gbm_surf_) { gbm_surface_destroy(gbm_surf_); gbm_surf_ = nullptr; }
    if (gbm_dev_) { gbm_device_destroy(gbm_dev_); gbm_dev_ = nullptr; }
    if (drm_fd_ >= 0) { ::close(drm_fd_); drm_fd_ = -1; }
}

} // namespace btvos::core
#endif
