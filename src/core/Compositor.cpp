// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/core/Compositor.hpp"
#include <algorithm>
#include <cmath>
#ifdef __APPLE__
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

namespace btvos::core {
namespace {

constexpr size_t kMaxImages = 96;

void RoundedRect(float x, float y, float w, float h, float radius) {
    radius = std::min({radius, w * 0.5f, h * 0.5f});
    constexpr int kSteps = 6;
    const float cx[4] = {x + w - radius, x + radius, x + radius, x + w - radius};
    const float cy[4] = {y + h - radius, y + h - radius, y + radius, y + radius};
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(x + w * 0.5f, y + h * 0.5f);
    for (int corner = 0; corner < 4; ++corner) {
        for (int i = 0; i <= kSteps; ++i) {
            const float a = (static_cast<float>(corner) + static_cast<float>(i) / kSteps) * 1.5707963f;
            glVertex2f(cx[corner] + std::cos(a) * radius, cy[corner] + std::sin(a) * radius);
        }
    }
    glVertex2f(x + w, y + h - radius);
    glEnd();
}

unsigned int NewTexture() {
    unsigned int id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return id;
}

} // namespace

void Compositor::BeginFrame(int width_px, int height_px) {
    width_px = std::max(width_px, 1);
    height_px = std::max(height_px, 1);
    ++frame_;
    height_px_ = height_px;
    px_per_unit_ = static_cast<float>(height_px) / kCanvasHeight;
    canvas_w_ = static_cast<float>(width_px) / px_per_unit_;

    glViewport(0, 0, width_px, height_px);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.04f, 0.05f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, canvas_w_, kCanvasHeight, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

void Compositor::EndFrame() {
    glFlush();
}

void Compositor::DrawRect(float x, float y, float w, float h, float r, float g, float b, float a) {
    glColor4f(r, g, b, a);
    glBegin(GL_QUADS);
    glVertex2f(x, y);
    glVertex2f(x + w, y);
    glVertex2f(x + w, y + h);
    glVertex2f(x, y + h);
    glEnd();
}

void Compositor::DrawRoundedCard(float x, float y, float w, float h, float r, float g, float b, bool focused) {
    if (focused) {
        glColor4f(0.18f, 0.85f, 0.42f, 0.95f);
        RoundedRect(x - 5.0f, y - 5.0f, w + 10.0f, h + 10.0f, 13.0f);
    }
    glColor4f(r, g, b, 1.0f);
    RoundedRect(x, y, w, h, 9.0f);
}

void Compositor::DrawScrim(float x, float y, float w, float h, float alpha) {
    glBegin(GL_QUADS);
    glColor4f(0.0f, 0.0f, 0.0f, 0.0f);
    glVertex2f(x, y);
    glVertex2f(x + w, y);
    glColor4f(0.0f, 0.0f, 0.0f, alpha);
    glVertex2f(x + w, y + h);
    glVertex2f(x, y + h);
    glEnd();
}

void Compositor::PushClip(float x, float y, float w, float h) {
    glEnable(GL_SCISSOR_TEST);
    glScissor(static_cast<int>(std::floor(x * px_per_unit_)),
              height_px_ - static_cast<int>(std::ceil((y + h) * px_per_unit_)),
              std::max(0, static_cast<int>(std::ceil(w * px_per_unit_))),
              std::max(0, static_cast<int>(std::ceil(h * px_per_unit_))));
}

void Compositor::PopClip() {
    glDisable(GL_SCISSOR_TEST);
}

void Compositor::DrawTexture(unsigned int tex, float x, float y, float w, float h,
                             float u0, float v0, float u1, float v1, float alpha) {
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor4f(1.0f, 1.0f, 1.0f, alpha);
    glBegin(GL_QUADS);
    glTexCoord2f(u0, v0); glVertex2f(x, y);
    glTexCoord2f(u1, v0); glVertex2f(x + w, y);
    glTexCoord2f(u1, v1); glVertex2f(x + w, y + h);
    glTexCoord2f(u0, v1); glVertex2f(x, y + h);
    glEnd();
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_TEXTURE_2D);
}

void Compositor::UploadVideoFrame(const uint8_t* rgba, int width, int height, float aspect) {
    if (!rgba || width <= 0 || height <= 0) return;
    if (video_tex_ == 0) video_tex_ = NewTexture();
    else glBindTexture(GL_TEXTURE_2D, video_tex_);
    if (width != video_tex_w_ || height != video_tex_h_) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        video_tex_w_ = width;
        video_tex_h_ = height;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    video_w_ = width;
    video_h_ = height;
    video_aspect_ = aspect > 0.0f ? aspect : 16.0f / 9.0f;
}

void Compositor::DrawVideoFrame(float x, float y, float w, float h, float alpha) {
    DrawRect(x, y, w, h, 0.0f, 0.0f, 0.0f, 1.0f);
    if (!HasVideoFrame()) return;
    const float fit_w = std::min(w, h * video_aspect_);
    const float fit_h = fit_w / video_aspect_;
    DrawTexture(video_tex_, x + (w - fit_w) * 0.5f, y + (h - fit_h) * 0.5f, fit_w, fit_h, 0.0f, 0.0f, 1.0f, 1.0f, alpha);
}

void Compositor::UploadImage(const std::string& key, const uint8_t* rgba, int width, int height) {
    if (!rgba || width <= 0 || height <= 0) return;
    if (images_.size() >= kMaxImages && !images_.count(key)) {
        const auto oldest = std::min_element(images_.begin(), images_.end(),
            [](const auto& a, const auto& b) { return a.second.last_used < b.second.last_used; });
        glDeleteTextures(1, &oldest->second.id);
        images_.erase(oldest);
    }
    Texture& t = images_[key];
    if (t.id == 0) t.id = NewTexture();
    else glBindTexture(GL_TEXTURE_2D, t.id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindTexture(GL_TEXTURE_2D, 0);
    t.w = width;
    t.h = height;
    t.last_used = frame_;
}

bool Compositor::DrawImage(const std::string& key, float x, float y, float w, float h, float alpha) {
    const auto it = images_.find(key);
    if (it == images_.end()) return false;
    it->second.last_used = frame_;
    const float have = static_cast<float>(it->second.w) / static_cast<float>(it->second.h);
    const float want = w / h;
    const float cut_u = have > want ? (1.0f - want / have) * 0.5f : 0.0f;
    const float cut_v = have < want ? (1.0f - have / want) * 0.5f : 0.0f;
    DrawTexture(it->second.id, x, y, w, h, cut_u, cut_v, 1.0f - cut_u, 1.0f - cut_v, alpha);
    return true;
}

} // namespace btvos::core
