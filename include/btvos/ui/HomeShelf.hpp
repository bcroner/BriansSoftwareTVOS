// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "btvos/core/Compositor.hpp"
#include "btvos/core/FocusGrid.hpp"
#include "btvos/media/MediaEngine.hpp"
#include "btvos/media/SpatialAudio.hpp"

namespace btvos::ui {

class HomeShelf {
public:
    void PopulateDefaults(core::FocusGrid& grid);
    void TriggerAudioOverlay(float duration_sec = 2.6f);
    void Update(float dt);
    void Render(core::Compositor& comp, const core::FocusGrid& grid,
                const media::MediaEngine& media, const media::SpatialAudio& audio,
                int screen_w, int screen_h);

private:
    void RenderSpatialVuMeters(core::Compositor& comp, const media::SpatialAudio& audio,
                               float x, float y, float w, float h);
    void RenderAudioOverlay(core::Compositor& comp, const media::SpatialAudio& audio,
                            float screen_w, float screen_h);

    float audio_overlay_timer_{0.0f};
};

} // namespace btvos::ui
