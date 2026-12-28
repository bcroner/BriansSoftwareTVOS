// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/ui/HomeShelf.hpp"

namespace btvos::ui {

void HomeShelf::PopulateDefaults(core::FocusGrid& grid) {
    grid.AddShelf({
        "Top Apps",
        {
            {1, "BriansFlix", "4K HDR + Spatial Audio", "bflix://home", 0.72f, 0.12f, 0.18f},
            {2, "BriansStreamingMusic", "Lossless Hi-Fi", "bmusic://home", 0.14f, 0.58f, 0.34f},
            {3, "BriansGameEngine", "Living Room Arcade", "bgame://launcher", 0.18f, 0.38f, 0.78f},
            {4, "BriansFreeSpeechPlace", "Live Streams & Channels", "bfsp://feed", 0.22f, 0.24f, 0.30f},
            {5, "Settings", "Display, eARC & Network", "btvos://settings", 0.32f, 0.35f, 0.40f}
        }
    });

    grid.AddShelf({
        "Up Next on BriansFlix",
        {
            {101, "Generative Cinematic Continuity", "Interactive Sci-Fi Showcase", "bflix://play/gcc-showcase/master.m3u8", 0.12f, 0.44f, 0.52f},
            {102, "Universe Computer Simulation", "Live Telemetry & Render Feed", "bflix://play/ucs-live/master.m3u8", 0.20f, 0.52f, 0.28f},
            {103, "Psycho Town", "Metaverse Premiere", "bgame://launch/psychotown", 0.48f, 0.18f, 0.56f}
        }
    });
}

void HomeShelf::Render(core::Compositor& comp, const core::FocusGrid& grid, int screen_w, int screen_h) {
    const auto* current = grid.CurrentItem();
    float hr = current ? current->r * 0.65f : 0.10f;
    float hg = current ? current->g * 0.65f : 0.18f;
    float hb = current ? current->b * 0.65f : 0.26f;
    comp.DrawRect(60.0f, 40.0f, static_cast<float>(screen_w) - 120.0f, static_cast<float>(screen_h) * 0.38f, hr, hg, hb, 0.95f);

    const auto& shelves = grid.Shelves();
    float start_y = static_cast<float>(screen_h) * 0.46f;
    for (size_t s = 0; s < shelves.size(); ++s) {
        const auto& shelf = shelves[s];
        float shelf_y = start_y + static_cast<float>(s) * 240.0f;

        for (size_t i = 0; i < shelf.items.size(); ++i) {
            const auto& item = shelf.items[i];
            float base_w = 310.0f;
            float base_h = 174.0f;
            float w = base_w * item.focus_scale;
            float h = base_h * item.focus_scale;
            float x = 80.0f + static_cast<float>(i) * 350.0f - shelf.scroll_offset_x - (w - base_w) * 0.5f;
            float y = shelf_y - (h - base_h) * 0.5f;

            bool focused = (s == grid.ActiveShelfIndex() && i == shelf.active_index);
            comp.DrawRoundedCard(x, y, w, h, item.r, item.g, item.b, focused);
        }
    }
}

} // namespace btvos::ui
