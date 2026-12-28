// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

namespace btvos::core {

class Compositor {
public:
    void BeginFrame(int width, int height);
    void DrawRect(float x, float y, float w, float h, float r, float g, float b, float a = 1.0f);
    void DrawRoundedCard(float x, float y, float w, float h, float r, float g, float b, bool focused);
    void EndFrame();

private:
    int viewport_w_{1920};
    int viewport_h_{1080};
};

} // namespace btvos::core
