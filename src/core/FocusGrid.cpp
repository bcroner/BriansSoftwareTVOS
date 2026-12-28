// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/core/FocusGrid.hpp"
#include <algorithm>

namespace btvos::core {

void FocusGrid::AddShelf(FocusShelf shelf) {
    shelves_.push_back(std::move(shelf));
}

void FocusGrid::HandleInput(NavDirection dir) {
    if (shelves_.empty()) return;
    auto& shelf = shelves_[active_shelf_];
    switch (dir) {
        case NavDirection::Up:
            if (active_shelf_ > 0) --active_shelf_;
            break;
        case NavDirection::Down:
            if (active_shelf_ + 1 < shelves_.size()) ++active_shelf_;
            break;
        case NavDirection::Left:
            if (!shelf.items.empty() && shelf.active_index > 0) --shelf.active_index;
            break;
        case NavDirection::Right:
            if (!shelf.items.empty() && shelf.active_index + 1 < shelf.items.size()) ++shelf.active_index;
            break;
        default:
            break;
    }
}

void FocusGrid::Update(float dt) {
    const float speed = std::clamp(dt * 12.0f, 0.0f, 1.0f);
    for (size_t s = 0; s < shelves_.size(); ++s) {
        auto& shelf = shelves_[s];
        float target_scroll = static_cast<float>(shelf.active_index) * 350.0f;
        shelf.scroll_offset_x += (target_scroll - shelf.scroll_offset_x) * speed;

        for (size_t i = 0; i < shelf.items.size(); ++i) {
            bool is_focused = (s == active_shelf_ && i == shelf.active_index);
            float target_scale = is_focused ? 1.12f : 1.0f;
            shelf.items[i].focus_scale += (target_scale - shelf.items[i].focus_scale) * speed;
        }
    }
}

const FocusItem* FocusGrid::CurrentItem() const {
    if (shelves_.empty()) return nullptr;
    const auto& shelf = shelves_[active_shelf_];
    if (shelf.items.empty()) return nullptr;
    return &shelf.items[shelf.active_index];
}

} // namespace btvos::core
