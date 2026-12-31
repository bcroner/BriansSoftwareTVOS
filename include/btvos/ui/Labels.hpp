// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "btvos/core/ConfigStore.hpp"
#include <array>

namespace btvos::ui {

inline constexpr size_t kControlRows = 8;

#ifdef BTVOS_DRM_BACKEND
inline constexpr std::array<const char*, core::kDisplayModeCount> kDisplayLabels = {
    "THE SCREEN'S OWN MODE", "1920X1080", "1280X720"};
#else
inline constexpr std::array<const char*, core::kDisplayModeCount> kDisplayLabels = {
    "FULL SCREEN", "1920X1080 WINDOW", "1280X720 WINDOW"};
#endif

inline constexpr std::array<const char*, 4> kAerialLabels = {"15 SECONDS", "60 SECONDS", "3 MINUTES", "NEVER"};
inline constexpr std::array<float, 4> kAerialSeconds = {15.0f, 60.0f, 180.0f, 0.0f};

} // namespace btvos::ui
