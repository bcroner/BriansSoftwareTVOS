// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/media/AudioSink.hpp"
#include "btvos/media/SurroundProtocol.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <thread>
#include <vector>

#ifdef BTVOS_DRM_BACKEND
#include <alsa/asoundlib.h>
#else
#include <SDL.h>
#endif

namespace btvos::media {
namespace {

#ifdef BTVOS_DRM_BACKEND
void IgnoreAlsaMessage(const char*, int, const char*, int, const char*, ...) {}

class AlsaSink final : public AudioSink {
public:
    ~AlsaSink() override { Close(); }

    bool Open(int channels, std::string& error) override {
        // Failures are reported through `error`; the library's own lines would fill the log while retrying.
        snd_lib_error_set_handler(IgnoreAlsaMessage);
        std::vector<std::string> names;
        if (const char* env = std::getenv("BTVOS_ALSA_DEVICE"); env && *env) names = {env};
        else if (channels == 6) names = {"surround51", "hdmi", "plughw:0,3", "default"};
        else names = {"default", "sysdefault", "plughw:0,0", "hdmi"};
        for (const auto& name : names) {
            int rc = snd_pcm_open(&pcm_, name.c_str(), SND_PCM_STREAM_PLAYBACK, 0);
            if (rc < 0) {
                pcm_ = nullptr;
            } else {
                for (snd_pcm_format_t format : {SND_PCM_FORMAT_FLOAT, SND_PCM_FORMAT_S32, SND_PCM_FORMAT_S16}) {
                    rc = Configure(format, static_cast<unsigned>(channels));
                    if (rc == 0) {
                        format_ = format;
                        channels_ = channels;
                        return true;
                    }
                }
                Close();
            }
            if (error.empty()) error = name + ": " + snd_strerror(rc);
        }
        return false;
    }

    bool Write(const float* in, size_t frames) override {
        const size_t width = format_ == SND_PCM_FORMAT_S16 ? 2 : 4;
        const auto ch = static_cast<size_t>(channels_);
        bytes_.resize(frames * ch * width);
        // ALSA orders 5.1 as L R LS RS C LFE.
        static constexpr size_t kOrder[6] = {0, 1, 4, 5, 2, 3};
        for (size_t i = 0; i < frames * ch; ++i) {
            const float v = ch == 6 ? in[i - i % 6 + kOrder[i % 6]] : in[i];
            if (format_ == SND_PCM_FORMAT_FLOAT) reinterpret_cast<float*>(bytes_.data())[i] = v;
            else if (width == 4) reinterpret_cast<int32_t*>(bytes_.data())[i] = static_cast<int32_t>(static_cast<double>(v) * 2147483647.0);
            else reinterpret_cast<int16_t*>(bytes_.data())[i] = static_cast<int16_t>(v * 32767.0f);
        }
        const uint8_t* at = bytes_.data();
        while (frames > 0) {
            const snd_pcm_sframes_t n = snd_pcm_writei(pcm_, at, frames);
            if (n < 0) {
                if (snd_pcm_recover(pcm_, static_cast<int>(n), 1) < 0) return false;
                continue;
            }
            at += static_cast<size_t>(n) * ch * width;
            frames -= static_cast<size_t>(n);
        }
        return true;
    }

    double LatencySeconds() const override {
        snd_pcm_sframes_t delay = 0;
        if (snd_pcm_delay(pcm_, &delay) < 0 || delay < 0) return 0.0;
        return static_cast<double>(delay) / kSampleRate;
    }

private:
    void Close() {
        if (pcm_) snd_pcm_close(pcm_);
        pcm_ = nullptr;
    }

    // Takes the buffer sizes nearest to what we want rather than insisting on them.
    int Configure(snd_pcm_format_t format, unsigned channels) {
        snd_pcm_hw_params_t* hw = nullptr;
        snd_pcm_hw_params_alloca(&hw);
        unsigned rate = kSampleRate;
        snd_pcm_uframes_t buffer = 3072, period = 768;
        int rc;
        if ((rc = snd_pcm_hw_params_any(pcm_, hw)) < 0) return rc;
        if ((rc = snd_pcm_hw_params_set_rate_resample(pcm_, hw, 1)) < 0) return rc;
        if ((rc = snd_pcm_hw_params_set_access(pcm_, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0) return rc;
        if ((rc = snd_pcm_hw_params_set_format(pcm_, hw, format)) < 0) return rc;
        if ((rc = snd_pcm_hw_params_set_channels(pcm_, hw, channels)) < 0) return rc;
        if ((rc = snd_pcm_hw_params_set_rate_near(pcm_, hw, &rate, nullptr)) < 0) return rc;
        if (rate != kSampleRate) return -EINVAL;
        if ((rc = snd_pcm_hw_params_set_buffer_size_near(pcm_, hw, &buffer)) < 0) return rc;
        if ((rc = snd_pcm_hw_params_set_period_size_near(pcm_, hw, &period, nullptr)) < 0) return rc;
        if ((rc = snd_pcm_hw_params(pcm_, hw)) < 0) return rc;

        snd_pcm_sw_params_t* sw = nullptr;
        snd_pcm_sw_params_alloca(&sw);
        if ((rc = snd_pcm_sw_params_current(pcm_, sw)) < 0) return rc;
        if ((rc = snd_pcm_sw_params_set_start_threshold(pcm_, sw, buffer > period ? buffer - period : buffer)) < 0) return rc;
        if ((rc = snd_pcm_sw_params(pcm_, sw)) < 0) return rc;
        return snd_pcm_prepare(pcm_);
    }

    snd_pcm_t* pcm_{nullptr};
    snd_pcm_format_t format_{SND_PCM_FORMAT_FLOAT};
    int channels_{2};
    std::vector<uint8_t> bytes_;
};
#else
class SdlSink final : public AudioSink {
public:
    ~SdlSink() override {
        if (dev_) SDL_CloseAudioDevice(dev_);
        if (ours_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    bool Open(int channels, std::string& error) override {
        // The shell starts SDL before any thread; the receiver leaves it to us.
        if (!SDL_WasInit(SDL_INIT_AUDIO)) ours_ = SDL_InitSubSystem(SDL_INIT_AUDIO) == 0;
        SDL_AudioSpec want{};
        want.freq = static_cast<int>(kSampleRate);
        want.format = AUDIO_F32SYS;
        want.channels = static_cast<uint8_t>(channels);
        want.samples = 512;
        dev_ = SDL_WasInit(SDL_INIT_AUDIO) ? SDL_OpenAudioDevice(nullptr, 0, &want, nullptr, 0) : 0; // SDL converts if it must
        if (!dev_) {
            error = SDL_GetError();
            return false;
        }
        frame_bytes_ = static_cast<uint32_t>(channels) * sizeof(float);
        SDL_PauseAudioDevice(dev_, 0);
        return true;
    }

    bool Write(const float* in, size_t frames) override {
        // Keep about 40 ms queued. A device that stops draining for a second has gone away.
        const uint32_t limit = 2048 * frame_bytes_;
        for (int waited = 0; SDL_GetQueuedAudioSize(dev_) > limit; ++waited) {
            if (waited > 500 || SDL_GetAudioDeviceStatus(dev_) == SDL_AUDIO_STOPPED) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return SDL_QueueAudio(dev_, in, static_cast<uint32_t>(frames) * frame_bytes_) == 0;
    }

    double LatencySeconds() const override {
        return static_cast<double>(SDL_GetQueuedAudioSize(dev_) / frame_bytes_ + 512) / kSampleRate;
    }

private:
    SDL_AudioDeviceID dev_{0};
    uint32_t frame_bytes_{8};
    bool ours_{false};
};
#endif

} // namespace

std::unique_ptr<AudioSink> CreateSystemAudioSink() {
#ifdef BTVOS_DRM_BACKEND
    return std::make_unique<AlsaSink>();
#else
    return std::make_unique<SdlSink>();
#endif
}

} // namespace btvos::media
