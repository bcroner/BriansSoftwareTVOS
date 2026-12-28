// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "btvos/core/Compositor.hpp"
#include "btvos/core/FocusGrid.hpp"
#include "btvos/media/MediaEngine.hpp"

namespace btvos::ui {

class HomeShelf {
public:
    void PopulateDefaults(core::FocusGrid& grid);
    void Render(core::Compositor& comp, const core::FocusGrid& grid,
                const media::MediaEngine& media, int screen_w, int screen_h);
};

} // namespace btvos::ui
