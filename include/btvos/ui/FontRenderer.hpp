// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <string_view>

namespace btvos::ui {

class FontRenderer {
public:
    static void DrawText(std::string_view text, float x, float y, float scale,
                         float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f);
    static float MeasureWidth(std::string_view text, float scale);
};

} // namespace btvos::ui
