// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <string>

namespace btvos::media {

enum class ChannelLayout { Stereo_2_0, Surround_5_1, Atmos_9_1_4 };

class SpatialAudio {
public:
    void SetLayout(ChannelLayout layout);
    void BindWirelessSurroundTarget(const std::string& endpoint);
    ChannelLayout CurrentLayout() const { return layout_; }

private:
    ChannelLayout layout_{ChannelLayout::Atmos_9_1_4};
    std::string wireless_endpoint_{"btvos-surround://local-9.1"};
};

} // namespace btvos::media
