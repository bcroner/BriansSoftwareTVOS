// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "btvos/media/AudioBus.hpp"
#include "btvos/media/SurroundProtocol.hpp"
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

struct DiscoveredZone {
    std::string name;
    std::string ip;
    float gain{1.0f};
    bool muted{false};
    std::chrono::steady_clock::time_point last_seen;
    std::chrono::steady_clock::time_point address_seen; // last heard on `ip`
};

// Plays what is on the AudioBus: over UDP to surround zones, or on this machine's own hardware.
class SpatialAudio {
public:
    static constexpr size_t kOutputWireless = 0;

    SpatialAudio();
    ~SpatialAudio();

    AudioBus& Bus() { return bus_; }

    void BindWirelessSurroundTarget(const std::string& host, uint16_t port);
    void StartSpeakerSweep();
    void SendZoneControl(std::string_view target_zone, uint8_t command, float value = 0.0f);
    void SetVolume(float vol);
    void AdjustVolume(float delta);
    void SetOutputIndex(size_t idx);
    void CycleOutputDevice(int step = 1);
    void Stop();

    float Volume() const { return volume_.load(); }
    int SweepChannel() const { return sweep_channel_.load(); }
    size_t ActiveOutputIndex() const { return active_output_idx_.load(); }
    const AudioOutputDevice& ActiveOutput() const { return outputs_[active_output_idx_.load()]; }
    const std::array<AudioOutputDevice, 3>& Outputs() const { return outputs_; }
    uint64_t PacketsSent() const { return packets_sent_.load(); }
    // Empty while the output works; otherwise why it does not.
    std::string OutputProblem() const;
    std::array<float, kNumChannels> GetChannelLevels() const;
    std::vector<DiscoveredZone> GetDiscoveredZones() const;

private:
    void StreamLoop();
    void DiscoveryLoop();
    bool FillSweep(std::vector<float>& pcm);
    void SetOutputProblem(std::string text);

    const std::array<AudioOutputDevice, 3> outputs_;
    AudioBus bus_;
    std::atomic<size_t> active_output_idx_{0};
    std::atomic<float> volume_{0.75f};
    std::atomic<int> sweep_channel_{-1};
    std::atomic<uint32_t> sweep_blocks_left_{0};
    double sweep_phase_{0.0};

    std::string target_host_{"127.0.0.1"};
    uint16_t target_port_{9140};

    std::atomic<bool> stop_requested_{false};
    std::atomic<uint64_t> packets_sent_{0};
    uint64_t sequence_{0};
    std::thread stream_thread_;
    std::thread discovery_thread_;

    mutable std::mutex state_mutex_;
    std::string output_problem_;
    std::array<float, kNumChannels> levels_{};
    std::vector<DiscoveredZone> discovered_zones_;
};

} // namespace btvos::media
