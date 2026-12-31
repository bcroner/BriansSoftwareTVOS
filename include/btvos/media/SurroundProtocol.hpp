// SPDX-License-Identifier: AGPL-3.0-or-later
// Wire format shared by the shell and btvos-surround-receiver. Little-endian, packed.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace btvos::media {

inline constexpr size_t kNumChannels = 14;
inline constexpr uint32_t kSampleRate = 48000;
// Sound moves through the shell in blocks of 5 ms. On the network each block is ten packets of 1376 bytes, which
// fit an Ethernet frame whole: larger ones are split up, lost entirely if any piece is, and refused by macOS.
inline constexpr uint32_t kBlockFrames = 240;
inline constexpr uint32_t kFramesPerPacket = 24;
inline constexpr std::array<std::string_view, kNumChannels> kChannelLabels = {
    "L", "R", "C", "LFE", "LS", "RS", "LRS", "RRS", "LTF", "RTF", "LTR", "RTR", "LW", "RW"
};

inline constexpr uint32_t kPcmMagic = 0x42575353;
inline constexpr uint32_t kZoneControlMagic = 0x42575A43;
inline constexpr uint32_t kZoneHeartbeatMagic = 0x42575A44;

inline constexpr uint8_t kCmdToggleMute = 1;
inline constexpr uint8_t kCmdDeltaGain = 2;
inline constexpr uint8_t kCmdResetZone = 3;

#pragma pack(push, 1)
struct UdpPcmPacketHeader {
    uint32_t magic{kPcmMagic};
    uint16_t version{2};
    uint16_t channels{static_cast<uint16_t>(kNumChannels)};
    uint32_t sample_rate{kSampleRate};
    uint32_t frames_per_packet{kFramesPerPacket};
    uint64_t sequence{0};
    uint64_t timestamp_us{0};
};

struct ZoneControlPacket {
    uint32_t magic{kZoneControlMagic};
    uint16_t version{1};
    uint8_t command{0};
    uint8_t flags{0};
    float value{0.0f};
    char target_zone[32]{};
};

struct ZoneHeartbeatPacket {
    uint32_t magic{kZoneHeartbeatMagic};
    uint16_t version{1};
    uint8_t muted{0};
    uint8_t channels{static_cast<uint8_t>(kNumChannels)};
    float zone_gain{1.0f};
    uint16_t rx_port{9140};
    char zone_name[32]{};
};
#pragma pack(pop)

static_assert(kBlockFrames % kFramesPerPacket == 0);
static_assert(sizeof(UdpPcmPacketHeader) == 32);
static_assert(sizeof(UdpPcmPacketHeader) + kFramesPerPacket * kNumChannels * sizeof(float) <= 1472);
static_assert(sizeof(ZoneControlPacket) == 44);
static_assert(sizeof(ZoneHeartbeatPacket) == 46);

} // namespace btvos::media
