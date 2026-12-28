// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <cstdint>

namespace btvos::core {

class Compositor {
public:
    void BeginFrame(int width, int height);
    void DrawRect(float x, float y, float w, float h, float r, float g, float b, float a = 1.0f);
    void DrawRoundedCard(float x, float y, float w, float h, float r, float g, float b, bool focused);
    void UploadVideoFrame(const uint8_t* rgba, int width, int height);
    void DrawVideoFrame(float x, float y, float w, float h, float alpha = 1.0f);
    void EndFrame();

private:
    int viewport_w_{1920};
    int viewport_h_{1080};
    unsigned int video_tex_{0};
    int video_w_{0};
    int video_h_{0};
};

} // namespace btvos::core
