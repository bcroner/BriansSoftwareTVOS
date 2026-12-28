// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/ui/HomeShelf.hpp"
#include "btvos/ui/FontRenderer.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace btvos::ui {
namespace {

std::string FormattedLocalClock() {
    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm local_tm{};
#if defined(_WIN32)
    localtime_s(&local_tm, &tt);
#else
    localtime_r(&tt, &local_tm);
#endif
    std::ostringstream oss;
    oss << std::put_time(&local_tm, "%I:%M %p");
    return oss.str();
}

} // namespace

void HomeShelf::PopulateDefaults(core::FocusGrid& grid) {
    grid.AddShelf({
        "TOP APPS",
        {
            {1, "BRIANSFLIX", "4K HDR + SPATIAL AUDIO", "bflix://home", 0.72f, 0.12f, 0.18f},
            {2, "BRIANSMUSIC", "LOSSLESS HI-FI STREAMING", "bmusic://home", 0.14f, 0.58f, 0.34f},
            {3, "BRIANSGAMEENGINE", "LIVING ROOM ARCADE", "bgame://launcher", 0.18f, 0.38f, 0.78f},
            {4, "FREESPEECHPLACE", "LIVE STREAMS & CHANNELS", "bfsp://feed", 0.22f, 0.24f, 0.30f},
            {5, "SETTINGS", "DISPLAY, EARC & NETWORK", "btvos://settings", 0.32f, 0.35f, 0.40f}
        }
    });

    grid.AddShelf({
        "UP NEXT ON BRIANSFLIX",
        {
            {101, "GEN CINEMATIC CONTINUITY", "INTERACTIVE SCI-FI SHOWCASE", "bflix://play/gcc-showcase/master.m3u8", 0.12f, 0.44f, 0.52f},
            {102, "UNIVERSE COMPUTER SIM", "LIVE TELEMETRY & RENDER FEED", "bflix://play/ucs-live/master.m3u8", 0.20f, 0.52f, 0.28f},
            {103, "PSYCHO TOWN", "METAVERSE PREMIERE", "bgame://launch/psychotown", 0.48f, 0.18f, 0.56f}
        }
    });
}

void HomeShelf::TriggerAudioOverlay(float duration_sec) {
    audio_overlay_timer_ = duration_sec;
}

void HomeShelf::Update(float dt) {
    if (audio_overlay_timer_ > 0.0f) {
        audio_overlay_timer_ = std::max(0.0f, audio_overlay_timer_ - dt);
    }
}

void HomeShelf::RenderSpatialVuMeters(core::Compositor& comp, const media::SpatialAudio& audio,
                                      float x, float y, float w, float h) {
    comp.DrawRect(x, y, w, h, 0.05f, 0.07f, 0.11f, 0.88f);
    FontRenderer::DrawText("9.1.4 SURROUND UDP", x + 10.0f, y + 8.0f, 1.6f, 0.55f, 0.85f, 1.0f, 0.95f);

    const auto levels = audio.GetChannelLevels();
    const float bar_area_y = y + 26.0f;
    const float bar_max_h = h - 44.0f;
    const float slot_w = (w - 20.0f) / static_cast<float>(media::SpatialAudio::kNumChannels);
    const float bar_w = std::max(6.0f, slot_w - 5.0f);

    for (size_t i = 0; i < media::SpatialAudio::kNumChannels; ++i) {
        float bx = x + 10.0f + static_cast<float>(i) * slot_w;
        comp.DrawRect(bx, bar_area_y, bar_w, bar_max_h, 0.14f, 0.18f, 0.25f, 0.85f);

        float lvl = std::clamp(levels[i], 0.0f, 1.0f);
        float fill_h = bar_max_h * lvl;
        float r = (lvl > 0.82f) ? 0.95f : ((lvl > 0.55f) ? 0.95f : 0.18f);
        float g = (lvl > 0.82f) ? 0.25f : ((lvl > 0.55f) ? 0.82f : 0.88f);
        float b = (lvl > 0.55f) ? 0.20f : 0.48f;
        comp.DrawRect(bx, bar_area_y + (bar_max_h - fill_h), bar_w, fill_h, r, g, b, 0.95f);

        FontRenderer::DrawText(media::SpatialAudio::kChannelLabels[i], bx, y + h - 14.0f, 1.2f, 0.78f, 0.84f, 0.92f, 0.90f);
    }
}

void HomeShelf::RenderAudioOverlay(core::Compositor& comp, const media::SpatialAudio& audio,
                                   float screen_w, float screen_h) {
    if (audio_overlay_timer_ <= 0.0f) return;

    float alpha = std::min(1.0f, audio_overlay_timer_ * 2.0f);
    float box_w = 540.0f;
    float box_h = 205.0f;
    float bx = (screen_w - box_w) * 0.5f;
    float by = (screen_h - box_h) * 0.5f;

    comp.DrawRect(bx - 4.0f, by - 4.0f, box_w + 8.0f, box_h + 8.0f, 0.20f, 0.78f, 0.48f, 0.85f * alpha);
    comp.DrawRect(bx, by, box_w, box_h, 0.05f, 0.07f, 0.12f, 0.95f * alpha);

    int pct = static_cast<int>(std::round(audio.Volume() * 100.0f));
    FontRenderer::DrawText("MASTER VOLUME: " + std::to_string(pct) + " PCT",
                           bx + 24.0f, by + 20.0f, 2.5f, 1.0f, 1.0f, 1.0f, alpha);

    float bar_w = box_w - 48.0f;
    comp.DrawRect(bx + 24.0f, by + 50.0f, bar_w, 16.0f, 0.16f, 0.20f, 0.28f, alpha);
    comp.DrawRect(bx + 24.0f, by + 50.0f, bar_w * audio.Volume(), 16.0f, 0.22f, 0.88f, 0.48f, alpha);

    FontRenderer::DrawText("SPATIAL AUDIO OUTPUT (O / Y BUTTON):",
                           bx + 24.0f, by + 84.0f, 1.8f, 0.65f, 0.78f, 0.92f, alpha);

    const auto& outputs = audio.Outputs();
    for (size_t i = 0; i < outputs.size(); ++i) {
        float row_y = by + 110.0f + static_cast<float>(i) * 28.0f;
        bool selected = (i == audio.ActiveOutputIndex());
        if (selected) {
            comp.DrawRect(bx + 20.0f, row_y - 4.0f, box_w - 40.0f, 24.0f, 0.16f, 0.45f, 0.32f, 0.90f * alpha);
        }
        std::string prefix = selected ? "> " : "  ";
        FontRenderer::DrawText(prefix + outputs[i].label, bx + 28.0f, row_y, 2.0f,
                               selected ? 0.35f : 0.78f, selected ? 1.0f : 0.82f, selected ? 0.62f : 0.88f, alpha);
    }
}

void HomeShelf::Render(core::Compositor& comp, const core::FocusGrid& grid,
                       const media::MediaEngine& media, const media::SpatialAudio& audio,
                       int screen_w, int screen_h) {
    const float sw = static_cast<float>(screen_w);
    const float sh = static_cast<float>(screen_h);

    if (media.IsFullscreen() && !media.ActiveUri().empty()) {
        comp.DrawVideoFrame(0.0f, 0.0f, sw, sh, 1.0f);
        comp.DrawRect(0.0f, sh - 96.0f, sw, 96.0f, 0.02f, 0.03f, 0.05f, 0.82f);
        std::string hud = std::string(media.IsPlaying() ? "PLAYING [" : "PAUSED [") +
                          media.HardwareBackend() + "]: " + media.ActiveUri();
        FontRenderer::DrawText(hud, 40.0f, sh - 68.0f, 2.2f, 0.90f, 0.96f, 1.0f, 0.95f);
        FontRenderer::DrawText("F: PIP   SPACE: PAUSE   -/+: VOL   O: AUDIO OUT   BACKSPACE: EXIT",
                               40.0f, sh - 34.0f, 1.7f, 0.65f, 0.75f, 0.88f, 0.90f);
        RenderSpatialVuMeters(comp, audio, sw - 430.0f, sh - 88.0f, 390.0f, 80.0f);
        RenderAudioOverlay(comp, audio, sw, sh);
        return;
    }

    FontRenderer::DrawText("BRIANSSOFTWARETVOS 0.5", 64.0f, 22.0f, 2.5f, 0.65f, 0.72f, 0.85f, 0.90f);
    std::string clock_str = FormattedLocalClock();
    float clock_w = FontRenderer::MeasureWidth(clock_str, 3.0f);
    FontRenderer::DrawText(clock_str, sw - 64.0f - clock_w, 20.0f, 3.0f, 0.95f, 0.97f, 1.0f, 0.95f);

    const auto* current = grid.CurrentItem();
    float hr = current ? current->r * 0.65f : 0.10f;
    float hg = current ? current->g * 0.65f : 0.18f;
    float hb = current ? current->b * 0.65f : 0.26f;
    float hero_y = 58.0f;
    float hero_h = sh * 0.34f;
    comp.DrawRect(60.0f, hero_y, sw - 120.0f, hero_h, hr, hg, hb, 0.95f);

    if (!media.ActiveUri().empty()) {
        comp.DrawVideoFrame(60.0f, hero_y, sw - 120.0f, hero_h, 0.55f);
    }

    RenderSpatialVuMeters(comp, audio, sw - 470.0f, hero_y + 18.0f, 390.0f, 92.0f);

    if (current) {
        FontRenderer::DrawText(current->title, 96.0f, hero_y + 36.0f, 5.0f, 1.0f, 1.0f, 1.0f, 1.0f);
        FontRenderer::DrawText(current->subtitle, 96.0f, hero_y + 92.0f, 2.8f, 0.82f, 0.88f, 0.95f, 0.92f);
        FontRenderer::DrawText("OUT: " + audio.ActiveOutput().label + "   (-/+ VOL, O OUTPUT)",
                               96.0f, hero_y + hero_h - 42.0f, 2.0f, 0.70f, 0.95f, 0.78f, 0.90f);
    }

    if (!media.ActiveUri().empty()) {
        std::string status = std::string(media.IsPlaying() ? "HLS [" : "PAUSED [") +
                             media.HardwareBackend() + "]: " + media.ActiveUri() + " (F: FULLSCREEN)";
        float status_w = FontRenderer::MeasureWidth(status, 2.0f);
        FontRenderer::DrawText(status, sw - 96.0f - status_w, hero_y + hero_h - 42.0f, 2.0f, 0.25f, 0.95f, 0.55f, 1.0f);
    }

    const auto& shelves = grid.Shelves();
    float start_y = hero_y + hero_h + 48.0f;
    for (size_t s = 0; s < shelves.size(); ++s) {
        const auto& shelf = shelves[s];
        float shelf_y = start_y + static_cast<float>(s) * 235.0f;
        FontRenderer::DrawText(shelf.category, 80.0f, shelf_y - 30.0f, 2.6f, 0.80f, 0.85f, 0.92f, 0.90f);

        for (size_t i = 0; i < shelf.items.size(); ++i) {
            const auto& item = shelf.items[i];
            float base_w = 310.0f;
            float base_h = 165.0f;
            float w = base_w * item.focus_scale;
            float h = base_h * item.focus_scale;
            float x = 80.0f + static_cast<float>(i) * 350.0f - shelf.scroll_offset_x - (w - base_w) * 0.5f;
            float y = shelf_y - (h - base_h) * 0.5f;

            bool focused = (s == grid.ActiveShelfIndex() && i == shelf.active_index);
            comp.DrawRoundedCard(x, y, w, h, item.r, item.g, item.b, focused);
            FontRenderer::DrawText(item.title, x + 16.0f, y + h - 36.0f, 2.2f, 1.0f, 1.0f, 1.0f, 0.96f);
        }
    }

    RenderAudioOverlay(comp, audio, sw, sh);
}

} // namespace btvos::ui
