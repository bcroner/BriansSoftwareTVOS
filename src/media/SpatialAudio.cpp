// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/media/SpatialAudio.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace btvos::media {
namespace {

bool IsMulticastIpv4(const in_addr& addr) {
    uint32_t host_order = ntohl(addr.s_addr);
    return (host_order & 0xF0000000U) == 0xE0000000U;
}

uint64_t NowMicros() {
    auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}

std::string UpperTrimmed(std::string_view raw) {
    std::string out;
    for (unsigned char c : raw) {
        if (std::isalnum(c) || c == '-' || c == '_') {
            out.push_back(static_cast<char>(std::toupper(c)));
        }
    }
    return out.empty() ? "ZONE" : out;
}

} // namespace

SpatialAudio::SpatialAudio()
    : outputs_{{
          {"btvos-surround://9.1.4-living-room", "BRIANS WIRELESS SURROUND 9.1.4", ChannelLayout::Atmos_9_1_4},
          {"earc://hdmi-avr-5.1", "HDMI EARC RECEIVER 5.1", ChannelLayout::Surround_5_1},
          {"internal://tv-speakers-2.0", "TV INTERNAL SPEAKERS 2.0", ChannelLayout::Stereo_2_0}
      }} {}

SpatialAudio::~SpatialAudio() {
    Stop();
}

void SpatialAudio::SetLayout(ChannelLayout layout) {
    layout_ = layout;
}

void SpatialAudio::SetActivePlayback(bool active) {
    active_playback_.store(active);
}

void SpatialAudio::StartSpeakerSweep() {
    sweep_channel_.store(0);
    sweep_packets_left_.store(70);
    std::cout << "[SpatialAudio] Starting 14-channel 9.1.4 speaker sweep test tone...\n";
}

void SpatialAudio::SendZoneControl(std::string_view target_zone, uint8_t command, float value) {
    int sock = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) return;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(target_port_);
    ::inet_pton(AF_INET, target_host_.c_str(), &addr.sin_addr);

    if (IsMulticastIpv4(addr.sin_addr)) {
        unsigned char ttl = 4;
        unsigned char loop = 1;
        ::setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
        ::setsockopt(sock, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
    }

    ZoneControlPacket pkt{};
    pkt.command = command;
    pkt.value = value;
    size_t copy_len = std::min(target_zone.size(), sizeof(pkt.target_zone) - 1);
    std::memcpy(pkt.target_zone, target_zone.data(), copy_len);
    pkt.target_zone[copy_len] = '\0';

    ::sendto(sock, &pkt, sizeof(pkt), 0, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    ::close(sock);
    std::cout << "[SpatialAudio] Sent zone control cmd=" << static_cast<int>(command)
              << " val=" << value << " -> " << pkt.target_zone << "\n";
}

void SpatialAudio::SetVolume(float vol) {
    volume_.store(std::clamp(vol, 0.0f, 1.0f));
}

void SpatialAudio::AdjustVolume(float delta) {
    SetVolume(volume_.load() + delta);
}

void SpatialAudio::SetOutputIndex(size_t idx) {
    size_t clamped = idx % outputs_.size();
    active_output_idx_.store(clamped);
    layout_ = outputs_[clamped].layout;
    wireless_endpoint_ = outputs_[clamped].id;
}

void SpatialAudio::CycleOutputDevice() {
    size_t next = (active_output_idx_.load() + 1) % outputs_.size();
    SetOutputIndex(next);
    std::cout << "[SpatialAudio] Switched output to: " << outputs_[next].label << "\n";
}

const AudioOutputDevice& SpatialAudio::ActiveOutput() const {
    return outputs_[active_output_idx_.load() % outputs_.size()];
}

void SpatialAudio::BindWirelessSurroundTarget(const std::string& endpoint, const std::string& host, uint16_t port) {
    Stop();
    wireless_endpoint_ = endpoint;
    target_host_ = host;
    target_port_ = port;
    stop_requested_.store(false);
    streaming_.store(true);
    std::cout << "[SpatialAudio] Bound 9.1.4 UDP/PCM streamer to " << wireless_endpoint_
              << " (" << target_host_ << ":" << target_port_ << ")\n";
    stream_thread_ = std::thread(&SpatialAudio::StreamLoop, this);
    discovery_thread_ = std::thread(&SpatialAudio::DiscoveryLoop, this);
}

void SpatialAudio::Stop() {
    stop_requested_.store(true);
    streaming_.store(false);
    if (stream_thread_.joinable()) {
        stream_thread_.join();
    }
    if (discovery_thread_.joinable()) {
        discovery_thread_.join();
    }
}

std::array<float, SpatialAudio::kNumChannels> SpatialAudio::GetChannelLevels() const {
    std::lock_guard<std::mutex> lock(levels_mutex_);
    return levels_;
}

std::vector<DiscoveredZone> SpatialAudio::GetDiscoveredZones() const {
    std::lock_guard<std::mutex> lock(zones_mutex_);
    return discovered_zones_;
}

void SpatialAudio::DiscoveryLoop() {
    int sock = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) return;

    int reuse = 1;
    ::setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
#ifdef SO_REUSEPORT
    ::setsockopt(sock, SOL_SOCKET, SO_REUSEPORT, &reuse, sizeof(reuse));
#endif

    uint16_t beacon_port = static_cast<uint16_t>(target_port_ + 1);
    sockaddr_in bind_addr{};
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    bind_addr.sin_port = htons(beacon_port);

    if (::bind(sock, reinterpret_cast<const sockaddr*>(&bind_addr), sizeof(bind_addr)) < 0) {
        ::close(sock);
        return;
    }

    in_addr group_addr{};
    if (::inet_pton(AF_INET, "239.255.9.14", &group_addr) == 1) {
        ip_mreq mreq{};
        mreq.imr_multiaddr = group_addr;
        mreq.imr_interface.s_addr = htonl(INADDR_ANY);
        ::setsockopt(sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq));
    }

    timeval tv{};
    tv.tv_sec = 0;
    tv.tv_usec = 250000;
    ::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    while (!stop_requested_.load()) {
        ZoneHeartbeatPacket hb{};
        sockaddr_in src_addr{};
        socklen_t src_len = sizeof(src_addr);
        ssize_t n = ::recvfrom(sock, &hb, sizeof(hb), 0,
                               reinterpret_cast<sockaddr*>(&src_addr), &src_len);

        auto now = std::chrono::steady_clock::now();
        if (n >= static_cast<ssize_t>(sizeof(ZoneHeartbeatPacket)) && hb.magic == kZoneHeartbeatMagic) {
            hb.zone_name[sizeof(hb.zone_name) - 1] = '\0';
            std::string zname = UpperTrimmed(hb.zone_name);
            char ip_buf[INET_ADDRSTRLEN]{};
            ::inet_ntop(AF_INET, &src_addr.sin_addr, ip_buf, sizeof(ip_buf));

            std::lock_guard<std::mutex> lock(zones_mutex_);
            bool updated = false;
            for (auto& z : discovered_zones_) {
                if (z.name == zname && z.ip == ip_buf) {
                    z.gain = hb.zone_gain;
                    z.muted = (hb.muted != 0);
                    z.last_seen = now;
                    updated = true;
                    break;
                }
            }
            if (!updated) {
                discovered_zones_.push_back({zname, ip_buf, hb.zone_gain, hb.muted != 0, now});
                std::cout << "[SpatialAudio] Discovered live surround zone: " << zname << " (" << ip_buf << ")\n";
            }
        }

        {
            std::lock_guard<std::mutex> lock(zones_mutex_);
            discovered_zones_.erase(
                std::remove_if(discovered_zones_.begin(), discovered_zones_.end(),
                               [&](const DiscoveredZone& z) {
                                   return std::chrono::duration_cast<std::chrono::seconds>(now - z.last_seen).count() > 5;
                               }),
                discovered_zones_.end());
        }
    }

    ::close(sock);
}

void SpatialAudio::StreamLoop() {
    int sock = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(target_port_);
    ::inet_pton(AF_INET, target_host_.c_str(), &addr.sin_addr);

    bool mcast = IsMulticastIpv4(addr.sin_addr);
    is_multicast_.store(mcast);

    if (sock >= 0 && mcast) {
        unsigned char ttl = 4;
        unsigned char loop = 1;
        ::setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
        ::setsockopt(sock, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
        std::cout << "[SpatialAudio] Multi-room multicast enabled on group " << target_host_ << "\n";
    }

    constexpr uint32_t kFrames = 256;
    std::vector<float> pcm(kFrames * kNumChannels, 0.0f);
    std::vector<uint8_t> packet(sizeof(UdpPcmPacketHeader) + pcm.size() * sizeof(float));

    uint64_t seq = 0;
    double phase = 0.0;

    while (!stop_requested_.load()) {
        int test_ch = sweep_channel_.load();
        if (test_ch >= 0) {
            uint32_t left = sweep_packets_left_.load();
            if (left > 0) {
                sweep_packets_left_.store(left - 1);
            } else if (test_ch + 1 < static_cast<int>(kNumChannels)) {
                sweep_channel_.store(test_ch + 1);
                sweep_packets_left_.store(70);
            } else {
                sweep_channel_.store(-1);
                test_ch = -1;
            }
        }

        bool playing = active_playback_.load();
        float gain = volume_.load();
        size_t active_channels = (layout_ == ChannelLayout::Stereo_2_0) ? 2 :
                                 ((layout_ == ChannelLayout::Surround_5_1) ? 6 : kNumChannels);
        std::array<float, kNumChannels> frame_peaks{};

        for (uint32_t f = 0; f < kFrames; ++f) {
            phase += 0.025;
            for (size_t ch = 0; ch < kNumChannels; ++ch) {
                float sample = 0.0f;
                if (test_ch >= 0) {
                    if (static_cast<int>(ch) == test_ch) {
                        double freq = (ch == 3) ? 0.28 : 1.85;
                        sample = static_cast<float>(std::sin(phase * freq) * 0.92 * gain);
                    }
                } else if (playing && ch < active_channels) {
                    double ch_offset = static_cast<double>(ch) * 0.45;
                    double env = 0.55 + 0.45 * std::sin(phase * 0.17 + ch_offset);
                    double wave = std::sin(phase * (1.0 + 0.12 * ch) + ch_offset);
                    if (ch == 3) {
                        wave = std::sin(phase * 0.35) * 0.92;
                    }
                    sample = static_cast<float>(wave * env * 0.85 * gain);
                }
                pcm[f * kNumChannels + ch] = sample;
                frame_peaks[ch] = std::max(frame_peaks[ch], std::abs(sample));
            }
        }

        UdpPcmPacketHeader hdr{};
        hdr.sequence = seq++;
        hdr.timestamp_us = NowMicros();
        std::memcpy(packet.data(), &hdr, sizeof(hdr));
        std::memcpy(packet.data() + sizeof(hdr), pcm.data(), pcm.size() * sizeof(float));

        if (sock >= 0) {
            ::sendto(sock, packet.data(), packet.size(), 0,
                     reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
            packets_sent_.fetch_add(1);
        }

        {
            std::lock_guard<std::mutex> lock(levels_mutex_);
            for (size_t ch = 0; ch < kNumChannels; ++ch) {
                levels_[ch] = levels_[ch] * 0.65f + frame_peaks[ch] * 0.35f;
            }
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    if (sock >= 0) {
        ::close(sock);
    }
}

} // namespace btvos::media
