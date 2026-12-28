// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace btvos::media {

enum class ChannelLayout { Stereo_2_0, Surround_5_1, Atmos_9_1_4 };

struct AudioOutputDevice {
    std::string id;
    std::string label;
    ChannelLayout layout;
};

#pragma pack(push, 1)
struct UdpPcmPacketHeader {
    uint32_t magic{0x42575353};
    uint16_t version{2};
    uint16_t channels{14};
    uint32_t sample_rate{48000};
    uint32_t frames_per_packet{256};
    uint64_t sequence{0};
    uint64_t timestamp_us{0};
};

struct ZoneControlPacket {
    uint32_t magic{0x42575A43};
    uint16_t version{1};
    uint8_t command{0};
    uint8_t flags{0};
    float value{0.0f};
    char target_zone[32]{};
};

struct ZoneHeartbeatPacket {
    uint32_t magic{0x42575A44};
    uint16_t version{1};
    uint8_t muted{0};
    uint8_t channels{14};
    float zone_gain{1.0f};
    uint16_t rx_port{9140};
    char zone_name[32]{};
};
#pragma pack(pop)

struct DiscoveredZone {
    std::string name;
    std::string ip;
    float gain{1.0f};
    bool muted{false};
    std::chrono::steady_clock::time_point last_seen;
};

class SpatialAudio {
public:
    static constexpr uint32_t kZoneControlMagic = 0x42575A43;
    static constexpr uint32_t kZoneHeartbeatMagic = 0x42575A44;
    static constexpr uint8_t kCmdToggleMute = 1;
    static constexpr uint8_t kCmdDeltaGain = 2;
    static constexpr uint8_t kCmdResetZone = 3;

    static constexpr size_t kNumChannels = 14;
    static constexpr std::array<std::string_view, kNumChannels> kChannelLabels = {
        "L", "R", "C", "LFE", "LS", "RS", "LRS", "RRS", "LTF", "RTF", "LTR", "RTR", "LW", "RW"
    };

    SpatialAudio();
    ~SpatialAudio();

    void SetLayout(ChannelLayout layout);
    void BindWirelessSurroundTarget(const std::string& endpoint, const std::string& host = "127.0.0.1", uint16_t port = 9140);
    void SetActivePlayback(bool active);
    void StartSpeakerSweep();
    void SendZoneControl(std::string_view target_zone, uint8_t command, float value = 0.0f);
    void SetVolume(float vol);
    void AdjustVolume(float delta);
    void SetOutputIndex(size_t idx);
    void CycleOutputDevice();
    void Stop();

    float Volume() const { return volume_.load(); }
    int SweepChannel() const { return sweep_channel_.load(); }
    size_t ActiveOutputIndex() const { return active_output_idx_.load(); }
    const AudioOutputDevice& ActiveOutput() const;
    const std::array<AudioOutputDevice, 3>& Outputs() const { return outputs_; }
    ChannelLayout CurrentLayout() const { return layout_; }
    bool IsStreaming() const { return streaming_.load(); }
    bool IsMulticast() const { return is_multicast_.load(); }
    uint64_t PacketsSent() const { return packets_sent_.load(); }
    std::array<float, kNumChannels> GetChannelLevels() const;
    std::vector<DiscoveredZone> GetDiscoveredZones() const;

private:
    void StreamLoop();
    void DiscoveryLoop();

    std::array<AudioOutputDevice, 3> outputs_;
    std::atomic<size_t> active_output_idx_{0};
    std::atomic<float> volume_{0.75f};
    std::atomic<int> sweep_channel_{-1};
    std::atomic<uint32_t> sweep_packets_left_{0};

    ChannelLayout layout_{ChannelLayout::Atmos_9_1_4};
    std::string wireless_endpoint_{"btvos-surround://9.1.4-living-room"};
    std::string target_host_{"127.0.0.1"};
    uint16_t target_port_{9140};

    std::atomic<bool> streaming_{false};
    std::atomic<bool> is_multicast_{false};
    std::atomic<bool> active_playback_{false};
    std::atomic<bool> stop_requested_{false};
    std::atomic<uint64_t> packets_sent_{0};
    std::thread stream_thread_;
    std::thread discovery_thread_;

    mutable std::mutex levels_mutex_;
    std::array<float, kNumChannels> levels_{};

    mutable std::mutex zones_mutex_;
    std::vector<DiscoveredZone> discovered_zones_;
};

} // namespace btvos::media
