// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <string>
#include <string_view>

namespace btvos::ui {

// A 5x7 capital-letter face covering printable ASCII.
class FontRenderer {
public:
    static void DrawText(std::string_view text, float x, float y, float scale,
                         float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f);
    static float MeasureWidth(std::string_view text, float scale);
    // Shortened with "..." where it would run past `max_width`.
    static std::string Fit(std::string_view text, float scale, float max_width);
    // Upper case ASCII: accents dropped, typographic marks simplified, line breaks as spaces, the rest as '?'.
    static std::string Fold(std::string_view utf8);
};

} // namespace btvos::ui
