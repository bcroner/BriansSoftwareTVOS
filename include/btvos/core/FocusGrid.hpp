// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace btvos::core {

enum class NavDirection { Up, Down, Left, Right, Select, Back, PlayPause, Refresh };

struct FocusItem {
    uint64_t id{0};
    std::string title;
    std::string subtitle;
    std::string action_uri;
    float r{0.15f}, g{0.25f}, b{0.35f};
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
    void AddShelf(FocusShelf shelf);
    void HandleInput(NavDirection dir);
    void Update(float dt);

    const std::vector<FocusShelf>& Shelves() const { return shelves_; }
    size_t ActiveShelfIndex() const { return active_shelf_; }
    const FocusItem* CurrentItem() const;

private:
    std::vector<FocusShelf> shelves_;
    size_t active_shelf_{0};
};

} // namespace btvos::core
