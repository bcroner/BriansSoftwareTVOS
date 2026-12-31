// SPDX-License-Identifier: AGPL-3.0-or-later
// One room of BriansWirelessSurroundSound: receives the 9.1.4 stream and plays it on this machine's speakers.
#include "btvos/core/ConfigStore.hpp"
#include "btvos/media/AudioSink.hpp"
#include "btvos/media/ChannelMix.hpp"
#include "btvos/media/JitterBuffer.hpp"
#include "btvos/media/SurroundProtocol.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <netinet/in.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using namespace btvos::media;
using SteadyClock = std::chrono::steady_clock;

std::atomic<bool> g_running{true};
void OnSignal(int) { g_running.store(false); }

// Touched only by the receiving thread.
struct Zone {
    float gain{1.0f};
    bool muted{false};
    MixTrims trims;
};

std::string ZoneId(std::string_view raw) {
    std::string id;
    for (unsigned char c : raw) {
        if (std::isalnum(c)) id.push_back(static_cast<char>(std::tolower(c)));
        else if (c == '-' || c == '_' || c == ' ') id.push_back('_');
    }
    return id.empty() ? "default" : id;
}

std::string ZonePath(std::string_view room) {
    return btvos::core::ConfigStore::ConfigDir() + "/zone_" + ZoneId(room) + ".conf";
}

void Load(std::string_view room, Zone& z) {
    std::ifstream in(ZonePath(room));
    for (std::string line; std::getline(in, line);) {
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq);
        const float v = std::strtof(line.c_str() + eq + 1, nullptr);
        if (!std::isfinite(v)) continue;
        const float level = std::clamp(v, 0.0f, 2.0f);
        if (key == "zone_gain") z.gain = level;
        else if (key == "muted") z.muted = v != 0.0f;
        else if (key == "trim_l") z.trims.left = level;
        else if (key == "trim_r") z.trims.right = level;
        else if (key == "trim_c") z.trims.center = level;
        else if (key == "trim_lfe") z.trims.lfe = level;
    }
}

void Save(std::string_view room, const Zone& z) {
    std::ofstream out(ZonePath(room), std::ios::trunc);
    out << "zone_gain=" << z.gain << "\nmuted=" << (z.muted ? 1 : 0) << "\ntrim_l=" << z.trims.left
        << "\ntrim_r=" << z.trims.right << "\ntrim_c=" << z.trims.center << "\ntrim_lfe=" << z.trims.lfe << "\n";
}

void Nudge(float& value, float by) {
    if (std::isfinite(by)) value = std::clamp(value + by, 0.0f, 2.0f);
}

class RawTerminal {
public:
    RawTerminal() {
        if (!::isatty(STDIN_FILENO) || ::tcgetattr(STDIN_FILENO, &saved_) != 0) return;
        termios raw = saved_;
        raw.c_lflag &= ~static_cast<tcflag_t>(ECHO | ICANON);
        raw.c_cc[VMIN] = 0;
        raw.c_cc[VTIME] = 0;
        active_ = ::tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0;
    }
    ~RawTerminal() { if (active_) ::tcsetattr(STDIN_FILENO, TCSANOW, &saved_); }
    // 0 when no key is waiting, and always when run as a service.
    char Key() const {
        char c = 0;
        return active_ && ::read(STDIN_FILENO, &c, 1) == 1 ? c : '\0';
    }

private:
    termios saved_{};
    bool active_{false};
};

bool HandleKey(char c, Zone& z) {
    switch (c) {
        case 'q': case 'Q': g_running.store(false); return false;
        case 'm': case 'M': z.muted = !z.muted; return true;
        case '-': case '_': Nudge(z.gain, -0.05f); return true;
        case '=': case '+': Nudge(z.gain, 0.05f); return true;
        case '1': Nudge(z.trims.left, -0.1f); return true;
        case '2': Nudge(z.trims.left, 0.1f); return true;
        case '3': Nudge(z.trims.right, -0.1f); return true;
        case '4': Nudge(z.trims.right, 0.1f); return true;
        case '5': Nudge(z.trims.center, -0.1f); return true;
        case '6': Nudge(z.trims.center, 0.1f); return true;
        case '7': Nudge(z.trims.lfe, -0.1f); return true;
        case '8': Nudge(z.trims.lfe, 0.1f); return true;
        case '0': z = {}; return true;
        default: return false;
    }
}

bool HandleControl(const ZoneControlPacket& pkt, std::string_view room, Zone& z) {
    char target[sizeof(pkt.target_zone) + 1]{};
    std::memcpy(target, pkt.target_zone, sizeof(pkt.target_zone));
    const std::string id = ZoneId(target);
    if (id != "all" && id != ZoneId(room)) return false;
    if (pkt.command == kCmdToggleMute) z.muted = !z.muted;
    else if (pkt.command == kCmdDeltaGain) Nudge(z.gain, pkt.value);
    else if (pkt.command == kCmdResetZone) z = {};
    else return false;
    return true;
}

void SendHeartbeat(int sock, const sockaddr_in& to, uint16_t port, std::string_view room, const Zone& z) {
    ZoneHeartbeatPacket hb{};
    hb.muted = z.muted ? 1 : 0;
    hb.zone_gain = z.gain;
    hb.rx_port = port;
    std::memcpy(hb.zone_name, room.data(), std::min(room.size(), sizeof(hb.zone_name) - 1));
    sockaddr_in dst = to;
    dst.sin_port = htons(static_cast<uint16_t>(port + 1));
    ::sendto(sock, &hb, sizeof(hb), 0, reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
}

// Feeds the speakers at their own pace, and opens them again if they go away.
void PlayLoop(JitterBuffer& buffer) {
    std::vector<float> block(kBlockFrames * 2);
    std::string last_error;
    while (g_running.load()) {
        auto sink = CreateSystemAudioSink();
        std::string error;
        if (!sink->Open(2, error)) {
            if (error != last_error) std::cerr << "[Receiver] No sound output: " << error << ". Trying again.\n";
            last_error = error;
            for (int i = 0; i < 30 && g_running.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }
        last_error.clear();
        do buffer.Pop(block.data(), kBlockFrames);
        while (g_running.load() && sink->Write(block.data(), kBlockFrames));
    }
}

int Usage(const char* name, int code) {
    (code ? std::cerr : std::cout) << "Usage: " << name << " [port 9140] [group 239.255.9.14] [zone name] [volume 0-2]\n";
    return code;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "--version") {
        std::cout << "btvos-surround-receiver " BTVOS_VERSION "\n";
        return 0;
    }
    if (argc > 1 && argv[1][0] == '-') return Usage(argv[0], std::string_view(argv[1]) == "--help" ? 0 : 2);
    const long port_arg = argc > 1 ? std::strtol(argv[1], nullptr, 10) : 9140;
    if (port_arg < 1024 || port_arg > 65534 || argc > 5) return Usage(argv[0], 2);
    const auto port = static_cast<uint16_t>(port_arg);
    const std::string group = argc > 2 ? argv[2] : "239.255.9.14";
    const std::string room = argc > 3 ? argv[3] : "Zone-1";

    Zone zone;
    Load(room, zone);
    if (argc > 4) {
        const float v = std::strtof(argv[4], nullptr);
        if (std::isfinite(v)) zone.gain = std::clamp(v, 0.0f, 2.0f);
    }

    sockaddr_in group_addr{};
    group_addr.sin_family = AF_INET;
    if (::inet_pton(AF_INET, group.c_str(), &group_addr.sin_addr) != 1) return Usage(argv[0], 2);

    std::signal(SIGINT, OnSignal);
    std::signal(SIGTERM, OnSignal);

    const int sock = ::socket(AF_INET, SOCK_DGRAM, 0);
    int on = 1;
    ::setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
#ifdef SO_REUSEPORT
    ::setsockopt(sock, SOL_SOCKET, SO_REUSEPORT, &on, sizeof(on)); // several rooms on one machine
#endif
    int room_for = 1 << 20;
    ::setsockopt(sock, SOL_SOCKET, SO_RCVBUF, &room_for, sizeof(room_for));
    sockaddr_in here{};
    here.sin_family = AF_INET;
    here.sin_addr.s_addr = htonl(INADDR_ANY);
    here.sin_port = htons(port);
    if (sock < 0 || ::bind(sock, reinterpret_cast<const sockaddr*>(&here), sizeof(here)) < 0) {
        std::cerr << "[Receiver] Cannot listen on UDP " << port << ": " << std::strerror(errno) << "\n";
        return 1;
    }
    if ((ntohl(group_addr.sin_addr.s_addr) & 0xF0000000U) == 0xE0000000U) {
        ip_mreq join{};
        join.imr_multiaddr = group_addr.sin_addr;
        join.imr_interface.s_addr = htonl(INADDR_ANY);
        if (::setsockopt(sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, &join, sizeof(join)) != 0) {
            std::cerr << "[Receiver] Cannot join " << group << ": " << std::strerror(errno) << ". Direct streams still work.\n";
        }
        unsigned char ttl = 4;
        ::setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    }
    timeval tv{};
    tv.tv_usec = 100000;
    ::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    std::cout << "[" << room << "] Listening on UDP " << port << ", settings in " << ZonePath(room) << "\n";
    const bool show = ::isatty(STDOUT_FILENO);
    if (show) std::cout << "[-/+] volume  [M] mute  [1/2] L  [3/4] R  [5/6] C  [7/8] LFE  [0] reset  [Q] quit\n";

    JitterBuffer buffer;
    std::thread player(PlayLoop, std::ref(buffer));
    RawTerminal terminal;

    std::vector<uint8_t> rx(65536);
    std::vector<float> pcm, stereo;
    std::array<float, kNumChannels> peaks{};
    sockaddr_in source{};
    auto heard_at = SteadyClock::now() - std::chrono::hours(1);
    auto next_heartbeat = SteadyClock::now(), next_print = next_heartbeat;
    uint64_t packets = 0;

    while (g_running.load()) {
        bool changed = false;
        while (const char key = terminal.Key()) changed |= HandleKey(key, zone);

        sockaddr_in from{};
        socklen_t from_len = sizeof(from);
        const ssize_t got = ::recvfrom(sock, rx.data(), rx.size(), 0, reinterpret_cast<sockaddr*>(&from), &from_len);
        const size_t bytes = got > 0 ? static_cast<size_t>(got) : 0;
        const auto now = SteadyClock::now();

        uint32_t magic = 0;
        if (bytes >= sizeof(magic)) std::memcpy(&magic, rx.data(), sizeof(magic));
        if (magic == kZoneControlMagic && bytes >= sizeof(ZoneControlPacket)) {
            ZoneControlPacket pkt{};
            std::memcpy(&pkt, rx.data(), sizeof(pkt));
            if (HandleControl(pkt, room, zone)) {
                changed = true;
                next_heartbeat = now; // so the remote shows the new state at once
            }
        } else if (magic == kPcmMagic && bytes >= sizeof(UdpPcmPacketHeader)) {
            UdpPcmPacketHeader hdr{};
            std::memcpy(&hdr, rx.data(), sizeof(hdr));
            const size_t frames = hdr.frames_per_packet;
            const bool fits = hdr.channels == kNumChannels && hdr.sample_rate == kSampleRate && frames > 0 && frames <= 1024 &&
                              bytes >= sizeof(hdr) + frames * kNumChannels * sizeof(float);
            const bool same = from.sin_addr.s_addr == source.sin_addr.s_addr && from.sin_port == source.sin_port;
            // Two televisions at once would be noise: stay with the first until it has been quiet for a second.
            const bool free = now - heard_at > std::chrono::seconds(1);
            if (fits && (same || free)) {
                if (!same) {
                    source = from;
                    buffer.NewSource();
                }
                heard_at = now;
                if (buffer.Accept(hdr.sequence, frames)) {
                    ++packets;
                    pcm.resize(frames * kNumChannels);
                    std::memcpy(pcm.data(), rx.data() + sizeof(hdr), pcm.size() * sizeof(float));
                    stereo.resize(frames * 2);
                    for (size_t f = 0; f < frames; ++f) {
                        DownmixStereo(&pcm[f * kNumChannels], &stereo[f * 2], zone.muted ? 0.0f : zone.gain, zone.trims);
                    }
                    for (size_t i = 0; i < pcm.size(); ++i) peaks[i % kNumChannels] = std::max(peaks[i % kNumChannels], std::fabs(pcm[i]));
                    buffer.Push(stereo.data(), frames);
                }
            }
        }

        if (changed) Save(room, zone);
        if (now >= next_heartbeat) {
            next_heartbeat = now + std::chrono::seconds(1);
            SendHeartbeat(sock, group_addr, port, room, zone);
            // Also straight to whoever is streaming, for networks that do not pass multicast.
            if (now - heard_at < std::chrono::seconds(10)) SendHeartbeat(sock, source, port, room, zone);
        }
        if (show && now >= next_print) {
            next_print = now + std::chrono::milliseconds(250);
            std::cout << "\r[" << room << (zone.muted ? " MUTED" : " " + std::to_string(static_cast<int>(std::lround(zone.gain * 100.0f))) + "%")
                      << "  " << packets << " packets, " << buffer.Lost() << " lost] ";
            for (size_t ch = 0; ch < 6; ++ch) {
                const auto bars = static_cast<size_t>(std::lround(std::clamp(peaks[ch], 0.0f, 1.0f) * 3.0f));
                std::cout << kChannelLabels[ch] << ":" << std::string(bars, '#') << std::string(3 - bars, '.') << " ";
            }
            for (float& p : peaks) p *= 0.35f;
            std::cout << std::flush;
        }
    }

    Save(room, zone);
    player.join();
    ::close(sock);
    if (show) std::cout << "\n";
    return 0;
}
