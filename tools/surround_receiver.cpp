// SPDX-License-Identifier: AGPL-3.0-or-later
#include <algorithm>
#include <array>
#include <arpa/inet.h>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <netinet/in.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <vector>

#ifndef BTVOS_DRM_BACKEND
#include <SDL.h>
#else
#include <alsa/asoundlib.h>
#endif

namespace {

constexpr uint32_t kPacketMagic = 0x42575353;
constexpr uint32_t kZoneControlMagic = 0x42575A43;
constexpr uint32_t kZoneHeartbeatMagic = 0x42575A44;
constexpr size_t kNumChannels = 14;
constexpr uint32_t kSampleRate = 48000;
constexpr std::array<std::string_view, kNumChannels> kLabels = {
    "L", "R", "C", "LFE", "LS", "RS", "LRS", "RRS", "LTF", "RTF", "LTR", "RTR", "LW", "RW"
};

#pragma pack(push, 1)
struct UdpPcmPacketHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t channels;
    uint32_t sample_rate;
    uint32_t frames_per_packet;
    uint64_t sequence;
    uint64_t timestamp_us;
};

struct ZoneControlPacket {
    uint32_t magic;
    uint16_t version;
    uint8_t command;
    uint8_t flags;
    float value;
    char target_zone[32];
};

struct ZoneHeartbeatPacket {
    uint32_t magic;
    uint16_t version;
    uint8_t muted;
    uint8_t channels;
    float zone_gain;
    uint16_t rx_port;
    char zone_name[32];
};
#pragma pack(pop)

std::atomic<bool> g_running{true};

void HandleSigInt(int) {
    g_running.store(false);
}

struct ZoneDspState {
    std::atomic<float> zone_gain{1.0f};
    std::atomic<bool> muted{false};
    std::atomic<float> trim_l{1.0f};
    std::atomic<float> trim_r{1.0f};
    std::atomic<float> trim_c{1.0f};
    std::atomic<float> trim_lfe{1.0f};
};



void SendZoneHeartbeat(int sock, const std::string& mcast_group, uint16_t rx_port,
                       std::string_view room_name, const ZoneDspState& dsp) {
    ZoneHeartbeatPacket hb{};
    hb.magic = kZoneHeartbeatMagic;
    hb.version = 1;
    hb.muted = dsp.muted.load() ? 1 : 0;
    hb.channels = static_cast<uint8_t>(kNumChannels);
    hb.zone_gain = dsp.zone_gain.load();
    hb.rx_port = rx_port;
    size_t n = std::min(room_name.size(), sizeof(hb.zone_name) - 1);
    std::memcpy(hb.zone_name, room_name.data(), n);
    hb.zone_name[n] = '\0';

    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(static_cast<uint16_t>(rx_port + 1));
    if (::inet_pton(AF_INET, mcast_group.c_str(), &dst.sin_addr) != 1) {
        ::inet_pton(AF_INET, "127.0.0.1", &dst.sin_addr);
    }
    ::sendto(sock, &hb, sizeof(hb), 0, reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
}

std::string SanitizeZoneId(std::string_view raw) {
    std::string clean;
    clean.reserve(raw.size());
    for (unsigned char ch : raw) {
        if (std::isalnum(ch)) {
            clean.push_back(static_cast<char>(std::tolower(ch)));
        } else if (ch == '-' || ch == '_' || ch == ' ') {
            clean.push_back('_');
        }
    }
    return clean.empty() ? "default" : clean;
}

std::string ZoneConfigPath(std::string_view room_name) {
    const char* home = std::getenv("HOME");
    std::filesystem::path dir = home ? std::filesystem::path(home) / ".config" / "btvos"
                                     : std::filesystem::path("/tmp/btvos");
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return (dir / ("zone_" + SanitizeZoneId(room_name) + ".conf")).string();
}

void LoadZoneConfig(std::string_view room_name, ZoneDspState& dsp) {
    std::string path = ZoneConfigPath(room_name);
    std::ifstream in(path);
    if (!in.is_open()) return;

    std::string line;
    while (std::getline(in, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);
        try {
            if (key == "zone_gain") dsp.zone_gain.store(std::clamp(std::stof(val), 0.0f, 2.0f));
            else if (key == "muted") dsp.muted.store(std::stoi(val) != 0);
            else if (key == "trim_l") dsp.trim_l.store(std::clamp(std::stof(val), 0.0f, 2.0f));
            else if (key == "trim_r") dsp.trim_r.store(std::clamp(std::stof(val), 0.0f, 2.0f));
            else if (key == "trim_c") dsp.trim_c.store(std::clamp(std::stof(val), 0.0f, 2.0f));
            else if (key == "trim_lfe") dsp.trim_lfe.store(std::clamp(std::stof(val), 0.0f, 2.0f));
        } catch (...) {
        }
    }
    std::cout << "[" << room_name << "] Loaded zone profile from " << path << "\n";
}

void SaveZoneConfig(std::string_view room_name, const ZoneDspState& dsp) {
    std::ofstream out(ZoneConfigPath(room_name), std::ios::trunc);
    if (!out.is_open()) return;
    out << "zone_gain=" << dsp.zone_gain.load() << "\n";
    out << "muted=" << (dsp.muted.load() ? 1 : 0) << "\n";
    out << "trim_l=" << dsp.trim_l.load() << "\n";
    out << "trim_r=" << dsp.trim_r.load() << "\n";
    out << "trim_c=" << dsp.trim_c.load() << "\n";
    out << "trim_lfe=" << dsp.trim_lfe.load() << "\n";
}

class TerminalRawGuard {
public:
    TerminalRawGuard() {
        if (::isatty(STDIN_FILENO)) {
            ::tcgetattr(STDIN_FILENO, &orig_);
            termios raw = orig_;
            raw.c_lflag &= ~(ECHO | ICANON);
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 0;
            ::tcsetattr(STDIN_FILENO, TCSANOW, &raw);
            active_ = true;
        }
    }
    ~TerminalRawGuard() {
        if (active_) {
            ::tcsetattr(STDIN_FILENO, TCSANOW, &orig_);
        }
    }

private:
    termios orig_{};
    bool active_{false};
};

class StereoMixRingBuffer {
public:
    explicit StereoMixRingBuffer(size_t capacity_samples)
        : buf_(capacity_samples, 0.0f) {}

    void PushDownmixedStereo(const float* pcm14, size_t frames, const ZoneDspState& dsp) {
        std::lock_guard<std::mutex> lock(mtx_);
        if (dsp.muted.load()) {
            for (size_t f = 0; f < frames; ++f) {
                PushSampleLocked(0.0f);
                PushSampleLocked(0.0f);
            }
            return;
        }

        const float zg = dsp.zone_gain.load();
        const float tl = dsp.trim_l.load();
        const float tr = dsp.trim_r.load();
        const float tc = dsp.trim_c.load();
        const float tlfe = dsp.trim_lfe.load();

        for (size_t f = 0; f < frames; ++f) {
            const float* ch = pcm14 + f * kNumChannels;
            float left = (ch[0] * tl) + (0.707f * ch[2] * tc) + (0.5f * ch[3] * tlfe) +
                         0.707f * (ch[4] + ch[6] + ch[8] + ch[10] + ch[12]);
            float right = (ch[1] * tr) + (0.707f * ch[2] * tc) + (0.5f * ch[3] * tlfe) +
                          0.707f * (ch[5] + ch[7] + ch[9] + ch[11] + ch[13]);

            left = std::clamp(left * 0.45f * zg, -1.0f, 1.0f);
            right = std::clamp(right * 0.45f * zg, -1.0f, 1.0f);

            PushSampleLocked(left);
            PushSampleLocked(right);
        }
    }

    size_t PopSamples(float* out, size_t count) {
        std::lock_guard<std::mutex> lock(mtx_);
        size_t avail = std::min(count, size_);
        for (size_t i = 0; i < avail; ++i) {
            out[i] = buf_[read_idx_];
            read_idx_ = (read_idx_ + 1) % buf_.size();
        }
        size_ -= avail;
        if (avail < count) {
            std::fill(out + avail, out + count, 0.0f);
        }
        return avail;
    }

private:
    void PushSampleLocked(float s) {
        if (size_ == buf_.size()) {
            read_idx_ = (read_idx_ + 1) % buf_.size();
            --size_;
        }
        buf_[write_idx_] = s;
        write_idx_ = (write_idx_ + 1) % buf_.size();
        ++size_;
    }

    std::mutex mtx_;
    std::vector<float> buf_;
    size_t read_idx_{0};
    size_t write_idx_{0};
    size_t size_{0};
};

void AdjustAtomicFloat(std::atomic<float>& target, float delta, float lo, float hi) {
    float next = std::clamp(target.load() + delta, lo, hi);
    target.store(next);
}

void PollZoneControls(std::string_view room_name, ZoneDspState& dsp) {
    char ch = 0;
    bool changed = false;
    while (::read(STDIN_FILENO, &ch, 1) == 1) {
        switch (ch) {
            case 'q':
            case 'Q': g_running.store(false); break;
            case 'm':
            case 'M': dsp.muted.store(!dsp.muted.load()); changed = true; break;
            case '-':
            case '_': AdjustAtomicFloat(dsp.zone_gain, -0.05f, 0.0f, 2.0f); changed = true; break;
            case '=':
            case '+': AdjustAtomicFloat(dsp.zone_gain, 0.05f, 0.0f, 2.0f); changed = true; break;
            case '1': AdjustAtomicFloat(dsp.trim_l, -0.10f, 0.0f, 2.0f); changed = true; break;
            case '2': AdjustAtomicFloat(dsp.trim_l, 0.10f, 0.0f, 2.0f); changed = true; break;
            case '3': AdjustAtomicFloat(dsp.trim_r, -0.10f, 0.0f, 2.0f); changed = true; break;
            case '4': AdjustAtomicFloat(dsp.trim_r, 0.10f, 0.0f, 2.0f); changed = true; break;
            case '5': AdjustAtomicFloat(dsp.trim_c, -0.10f, 0.0f, 2.0f); changed = true; break;
            case '6': AdjustAtomicFloat(dsp.trim_c, 0.10f, 0.0f, 2.0f); changed = true; break;
            case '7': AdjustAtomicFloat(dsp.trim_lfe, -0.10f, 0.0f, 2.0f); changed = true; break;
            case '8': AdjustAtomicFloat(dsp.trim_lfe, 0.10f, 0.0f, 2.0f); changed = true; break;
            case '0':
                dsp.zone_gain.store(1.0f);
                dsp.muted.store(false);
                dsp.trim_l.store(1.0f);
                dsp.trim_r.store(1.0f);
                dsp.trim_c.store(1.0f);
                dsp.trim_lfe.store(1.0f);
                changed = true;
                break;
            default: break;
        }
    }
    if (changed) {
        SaveZoneConfig(room_name, dsp);
    }
}

#ifndef BTVOS_DRM_BACKEND
void SdlAudioCallback(void* userdata, uint8_t* stream, int len) {
    auto* ring = static_cast<StereoMixRingBuffer*>(userdata);
    size_t samples = static_cast<size_t>(len) / sizeof(float);
    ring->PopSamples(reinterpret_cast<float*>(stream), samples);
}
#endif

} // namespace

int main(int argc, char** argv) {
    uint16_t port = (argc > 1) ? static_cast<uint16_t>(std::stoi(argv[1])) : 9140;
    std::string mcast_group = (argc > 2) ? argv[2] : "239.255.9.14";
    std::string room_name = (argc > 3) ? argv[3] : "Zone-1";

    ZoneDspState dsp{};
    LoadZoneConfig(room_name, dsp);
    if (argc > 4) {
        dsp.zone_gain.store(std::clamp(std::stof(argv[4]), 0.0f, 2.0f));
        SaveZoneConfig(room_name, dsp);
    }

    std::signal(SIGINT, HandleSigInt);
    std::signal(SIGTERM, HandleSigInt);
    TerminalRawGuard tty_guard;

    int sock = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        std::cerr << "[Receiver] Failed to create UDP socket.\n";
        return 1;
    }

    int reuse = 1;
    ::setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
#ifdef SO_REUSEPORT
    ::setsockopt(sock, SOL_SOCKET, SO_REUSEPORT, &reuse, sizeof(reuse));
#endif

    sockaddr_in bind_addr{};
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    bind_addr.sin_port = htons(port);

    if (::bind(sock, reinterpret_cast<const sockaddr*>(&bind_addr), sizeof(bind_addr)) < 0) {
        std::cerr << "[Receiver] Failed to bind UDP port " << port << "\n";
        ::close(sock);
        return 1;
    }

    in_addr group_addr{};
    if (!mcast_group.empty() && ::inet_pton(AF_INET, mcast_group.c_str(), &group_addr) == 1) {
        if ((ntohl(group_addr.s_addr) & 0xF0000000U) == 0xE0000000U) {
            ip_mreq mreq{};
            mreq.imr_multiaddr = group_addr;
            mreq.imr_interface.s_addr = htonl(INADDR_ANY);
            if (::setsockopt(sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) == 0) {
                std::cout << "[" << room_name << "] Joined multicast group " << mcast_group << ":" << port << "\n";
            }
        }
    }

    timeval tv{};
    tv.tv_sec = 0;
    tv.tv_usec = 100000;
    ::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    StereoMixRingBuffer ring_buffer(kSampleRate * 2);

#ifndef BTVOS_DRM_BACKEND
    if (SDL_Init(SDL_INIT_AUDIO) != 0) {
        std::cerr << "[Receiver] SDL_Init(AUDIO) failed: " << SDL_GetError() << "\n";
        ::close(sock);
        return 1;
    }

    SDL_AudioSpec desired{};
    desired.freq = kSampleRate;
    desired.format = AUDIO_F32SYS;
    desired.channels = 2;
    desired.samples = 512;
    desired.callback = SdlAudioCallback;
    desired.userdata = &ring_buffer;

    SDL_AudioSpec obtained{};
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &desired, &obtained, 0);
    if (dev == 0) {
        std::cerr << "[Receiver] SDL_OpenAudioDevice failed: " << SDL_GetError() << "\n";
        SDL_Quit();
        ::close(sock);
        return 1;
    }
    SDL_PauseAudioDevice(dev, 0);
    const char* driver_name = SDL_GetCurrentAudioDriver();
    std::cout << "[" << room_name << "] Listening on UDP :" << port
              << " | Backend: " << (driver_name ? driver_name : "SDL2") << "\n";
#else
    snd_pcm_t* alsa_handle = nullptr;
    if (snd_pcm_open(&alsa_handle, "default", SND_PCM_STREAM_PLAYBACK, 0) < 0 ||
        snd_pcm_set_params(alsa_handle, SND_PCM_FORMAT_FLOAT_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
                           2, kSampleRate, 1, 40000) < 0) {
        std::cerr << "[Receiver] Failed to initialize ALSA playback.\n";
        ::close(sock);
        return 1;
    }
    std::cout << "[" << room_name << "] Listening on UDP :" << port << " | Backend: ALSA (48000 Hz)\n";
#endif

    std::cout << "Saved to: " << ZoneConfigPath(room_name) << "\n";
    std::cout << "Controls: [-/+] Zone Vol | [M] Mute | [1/2] L | [3/4] R | [5/6] C | [7/8] LFE | [0] Reset | [Q] Quit\n";

    std::vector<uint8_t> rx_buf(65536);
    std::array<float, kNumChannels> peak_levels{};
    uint64_t packets_rx = 0;
    auto last_print = std::chrono::steady_clock::now();
    auto last_hb = last_print - std::chrono::seconds(2);

    while (g_running.load()) {
        PollZoneControls(room_name, dsp);

        sockaddr_in src_addr{};
        socklen_t src_len = sizeof(src_addr);
        ssize_t bytes = ::recvfrom(sock, rx_buf.data(), rx_buf.size(), 0,
                                   reinterpret_cast<sockaddr*>(&src_addr), &src_len);

        if (bytes >= static_cast<ssize_t>(sizeof(ZoneControlPacket))) {
            uint32_t magic = 0;
            std::memcpy(&magic, rx_buf.data(), sizeof(magic));
            if (magic == kZoneControlMagic) {
                ZoneControlPacket ctrl{};
                std::memcpy(&ctrl, rx_buf.data(), sizeof(ctrl));
                ctrl.target_zone[sizeof(ctrl.target_zone) - 1] = '\0';
                std::string target = SanitizeZoneId(ctrl.target_zone);
                std::string local = SanitizeZoneId(room_name);
                if (target == "all" || target == local) {
                    if (ctrl.command == 1) dsp.muted.store(!dsp.muted.load());
                    else if (ctrl.command == 2) AdjustAtomicFloat(dsp.zone_gain, ctrl.value, 0.0f, 2.0f);
                    else if (ctrl.command == 3) {
                        dsp.zone_gain.store(1.0f);
                        dsp.muted.store(false);
                        dsp.trim_l.store(1.0f);
                        dsp.trim_r.store(1.0f);
                        dsp.trim_c.store(1.0f);
                        dsp.trim_lfe.store(1.0f);
                    }
                    SaveZoneConfig(room_name, dsp);
                }
                continue;
            }
        }

        if (bytes >= static_cast<ssize_t>(sizeof(UdpPcmPacketHeader))) {
            UdpPcmPacketHeader hdr{};
            std::memcpy(&hdr, rx_buf.data(), sizeof(hdr));

            if (hdr.magic == kPacketMagic && hdr.channels == kNumChannels) {
                size_t expected_pcm_bytes = static_cast<size_t>(hdr.frames_per_packet) * kNumChannels * sizeof(float);
                if (static_cast<size_t>(bytes) >= sizeof(hdr) + expected_pcm_bytes) {
                    const float* pcm = reinterpret_cast<const float*>(rx_buf.data() + sizeof(hdr));
                    ring_buffer.PushDownmixedStereo(pcm, hdr.frames_per_packet, dsp);

#ifdef BTVOS_DRM_BACKEND
                    std::vector<float> stereo_out(hdr.frames_per_packet * 2);
                    ring_buffer.PopSamples(stereo_out.data(), stereo_out.size());
                    snd_pcm_sframes_t written = snd_pcm_writei(alsa_handle, stereo_out.data(), hdr.frames_per_packet);
                    if (written < 0) snd_pcm_recover(alsa_handle, static_cast<int>(written), 1);
#endif

                    for (size_t f = 0; f < hdr.frames_per_packet; ++f) {
                        for (size_t ch = 0; ch < kNumChannels; ++ch) {
                            float v = std::abs(pcm[f * kNumChannels + ch]);
                            peak_levels[ch] = std::max(peak_levels[ch], v);
                        }
                    }
                    ++packets_rx;
                }
            }
        }

        auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_hb).count() >= 1000) {
            last_hb = now;
            SendZoneHeartbeat(sock, mcast_group, port, room_name, dsp);
        }
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_print).count() >= 250) {
            last_print = now;
            int vol_pct = static_cast<int>(std::round(dsp.zone_gain.load() * 100.0f));
            std::cout << "\r[" << room_name
                      << (dsp.muted.load() ? " MUTED" : (" VOL:" + std::to_string(vol_pct) + "%"))
                      << " L:" << std::fixed << std::setprecision(1) << dsp.trim_l.load()
                      << " R:" << dsp.trim_r.load()
                      << " C:" << dsp.trim_c.load()
                      << " LFE:" << dsp.trim_lfe.load()
                      << " PKTS:" << packets_rx << "] ";
            for (size_t ch = 0; ch < 6; ++ch) {
                int bars = static_cast<int>(std::round(std::clamp(peak_levels[ch], 0.0f, 1.0f) * 3.0f));
                std::cout << kLabels[ch] << ":" << std::string(bars, '#') << std::string(3 - bars, '.') << " ";
            }
            for (size_t ch = 0; ch < kNumChannels; ++ch) peak_levels[ch] *= 0.35f;
            std::cout << std::flush;
        }
    }

    SaveZoneConfig(room_name, dsp);
    std::cout << "\n[" << room_name << "] Settings saved. Shutting down.\n";
#ifndef BTVOS_DRM_BACKEND
    SDL_CloseAudioDevice(dev);
    SDL_Quit();
#else
    snd_pcm_close(alsa_handle);
#endif
    ::close(sock);
    return 0;
}
