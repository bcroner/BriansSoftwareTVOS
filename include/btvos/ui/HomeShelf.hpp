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
    void Render(core::Compositor& comp, const core::FocusGrid& grid,
                const media::MediaEngine& media, const media::SpatialAudio& audio,
                int screen_w, int screen_h);

private:
    void RenderSpatialVuMeters(core::Compositor& comp, const media::SpatialAudio& audio,
                               float x, float y, float w, float h);
};

} // namespace btvos::ui
