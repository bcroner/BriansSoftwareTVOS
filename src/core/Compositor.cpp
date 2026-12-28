// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/core/Compositor.hpp"
#ifdef __APPLE__
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

namespace btvos::core {

void Compositor::BeginFrame(int width, int height) {
    viewport_w_ = width;
    viewport_h_ = height;
    glViewport(0, 0, width, height);
    glClearColor(0.04f, 0.05f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, static_cast<double>(width), static_cast<double>(height), 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

void Compositor::DrawRect(float x, float y, float w, float h, float r, float g, float b, float a) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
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
        DrawRect(x - 6.0f, y - 6.0f, w + 12.0f, h + 12.0f, 0.18f, 0.85f, 0.42f, 0.90f);
    }
    DrawRect(x, y, w, h, r, g, b, 1.0f);
}

void Compositor::EndFrame() {
    glFlush();
}

} // namespace btvos::core
