// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <cstddef>
#include <string>
#include <vector>

namespace btvos::core {

enum class NavDirection { Up, Down, Left, Right, Select, Refresh };

struct FocusItem {
    std::string id;
    std::string title;
    std::string subtitle;
    std::string action_uri;
    float r{0.15f}, g{0.25f}, b{0.35f};
    std::string image_url{};
    float focus_scale{1.0f};
};

struct FocusShelf {
    std::string category;
    std::vector<FocusItem> items;
    size_t active_index{0};
    float scroll_offset_x{0.0f};
};

class FocusGrid {
public:
    static constexpr float kCardPitch = 336.0f;
    static constexpr float kShelfPitch = 238.0f;

    // Adds a shelf, or replaces the one of the same name while keeping the focus on the same item.
    // A shelf without items is taken away.
    void SetShelf(const std::string& category, std::vector<FocusItem> items);
    bool FocusShelfNamed(const std::string& category);
    void HandleInput(NavDirection dir);
    // `row_width` is how much of a shelf fits on screen.
    void Update(float dt, float row_width);

    const std::vector<FocusShelf>& Shelves() const { return shelves_; }
    size_t ActiveShelfIndex() const { return active_shelf_; }
    float ScrollOffsetY() const { return scroll_offset_y_; }
    const FocusItem* CurrentItem() const;

private:
    std::vector<FocusShelf> shelves_;
    size_t active_shelf_{0};
    float scroll_offset_y_{0.0f};
};

} // namespace btvos::core
