// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <cstdint>
#include <map>
#include <string>

namespace btvos::core {

// Draws on a canvas that is always 900 units high, whatever the screen: the same picture fills a
// 720p window and a 4K television.
class Compositor {
public:
    static constexpr float kCanvasHeight = 900.0f;

    void BeginFrame(int width_px, int height_px);
    void EndFrame();
    float Width() const { return canvas_w_; }
    float Height() const { return kCanvasHeight; }

    void DrawRect(float x, float y, float w, float h, float r, float g, float b, float a = 1.0f);
    void DrawRoundedCard(float x, float y, float w, float h, float r, float g, float b, bool focused);
    // Darkens towards the bottom, so that text stays readable on a picture.
    void DrawScrim(float x, float y, float w, float h, float alpha);
    void PushClip(float x, float y, float w, float h);
    void PopClip();

    void UploadVideoFrame(const uint8_t* rgba, int width, int height, float aspect);
    void DropVideoFrame() { video_w_ = video_h_ = 0; }
    bool HasVideoFrame() const { return video_w_ > 0; }
    // Fitted inside the box, with bars where the shapes differ.
    void DrawVideoFrame(float x, float y, float w, float h, float alpha = 1.0f);

    void UploadImage(const std::string& key, const uint8_t* rgba, int width, int height);
    // Fills the box, cropping what does not fit. False when that image is not loaded.
    bool DrawImage(const std::string& key, float x, float y, float w, float h, float alpha = 1.0f);

private:
    struct Texture {
        unsigned int id{0};
        int w{0};
        int h{0};
        uint64_t last_used{0};
    };
    void DrawTexture(unsigned int tex, float x, float y, float w, float h, float u0, float v0, float u1, float v1, float alpha);

    float canvas_w_{1600.0f};
    float px_per_unit_{1.0f};
    int height_px_{900};
    uint64_t frame_{0};
    unsigned int video_tex_{0};
    int video_w_{0};
    int video_h_{0};
    int video_tex_w_{0};
    int video_tex_h_{0};
    float video_aspect_{16.0f / 9.0f};
    std::map<std::string, Texture> images_;
};

} // namespace btvos::core
