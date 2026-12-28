// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/media/SpatialAudio.hpp"
#include <iostream>

namespace btvos::media {

void SpatialAudio::SetLayout(ChannelLayout layout) {
    layout_ = layout;
    std::cout << "[SpatialAudio] Channel layout updated.\n";
}

void SpatialAudio::BindWirelessSurroundTarget(const std::string& endpoint) {
    wireless_endpoint_ = endpoint;
    std::cout << "[SpatialAudio] Bound to BriansWirelessSurroundSound: " << wireless_endpoint_ << "\n";
}

} // namespace btvos::media
