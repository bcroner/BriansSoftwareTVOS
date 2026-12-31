// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/media/SpatialAudio.hpp"
#include "btvos/media/AudioSink.hpp"
#include "btvos/media/ChannelMix.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <iostream>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace btvos::media {
namespace {

constexpr uint32_t kSweepBlocksPerChannel = 140; // 0.7 seconds
// A zone's own buffering, so that the picture waits for the sound in the room.
constexpr double kWirelessLatency = 0.045;

bool IsMulticastIpv4(const in_addr& addr) {
    return (ntohl(addr.s_addr) & 0xF0000000U) == 0xE0000000U;
}

uint64_t NowMicros() {
    auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}

std::string UpperTrimmed(std::string_view raw) {
    std::string out;
    for (unsigned char c : raw) {
        if (std::isalnum(c) || c == '-' || c == '_') out.push_back(static_cast<char>(std::toupper(c)));
        else if (c == ' ') out.push_back('_'); // the receiver treats a space the same way
    }
    return out.empty() ? "ZONE" : out;
}

int OpenUdp(const std::string& host, uint16_t port, sockaddr_in& addr, std::string& error) {
    addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        error = "NOT AN IPV4 ADDRESS: " + host;
        return -1;
    }
    int sock = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        error = std::strerror(errno);
        return -1;
    }
    if (IsMulticastIpv4(addr.sin_addr)) {
        unsigned char ttl = 4;
        unsigned char loop = 1;
        ::setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
        ::setsockopt(sock, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
    }
    return sock;
}

} // namespace

SpatialAudio::SpatialAudio()
    : outputs_{{
          {"btvos-surround://9.1.4", "WIRELESS SURROUND 9.1.4", ChannelLayout::Atmos_9_1_4},
          {"earc://hdmi-5.1", "HDMI / EARC 5.1", ChannelLayout::Surround_5_1},
          {"internal://tv-speakers-2.0", "TV SPEAKERS 2.0", ChannelLayout::Stereo_2_0}
      }} {}

SpatialAudio::~SpatialAudio() {
    Stop();
}

void SpatialAudio::StartSpeakerSweep() {
    sweep_blocks_left_.store(kSweepBlocksPerChannel);
    sweep_channel_.store(0);
}

void SpatialAudio::SendZoneControl(std::string_view target_zone, uint8_t command, float value) {
    sockaddr_in addr{};
    std::string error;
    int sock = OpenUdp(target_host_, target_port_, addr, error);
    if (sock < 0) return;

    ZoneControlPacket pkt{};
    pkt.command = command;
    pkt.value = value;
    std::memcpy(pkt.target_zone, target_zone.data(), std::min(target_zone.size(), sizeof(pkt.target_zone) - 1));

    // A group reaches every zone in one packet. Otherwise go to each matching zone's own address, once.
    std::vector<in_addr> targets;
    if (!IsMulticastIpv4(addr.sin_addr)) {
        for (const auto& z : GetDiscoveredZones()) {
            in_addr ip{};
            if ((target_zone != "ALL" && z.name != target_zone) || ::inet_pton(AF_INET, z.ip.c_str(), &ip) != 1) continue;
            if (std::none_of(targets.begin(), targets.end(), [&](const in_addr& t) { return t.s_addr == ip.s_addr; })) {
                targets.push_back(ip);
            }
        }
    }
    if (targets.empty()) targets.push_back(addr.sin_addr);
    for (const in_addr& ip : targets) {
        addr.sin_addr = ip;
        ::sendto(sock, &pkt, sizeof(pkt), 0, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    }
    ::close(sock);
}

void SpatialAudio::SetVolume(float vol) {
    volume_.store(std::clamp(vol, 0.0f, 1.0f));
}

void SpatialAudio::AdjustVolume(float delta) {
    SetVolume(volume_.load() + delta);
}

void SpatialAudio::SetOutputIndex(size_t idx) {
    active_output_idx_.store(idx % outputs_.size());
}

void SpatialAudio::CycleOutputDevice(int step) {
    const size_t n = outputs_.size();
    SetOutputIndex(active_output_idx_.load() + n + static_cast<size_t>(step < 0 ? -1 : 1));
}

void SpatialAudio::BindWirelessSurroundTarget(const std::string& host, uint16_t port) {
    Stop();
    target_host_ = host;
    target_port_ = port;
    stop_requested_.store(false);
    stream_thread_ = std::thread(&SpatialAudio::StreamLoop, this);
    discovery_thread_ = std::thread(&SpatialAudio::DiscoveryLoop, this);
}

void SpatialAudio::Stop() {
    stop_requested_.store(true);
    if (stream_thread_.joinable()) stream_thread_.join();
    if (discovery_thread_.joinable()) discovery_thread_.join();
}

void SpatialAudio::SetOutputProblem(std::string text) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (text != output_problem_ && !text.empty()) std::cerr << "[SpatialAudio] " << text << "\n";
    output_problem_ = std::move(text);
}

std::string SpatialAudio::OutputProblem() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return output_problem_;
}

std::array<float, kNumChannels> SpatialAudio::GetChannelLevels() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return levels_;
}

std::vector<DiscoveredZone> SpatialAudio::GetDiscoveredZones() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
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

    sockaddr_in bind_addr{};
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    bind_addr.sin_port = htons(static_cast<uint16_t>(target_port_ + 1));
    if (::bind(sock, reinterpret_cast<const sockaddr*>(&bind_addr), sizeof(bind_addr)) < 0) {
        std::cerr << "[SpatialAudio] Cannot listen for zones on UDP " << target_port_ + 1 << ": "
                  << std::strerror(errno) << "\n";
        ::close(sock);
        return;
    }

    // Zones announce themselves to the default group, or to the group the shell is bound to.
    for (const std::string& group : {std::string("239.255.9.14"), target_host_}) {
        ip_mreq mreq{};
        if (::inet_pton(AF_INET, group.c_str(), &mreq.imr_multiaddr) == 1 && IsMulticastIpv4(mreq.imr_multiaddr)) {
            mreq.imr_interface.s_addr = htonl(INADDR_ANY);
            ::setsockopt(sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq));
        }
    }

    timeval tv{};
    tv.tv_usec = 100000;
    ::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    while (!stop_requested_.load()) {
        ZoneHeartbeatPacket hb{};
        sockaddr_in src{};
        socklen_t src_len = sizeof(src);
        ssize_t n = ::recvfrom(sock, &hb, sizeof(hb), 0, reinterpret_cast<sockaddr*>(&src), &src_len);
        const auto now = std::chrono::steady_clock::now();

        std::lock_guard<std::mutex> lock(state_mutex_);
        if (n >= static_cast<ssize_t>(sizeof(hb)) && hb.magic == kZoneHeartbeatMagic && std::isfinite(hb.zone_gain)) {
            hb.zone_name[sizeof(hb.zone_name) - 1] = '\0';
            char ip[INET_ADDRSTRLEN]{};
            ::inet_ntop(AF_INET, &src.sin_addr, ip, sizeof(ip));
            DiscoveredZone zone{UpperTrimmed(hb.zone_name), ip, std::clamp(hb.zone_gain, 0.0f, 2.0f), hb.muted != 0, now, now};
            // A room is its name. The same receiver is often heard on two routes (by multicast and directly, or on
            // Wi-Fi and cable); listing it twice would send it every command twice, and a mute would undo itself.
            auto it = std::find_if(discovered_zones_.begin(), discovered_zones_.end(),
                                   [&](const DiscoveredZone& z) { return z.name == zone.name; });
            if (it == discovered_zones_.end()) {
                if (discovered_zones_.size() < 32) discovered_zones_.push_back(std::move(zone));
            } else {
                // Keep the address that already works, unless it has gone quiet.
                if (it->ip != zone.ip && now - it->address_seen < std::chrono::seconds(3)) zone.ip = it->ip, zone.address_seen = it->address_seen;
                *it = std::move(zone);
            }
        }
        std::erase_if(discovered_zones_, [&](const DiscoveredZone& z) { return now - z.last_seen > std::chrono::seconds(5); });
    }
    ::close(sock);
}

// One block of test tone on one speaker, moving to the next every 0.7 seconds.
bool SpatialAudio::FillSweep(std::vector<float>& pcm) {
    const int ch = sweep_channel_.load();
    if (ch < 0) return false;
    const double freq = (ch == 3) ? 50.0 : 440.0;
    for (uint32_t f = 0; f < kBlockFrames; ++f) {
        pcm[f * kNumChannels + static_cast<size_t>(ch)] = static_cast<float>(0.5 * std::sin(sweep_phase_));
        sweep_phase_ = std::fmod(sweep_phase_ + 2.0 * M_PI * freq / kSampleRate, 2.0 * M_PI);
    }
    const uint32_t left = sweep_blocks_left_.load();
    if (left > 1) {
        sweep_blocks_left_.store(left - 1);
    } else {
        sweep_blocks_left_.store(kSweepBlocksPerChannel);
        sweep_channel_.store(ch + 1 < static_cast<int>(kNumChannels) ? ch + 1 : -1);
    }
    return true;
}

void SpatialAudio::StreamLoop() {
    using SteadyClock = std::chrono::steady_clock;
    const auto block_time = std::chrono::nanoseconds(1'000'000'000LL * kBlockFrames / kSampleRate);

    int sock = -1;
    sockaddr_in addr{};
    std::unique_ptr<AudioSink> sink;
    int sink_channels = 0;
    size_t open_output = SIZE_MAX;
    auto retry_at = SteadyClock::now();
    auto deadline = SteadyClock::now();

    std::vector<float> pcm(kBlockFrames * kNumChannels);
    std::vector<float> mixed(kBlockFrames * 6);
    constexpr size_t kPacketSamples = kFramesPerPacket * kNumChannels;
    std::vector<uint8_t> packet(sizeof(UdpPcmPacketHeader) + kPacketSamples * sizeof(float));

    while (!stop_requested_.load()) {
        const size_t want = active_output_idx_.load();
        const bool broken = want == kOutputWireless ? sock < 0 : !sink;
        if (want != open_output || (broken && SteadyClock::now() >= retry_at)) {
            sink.reset();
            if (sock >= 0) ::close(sock);
            sock = -1;
            open_output = want;
            retry_at = SteadyClock::now() + std::chrono::seconds(3);
            std::string error;
            if (want == kOutputWireless) {
                sock = OpenUdp(target_host_, target_port_, addr, error);
                bus_.SetOutputLatency(kWirelessLatency);
                SetOutputProblem(sock < 0 ? "WIRELESS: " + error : "");
            } else {
                sink_channels = outputs_[want].layout == ChannelLayout::Surround_5_1 ? 6 : 2;
                sink = CreateSystemAudioSink();
                if (!sink->Open(sink_channels, error)) {
                    sink.reset();
                    bus_.SetOutputLatency(0.0);
                }
                SetOutputProblem(sink ? "" : outputs_[want].label + ": " + error);
            }
            deadline = SteadyClock::now();
        }

        bool audible = bus_.Read(pcm.data(), kBlockFrames) > 0;
        if (sweep_channel_.load() >= 0) { // the test tone replaces the programme, which keeps running
            std::fill(pcm.begin(), pcm.end(), 0.0f);
            audible = FillSweep(pcm);
        }

        std::array<float, kNumChannels> peaks{};
        for (size_t i = 0; i < pcm.size(); ++i) {
            peaks[i % kNumChannels] = std::max(peaks[i % kNumChannels], std::fabs(pcm[i]));
        }
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            for (size_t ch = 0; ch < kNumChannels; ++ch) levels_[ch] = std::max(peaks[ch], levels_[ch] * 0.94f);
        }

        const float gain = volume_.load();
        if (sink) {
            for (size_t f = 0; f < kBlockFrames; ++f) {
                if (sink_channels == 6) Downmix51(&pcm[f * kNumChannels], &mixed[f * 6], gain);
                else DownmixStereo(&pcm[f * kNumChannels], &mixed[f * 2], gain);
            }
            if (sink->Write(mixed.data(), kBlockFrames)) {
                bus_.SetOutputLatency(sink->LatencySeconds());
                deadline = SteadyClock::now();
                continue; // the device sets the pace
            }
            sink.reset();
            SetOutputProblem(outputs_[want].label + ": DEVICE LOST");
            retry_at = SteadyClock::now() + std::chrono::seconds(1);
        } else if (sock >= 0 && audible) {
            for (float& s : pcm) s *= gain;
            bool sent = true;
            for (size_t at = 0; at < pcm.size() && sent; at += kPacketSamples) {
                UdpPcmPacketHeader hdr{};
                hdr.sequence = sequence_++;
                hdr.timestamp_us = NowMicros();
                std::memcpy(packet.data(), &hdr, sizeof(hdr));
                std::memcpy(packet.data() + sizeof(hdr), &pcm[at], kPacketSamples * sizeof(float));
                sent = ::sendto(sock, packet.data(), packet.size(), 0,
                                reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == static_cast<ssize_t>(packet.size());
                if (sent) packets_sent_.fetch_add(1);
            }
            // A unicast target with nobody listening answers ECONNREFUSED only on connected sockets, so any
            // error here is about this machine's network.
            SetOutputProblem(sent ? "" : std::string("WIRELESS: ") + std::strerror(errno));
        }

        // Without a device to wait on, keep exact time, so that zones neither starve nor overflow.
        deadline += block_time;
        const auto now = SteadyClock::now();
        if (deadline < now - std::chrono::milliseconds(200)) deadline = now;
        std::this_thread::sleep_until(deadline);
    }
    if (sock >= 0) ::close(sock);
}

} // namespace btvos::media
