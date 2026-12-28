// SPDX-License-Identifier: AGPL-3.0-or-later
#include <algorithm>
#include <array>
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <netinet/in.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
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
#pragma pack(pop)

std::atomic<bool> g_running{true};

void HandleSigInt(int) {
    g_running.store(false);
}

class StereoMixRingBuffer {
public:
    explicit StereoMixRingBuffer(size_t capacity_samples)
        : buf_(capacity_samples, 0.0f) {}

    void PushDownmixedStereo(const float* pcm14, size_t frames) {
        std::lock_guard<std::mutex> lock(mtx_);
        for (size_t f = 0; f < frames; ++f) {
            const float* ch = pcm14 + f * kNumChannels;
            float left = ch[0] + 0.707f * ch[2] + 0.5f * ch[3] +
                         0.707f * (ch[4] + ch[6] + ch[8] + ch[10] + ch[12]);
            float right = ch[1] + 0.707f * ch[2] + 0.5f * ch[3] +
                          0.707f * (ch[5] + ch[7] + ch[9] + ch[11] + ch[13]);

            left = std::clamp(left * 0.45f, -1.0f, 1.0f);
            right = std::clamp(right * 0.45f, -1.0f, 1.0f);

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

    std::signal(SIGINT, HandleSigInt);
    std::signal(SIGTERM, HandleSigInt);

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
    tv.tv_usec = 200000;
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
              << " | Backend: " << (driver_name ? driver_name : "SDL2") << " (" << obtained.freq << " Hz)\n";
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

    std::vector<uint8_t> rx_buf(65536);
    std::array<float, kNumChannels> peak_levels{};
    uint64_t packets_rx = 0;
    uint64_t last_seq = 0;
    auto last_print = std::chrono::steady_clock::now();

    while (g_running.load()) {
        sockaddr_in src_addr{};
        socklen_t src_len = sizeof(src_addr);
        ssize_t bytes = ::recvfrom(sock, rx_buf.data(), rx_buf.size(), 0,
                                   reinterpret_cast<sockaddr*>(&src_addr), &src_len);

        if (bytes >= static_cast<ssize_t>(sizeof(UdpPcmPacketHeader))) {
            UdpPcmPacketHeader hdr{};
            std::memcpy(&hdr, rx_buf.data(), sizeof(hdr));

            if (hdr.magic == kPacketMagic && hdr.channels == kNumChannels) {
                size_t expected_pcm_bytes = static_cast<size_t>(hdr.frames_per_packet) * kNumChannels * sizeof(float);
                if (static_cast<size_t>(bytes) >= sizeof(hdr) + expected_pcm_bytes) {
                    const float* pcm = reinterpret_cast<const float*>(rx_buf.data() + sizeof(hdr));
                    ring_buffer.PushDownmixedStereo(pcm, hdr.frames_per_packet);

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
                    last_seq = hdr.sequence;
                }
            }
        }

        auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_print).count() >= 250) {
            last_print = now;
            std::cout << "\r[" << room_name << " PKTS:" << std::setw(6) << packets_rx << " SEQ:" << std::setw(6) << last_seq << "] ";
            for (size_t ch = 0; ch < kNumChannels; ++ch) {
                int bars = static_cast<int>(std::round(std::clamp(peak_levels[ch], 0.0f, 1.0f) * 4.0f));
                std::cout << kLabels[ch] << ":" << std::string(bars, '#') << std::string(4 - bars, '.') << " ";
                peak_levels[ch] *= 0.35f;
            }
            std::cout << std::flush;
        }
    }

    std::cout << "\n[" << room_name << "] Shutting down.\n";
#ifndef BTVOS_DRM_BACKEND
    SDL_CloseAudioDevice(dev);
    SDL_Quit();
#else
    snd_pcm_close(alsa_handle);
#endif
    ::close(sock);
    return 0;
}
