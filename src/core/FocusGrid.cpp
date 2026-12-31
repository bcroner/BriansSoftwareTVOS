// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/core/FocusGrid.hpp"
#include <algorithm>

namespace btvos::core {

void FocusGrid::SetShelf(const std::string& category, std::vector<FocusItem> items) {
    const auto it = std::find_if(shelves_.begin(), shelves_.end(), [&](const FocusShelf& s) { return s.category == category; });
    if (items.empty()) {
        if (it == shelves_.end()) return;
        const auto at = static_cast<size_t>(it - shelves_.begin());
        shelves_.erase(it);
        if (active_shelf_ > at || active_shelf_ >= shelves_.size()) active_shelf_ -= active_shelf_ > 0 ? 1 : 0;
        return;
    }
    if (it == shelves_.end()) {
        shelves_.push_back({category, std::move(items)});
        return;
    }
    const std::string focused = it->items.empty() ? "" : it->items[it->active_index].id;
    const auto same = std::find_if(items.begin(), items.end(), [&](const FocusItem& i) { return i.id == focused; });
    it->active_index = same != items.end() ? static_cast<size_t>(same - items.begin()) : std::min(it->active_index, items.size() - 1);
    it->items = std::move(items);
}

bool FocusGrid::FocusShelfNamed(const std::string& category) {
    for (size_t i = 0; i < shelves_.size(); ++i) {
        if (shelves_[i].category != category) continue;
        active_shelf_ = i;
        return true;
    }
    return false;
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
            if (shelf.active_index > 0) --shelf.active_index;
            break;
        case NavDirection::Right:
            if (shelf.active_index + 1 < shelf.items.size()) ++shelf.active_index;
            break;
        default:
            break;
    }
}

void FocusGrid::Update(float dt, float row_width) {
    const float speed = std::clamp(dt * 12.0f, 0.0f, 1.0f);
    const float target_y = active_shelf_ > 1 ? static_cast<float>(active_shelf_ - 1) * kShelfPitch : 0.0f;
    scroll_offset_y_ += (target_y - scroll_offset_y_) * speed;
    for (size_t s = 0; s < shelves_.size(); ++s) {
        auto& shelf = shelves_[s];
        // Scroll only once the focus would leave the screen, and never past the last card.
        const float full = static_cast<float>(shelf.items.size()) * kCardPitch;
        const float right_edge = static_cast<float>(shelf.active_index + 1) * kCardPitch;
        const float target_x = std::clamp(right_edge + kCardPitch * 0.5f - row_width, 0.0f, std::max(0.0f, full - row_width));
        shelf.scroll_offset_x += (target_x - shelf.scroll_offset_x) * speed;
        for (size_t i = 0; i < shelf.items.size(); ++i) {
            const float target = (s == active_shelf_ && i == shelf.active_index) ? 1.08f : 1.0f;
            shelf.items[i].focus_scale += (target - shelf.items[i].focus_scale) * speed;
        }
    }
}

const FocusItem* FocusGrid::CurrentItem() const {
    if (shelves_.empty() || shelves_[active_shelf_].items.empty()) return nullptr;
    return &shelves_[active_shelf_].items[shelves_[active_shelf_].active_index];
}

} // namespace btvos::core
