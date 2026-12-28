// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace btvos::media {

enum class ChannelLayout { Stereo_2_0, Surround_5_1, Atmos_9_1_4 };

struct UdpPcmPacketHeader {
    uint32_t magic{0x42575353};
    uint16_t version{1};
    uint16_t channels{14};
    uint32_t sample_rate{48000};
    uint32_t frames_per_packet{256};
    uint64_t sequence{0};
};

class SpatialAudio {
public:
    static constexpr size_t kNumChannels = 14;
    static constexpr std::array<std::string_view, kNumChannels> kChannelLabels = {
        "L", "R", "C", "LFE", "LS", "RS", "LRS", "RRS", "LTF", "RTF", "LTR", "RTR", "LW", "RW"
    };

    SpatialAudio() = default;
    ~SpatialAudio();

    void SetLayout(ChannelLayout layout);
    void BindWirelessSurroundTarget(const std::string& endpoint, const std::string& host = "127.0.0.1", uint16_t port = 9140);
    void SetActivePlayback(bool active);
    void Stop();

    ChannelLayout CurrentLayout() const { return layout_; }
    bool IsStreaming() const { return streaming_.load(); }
    uint64_t PacketsSent() const { return packets_sent_.load(); }
    std::array<float, kNumChannels> GetChannelLevels() const;

private:
    void StreamLoop();

    ChannelLayout layout_{ChannelLayout::Atmos_9_1_4};
    std::string wireless_endpoint_{"btvos-surround://9.1.4-living-room"};
    std::string target_host_{"127.0.0.1"};
    uint16_t target_port_{9140};

    std::atomic<bool> streaming_{false};
    std::atomic<bool> active_playback_{false};
    std::atomic<bool> stop_requested_{false};
    std::atomic<uint64_t> packets_sent_{0};
    std::thread stream_thread_;

    mutable std::mutex levels_mutex_;
    std::array<float, kNumChannels> levels_{};
};

} // namespace btvos::media
