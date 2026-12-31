// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/media/MediaEngine.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <iostream>

#ifdef BTVOS_HAS_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}
#endif

namespace btvos::media {

#ifdef BTVOS_HAS_FFMPEG
namespace {

using SteadyClock = std::chrono::steady_clock;

constexpr size_t kMaxQueuedBytes = 48u << 20;
constexpr size_t kEnoughPackets = 120;
constexpr size_t kMaxFrameBytesQueued = 128u << 20;
constexpr auto kOpenTimeout = std::chrono::seconds(20);
constexpr auto kReadTimeout = std::chrono::seconds(20);

struct Free {
    void operator()(AVPacket* p) const { av_packet_free(&p); }
    void operator()(AVFrame* p) const { av_frame_free(&p); }
    void operator()(AVCodecContext* p) const { avcodec_free_context(&p); }
    void operator()(AVFormatContext* p) const { avformat_close_input(&p); }
    void operator()(SwrContext* p) const { swr_free(&p); }
    void operator()(SwsContext* p) const { sws_freeContext(p); }
    void operator()(AVBufferRef* p) const { av_buffer_unref(&p); }
};
template <class T> using Own = std::unique_ptr<T, Free>;

std::string AvError(int rc) {
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(rc, buf, sizeof(buf));
    return buf;
}

// Where a source channel lands in the 14-channel bed. -1 is dropped.
int SlotFor(AVChannel ch, bool has_side_pair) {
    switch (ch) {
        case AV_CHAN_FRONT_LEFT: case AV_CHAN_STEREO_LEFT: return 0;
        case AV_CHAN_FRONT_RIGHT: case AV_CHAN_STEREO_RIGHT: return 1;
        case AV_CHAN_FRONT_CENTER: return 2;
        case AV_CHAN_LOW_FREQUENCY: return 3;
        case AV_CHAN_SIDE_LEFT: return 4;
        case AV_CHAN_SIDE_RIGHT: return 5;
        // In 5.1 the back pair is the only surround pair, so it belongs beside the listener.
        case AV_CHAN_BACK_LEFT: return has_side_pair ? 6 : 4;
        case AV_CHAN_BACK_RIGHT: return has_side_pair ? 7 : 5;
        case AV_CHAN_TOP_FRONT_LEFT: case AV_CHAN_TOP_SIDE_LEFT: return 8;
        case AV_CHAN_TOP_FRONT_RIGHT: case AV_CHAN_TOP_SIDE_RIGHT: return 9;
        case AV_CHAN_TOP_BACK_LEFT: return 10;
        case AV_CHAN_TOP_BACK_RIGHT: return 11;
        case AV_CHAN_WIDE_LEFT: case AV_CHAN_FRONT_LEFT_OF_CENTER: return 12;
        case AV_CHAN_WIDE_RIGHT: case AV_CHAN_FRONT_RIGHT_OF_CENTER: return 13;
        default: return -1;
    }
}

struct PacketItem {
    Own<AVPacket> packet; // null means: the stream ended, flush the decoder
    uint64_t serial;
};

} // namespace

struct MediaEngine::Session {
    std::atomic<bool> stop{false};
    std::atomic<int64_t> io_deadline_ns{0};

    std::mutex mutex;
    std::condition_variable changed;
    std::deque<PacketItem> video_packets;
    std::deque<PacketItem> audio_packets;
    size_t queued_bytes{0};
    std::deque<VideoFrame> frames;
    uint64_t serial{0};
    bool seek_wanted{false};
    double seek_to{0.0};
    bool video_done{true};
    bool audio_done{true};
    bool demux_done{false};
    bool showed_first{false};

    void Deadline(SteadyClock::duration d) {
        io_deadline_ns.store((SteadyClock::now() + d).time_since_epoch().count());
    }
    static int Interrupted(void* opaque) {
        auto* s = static_cast<Session*>(opaque);
        return s->stop.load() || SteadyClock::now().time_since_epoch().count() > s->io_deadline_ns.load();
    }
    void ClearQueuesLocked() {
        video_packets.clear();
        audio_packets.clear();
        frames.clear();
        queued_bytes = 0;
    }
    // The next packet for one decoder, or false when the session is over.
    bool Pop(std::deque<PacketItem>& queue, PacketItem& out) {
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait(lock, [&] { return stop.load() || !queue.empty(); });
        if (stop.load()) return false;
        out = std::move(queue.front());
        queue.pop_front();
        if (out.packet) queued_bytes -= static_cast<size_t>(out.packet->size);
        changed.notify_all();
        return true;
    }
    uint64_t Serial() {
        std::lock_guard<std::mutex> lock(mutex);
        return serial;
    }
};

namespace {

AVPixelFormat PickHwFormat(AVCodecContext* ctx, const AVPixelFormat* offered) {
    const auto wanted = static_cast<AVPixelFormat>(reinterpret_cast<intptr_t>(ctx->opaque));
    for (const AVPixelFormat* f = offered; *f != AV_PIX_FMT_NONE; ++f) {
        if (*f == wanted) return *f;
    }
    for (const AVPixelFormat* f = offered; *f != AV_PIX_FMT_NONE; ++f) {
        const AVPixFmtDescriptor* d = av_pix_fmt_desc_get(*f);
        if (d && !(d->flags & AV_PIX_FMT_FLAG_HWACCEL)) return *f;
    }
    return AV_PIX_FMT_NONE;
}

void TryHardware(AVCodecContext* ctx, const AVCodec* codec, Own<AVBufferRef>& device) {
    const char* setting = std::getenv("BTVOS_HWACCEL");
    if (setting && std::string(setting) == "off") return;
#ifdef __APPLE__
    constexpr AVHWDeviceType kType = AV_HWDEVICE_TYPE_VIDEOTOOLBOX;
#else
    constexpr AVHWDeviceType kType = AV_HWDEVICE_TYPE_VAAPI;
#endif
    for (int i = 0;; ++i) {
        const AVCodecHWConfig* cfg = avcodec_get_hw_config(codec, i);
        if (!cfg) return;
        if (cfg->device_type != kType || !(cfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX)) continue;
        AVBufferRef* raw = nullptr;
        if (av_hwdevice_ctx_create(&raw, kType, nullptr, nullptr, 0) < 0) return;
        device.reset(raw);
        ctx->hw_device_ctx = av_buffer_ref(raw);
        ctx->opaque = reinterpret_cast<void*>(static_cast<intptr_t>(cfg->pix_fmt));
        ctx->get_format = PickHwFormat;
        return;
    }
}

Own<AVCodecContext> OpenDecoder(const AVStream* st, Own<AVBufferRef>* hw_device) {
    const AVCodec* codec = avcodec_find_decoder(st->codecpar->codec_id);
    if (!codec) return nullptr;
    Own<AVCodecContext> ctx(avcodec_alloc_context3(codec));
    if (!ctx || avcodec_parameters_to_context(ctx.get(), st->codecpar) < 0) return nullptr;
    ctx->pkt_timebase = st->time_base;
    if (hw_device) {
        ctx->thread_count = 0;
        TryHardware(ctx.get(), codec, *hw_device);
    }
    if (avcodec_open2(ctx.get(), codec, nullptr) < 0) return nullptr;
    return ctx;
}

int FindStream(AVFormatContext* fmt, AVMediaType type, int related) {
    const int best = av_find_best_stream(fmt, type, -1, related, nullptr, 0);
    if (best < 0) return -1;
    // Cover art in a music file is not a film.
    return (fmt->streams[best]->disposition & AV_DISPOSITION_ATTACHED_PIC) ? -1 : best;
}

class FrameConverter {
public:
    bool Convert(const AVFrame* src, int max_w, int max_h, VideoFrame& out) {
        const double fit = std::min({1.0, static_cast<double>(max_w) / src->width, static_cast<double>(max_h) / src->height});
        out.width = std::max(2, static_cast<int>(std::lround(src->width * fit)));
        out.height = std::max(2, static_cast<int>(std::lround(src->height * fit)));
        sws_.reset(sws_getCachedContext(sws_.release(), src->width, src->height, static_cast<AVPixelFormat>(src->format),
                                        out.width, out.height, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr));
        if (!sws_) return false;
        const bool hd = src->colorspace == AVCOL_SPC_BT709 || (src->colorspace == AVCOL_SPC_UNSPECIFIED && src->height >= 720);
        const bool uhd = src->colorspace == AVCOL_SPC_BT2020_NCL || src->colorspace == AVCOL_SPC_BT2020_CL;
        const int* table = sws_getCoefficients(uhd ? SWS_CS_BT2020 : hd ? SWS_CS_ITU709 : SWS_CS_ITU601);
        sws_setColorspaceDetails(sws_.get(), table, src->color_range == AVCOL_RANGE_JPEG, table, 1, 0, 1 << 16, 1 << 16);
        out.rgba.resize(static_cast<size_t>(out.width) * out.height * 4);
        uint8_t* planes[1] = {out.rgba.data()};
        int strides[1] = {out.width * 4};
        if (sws_scale(sws_.get(), src->data, src->linesize, 0, src->height, planes, strides) <= 0) return false;
        const AVRational sar = src->sample_aspect_ratio;
        const double pixel = sar.num > 0 && sar.den > 0 ? av_q2d(sar) : 1.0;
        out.aspect = static_cast<float>(pixel * src->width / src->height);
        return true;
    }

private:
    Own<SwsContext> sws_;
};

} // namespace

void MediaEngine::Run() {
    Session& s = *session_;
    s.Deadline(kOpenTimeout);

    AVFormatContext* raw = avformat_alloc_context();
    raw->interrupt_callback = {&Session::Interrupted, &s};
    AVDictionary* opts = nullptr;
    av_dict_set(&opts, "user_agent", "BriansSoftwareTVOS/" BTVOS_VERSION, 0);
    int rc = avformat_open_input(&raw, uri_.c_str(), nullptr, &opts);
    av_dict_free(&opts);
    if (rc < 0) return Fail(rc == AVERROR_EXIT ? "NO ANSWER FROM THE SERVER" : AvError(rc));
    Own<AVFormatContext> fmt(raw);
    rc = avformat_find_stream_info(fmt.get(), nullptr);
    if (rc < 0) return Fail(rc == AVERROR_EXIT ? "NO ANSWER FROM THE SERVER" : AvError(rc));

    const int vi = FindStream(fmt.get(), AVMEDIA_TYPE_VIDEO, -1);
    const int ai = FindStream(fmt.get(), AVMEDIA_TYPE_AUDIO, vi);
    Own<AVBufferRef> hw_device;
    Own<AVCodecContext> vdec = vi >= 0 ? OpenDecoder(fmt->streams[vi], &hw_device) : nullptr;
    Own<AVCodecContext> adec = ai >= 0 ? OpenDecoder(fmt->streams[ai], nullptr) : nullptr;
    if (!vdec && !adec) return Fail("NOTHING PLAYABLE IN THIS STREAM");
    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        const int n = static_cast<int>(i);
        const bool used = (n == vi && vdec) || (n == ai && adec);
        fmt->streams[i]->discard = used ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
    }

    // Everything outside sees time that starts at zero, whatever the file says.
    const double origin = fmt->start_time != AV_NOPTS_VALUE ? static_cast<double>(fmt->start_time) / AV_TIME_BASE : 0.0;
    if (fmt->duration > 0) duration_.store(static_cast<double>(fmt->duration) / AV_TIME_BASE);
    has_video_.store(vdec != nullptr);
    if (!vdec) SetDecoderName("AUDIO");
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.video_done = !vdec;
        s.audio_done = !adec;
    }
    // TogglePlayPause may already have paused a stream that was still opening.
    PlaybackState opening = PlaybackState::Opening;
    state_.compare_exchange_strong(opening, PlaybackState::Playing);

    std::thread video_thread;
    if (vdec) video_thread = std::thread([&] {
        const AVRational tb = fmt->streams[vi]->time_base;
        const AVRational rate = av_guess_frame_rate(fmt.get(), fmt->streams[vi], nullptr);
        const double frame_time = rate.num > 0 ? 1.0 / av_q2d(rate) : 1.0 / 30.0;
        Own<AVFrame> frame(av_frame_alloc()), copy(av_frame_alloc());
        FrameConverter converter;
        uint64_t serial = s.Serial();
        double next_pts = 0.0;
        std::string named;
        PacketItem item;
        while (s.Pop(s.video_packets, item)) {
            if (item.serial != serial) {
                avcodec_flush_buffers(vdec.get());
                serial = item.serial;
            }
            int sent;
            do {
                sent = avcodec_send_packet(vdec.get(), item.packet.get());
                while (avcodec_receive_frame(vdec.get(), frame.get()) == 0) {
                    const AVFrame* src = frame.get();
                    std::string name = "SOFTWARE";
                    if (frame->hw_frames_ctx) {
                        av_frame_unref(copy.get());
                        if (av_hwframe_transfer_data(copy.get(), frame.get(), 0) < 0) continue;
                        av_frame_copy_props(copy.get(), frame.get());
                        src = copy.get();
#ifdef __APPLE__
                        name = "VIDEOTOOLBOX";
#else
                        name = "VAAPI";
#endif
                    }
                    if (name != named) SetDecoderName(named = name);
                    VideoFrame out;
                    const int64_t ts = frame->best_effort_timestamp;
                    out.pts = ts != AV_NOPTS_VALUE ? ts * av_q2d(tb) - origin : next_pts;
                    next_pts = out.pts + frame_time;
                    if (!converter.Convert(src, max_w_.load(), max_h_.load(), out)) continue;

                    const size_t room = std::clamp<size_t>(kMaxFrameBytesQueued / out.rgba.size(), 3, 12);
                    std::unique_lock<std::mutex> lock(s.mutex);
                    s.changed.wait(lock, [&] { return s.stop.load() || s.serial != serial || s.frames.size() < room; });
                    if (s.stop.load()) return;
                    if (s.serial != serial) break;
                    s.frames.push_back(std::move(out));
                }
            } while (sent == AVERROR(EAGAIN) && !s.stop.load() && s.Serial() == serial);
            if (!item.packet) {
                std::lock_guard<std::mutex> lock(s.mutex);
                if (s.serial == serial) s.video_done = true;
            }
        }
    });

    std::thread audio_thread;
    if (adec) audio_thread = std::thread([&] {
        const AVRational tb = fmt->streams[ai]->time_base;
        Own<AVFrame> frame(av_frame_alloc());
        Own<SwrContext> swr;
        AVChannelLayout in_layout{};
        int in_rate = 0, in_format = -1, in_channels = 0;
        std::array<int, 64> slots{};
        std::vector<float> planar_in, bed;
        uint64_t serial = s.Serial();
        double next_pts = 0.0;
        PacketItem item;
        while (s.Pop(s.audio_packets, item)) {
            if (item.serial != serial) {
                avcodec_flush_buffers(adec.get());
                swr.reset();
                in_rate = 0;
                serial = item.serial;
            }
            int sent;
            do {
                sent = avcodec_send_packet(adec.get(), item.packet.get());
                while (avcodec_receive_frame(adec.get(), frame.get()) == 0) {
                    if (!swr || in_rate != frame->sample_rate || in_format != frame->format ||
                        av_channel_layout_compare(&in_layout, &frame->ch_layout) != 0) {
                        av_channel_layout_uninit(&in_layout);
                        av_channel_layout_copy(&in_layout, &frame->ch_layout);
                        in_rate = frame->sample_rate;
                        in_format = frame->format;
                        in_channels = in_layout.nb_channels;
                        SwrContext* fresh = nullptr;
                        AVChannelLayout known{};
                        if (in_layout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default(&known, in_channels);
                        else av_channel_layout_copy(&known, &in_layout);
                        const int made = swr_alloc_set_opts2(&fresh, &known, AV_SAMPLE_FMT_FLT, static_cast<int>(kSampleRate),
                                                             &known, static_cast<AVSampleFormat>(in_format), in_rate, 0, nullptr);
                        swr.reset(fresh);
                        const bool side = av_channel_layout_index_from_channel(&known, AV_CHAN_SIDE_LEFT) >= 0;
                        slots.fill(-1);
                        for (int c = 0; c < std::min(in_channels, 64); ++c) {
                            slots[static_cast<size_t>(c)] = SlotFor(av_channel_layout_channel_from_index(&known, static_cast<unsigned>(c)), side);
                        }
                        av_channel_layout_uninit(&known);
                        if (made < 0 || swr_init(swr.get()) < 0) {
                            swr.reset();
                            continue;
                        }
                    }
                    const int room = swr_get_out_samples(swr.get(), frame->nb_samples);
                    planar_in.resize(static_cast<size_t>(std::max(room, 1)) * in_channels);
                    uint8_t* dst[1] = {reinterpret_cast<uint8_t*>(planar_in.data())};
                    const int got = swr_convert(swr.get(), dst, room, const_cast<const uint8_t**>(frame->extended_data), frame->nb_samples);
                    if (got <= 0) continue;
                    bed.assign(static_cast<size_t>(got) * kNumChannels, 0.0f);
                    for (int c = 0; c < std::min(in_channels, 64); ++c) {
                        const int slot = slots[static_cast<size_t>(c)];
                        if (slot < 0) continue;
                        for (int f = 0; f < got; ++f) {
                            bed[static_cast<size_t>(f) * kNumChannels + static_cast<size_t>(slot)] +=
                                planar_in[static_cast<size_t>(f) * in_channels + static_cast<size_t>(c)];
                        }
                    }
                    const int64_t ts = frame->best_effort_timestamp;
                    const double pts = ts != AV_NOPTS_VALUE ? ts * av_q2d(tb) - origin : next_pts;
                    next_pts = pts + static_cast<double>(got) / kSampleRate;
                    if (!bus_.Write(bed.data(), static_cast<size_t>(got), pts, serial, s.stop)) break;
                }
            } while (sent == AVERROR(EAGAIN) && !s.stop.load() && s.Serial() == serial);
            if (!item.packet) {
                bus_.EndOfStream(serial);
                std::lock_guard<std::mutex> lock(s.mutex);
                if (s.serial == serial) s.audio_done = true;
            }
        }
        av_channel_layout_uninit(&in_layout);
    });

    std::string failure;
    while (!s.stop.load()) {
        double seek_to = 0.0;
        bool seek = false;
        {
            std::unique_lock<std::mutex> lock(s.mutex);
            s.changed.wait(lock, [&] {
                if (s.stop.load() || s.seek_wanted) return true;
                if (s.demux_done || s.queued_bytes >= kMaxQueuedBytes) return false;
                const bool video_full = !vdec || s.video_packets.size() >= kEnoughPackets;
                const bool audio_full = !adec || s.audio_packets.size() >= kEnoughPackets;
                return !(video_full && audio_full);
            });
            if (s.stop.load()) break;
            if (s.seek_wanted) {
                seek = true;
                seek_to = s.seek_to;
                s.seek_wanted = false;
            }
        }
        s.Deadline(kReadTimeout);
        if (seek) {
            const auto ts = static_cast<int64_t>((seek_to + origin) * AV_TIME_BASE);
            if (avformat_seek_file(fmt.get(), -1, INT64_MIN, ts, ts, 0) < 0 &&
                av_seek_frame(fmt.get(), -1, ts, AVSEEK_FLAG_BACKWARD) < 0) {
                std::cerr << "[MediaEngine] This stream cannot seek\n";
                continue;
            }
            std::lock_guard<std::mutex> lock(s.mutex);
            s.ClearQueuesLocked();
            s.serial = next_serial_++;
            s.video_done = !vdec;
            s.audio_done = !adec;
            s.demux_done = false;
            s.showed_first = false;
            bus_.Reset(s.serial);
            s.changed.notify_all();
            continue;
        }

        Own<AVPacket> pkt(av_packet_alloc());
        rc = av_read_frame(fmt.get(), pkt.get());
        if (rc == AVERROR(EAGAIN)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        std::lock_guard<std::mutex> lock(s.mutex);
        if (rc < 0) {
            if (rc != AVERROR_EOF && !s.stop.load()) {
                failure = rc == AVERROR_EXIT ? "THE SERVER STOPPED ANSWERING" : AvError(rc);
            }
            s.demux_done = true;
            if (vdec) s.video_packets.push_back({nullptr, s.serial});
            if (adec) s.audio_packets.push_back({nullptr, s.serial});
        } else {
            auto* queue = pkt->stream_index == vi && vdec ? &s.video_packets
                        : pkt->stream_index == ai && adec ? &s.audio_packets : nullptr;
            if (!queue) continue;
            s.queued_bytes += static_cast<size_t>(pkt->size);
            queue->push_back({std::move(pkt), s.serial});
        }
        s.changed.notify_all();
        if (!failure.empty()) break;
    }
    if (!failure.empty()) { // play out what arrived before saying so
        std::unique_lock<std::mutex> lock(s.mutex);
        while (!s.stop.load() && !(s.video_done && s.audio_done && s.frames.empty() && bus_.BufferedFrames() == 0)) {
            s.changed.wait_for(lock, std::chrono::milliseconds(100));
        }
        if (!s.stop.load()) Fail(failure);
        s.stop.store(true);
    }
    s.changed.notify_all();
    if (video_thread.joinable()) video_thread.join();
    if (audio_thread.joinable()) audio_thread.join();
}
#else
struct MediaEngine::Session {
    std::atomic<bool> stop{false};
    std::mutex mutex;
    std::condition_variable changed;
};
void MediaEngine::Run() { Fail("THIS BUILD HAS NO FFMPEG"); }
#endif

MediaEngine::MediaEngine(AudioBus& bus) : bus_(bus) {
#ifdef BTVOS_HAS_FFMPEG
    avformat_network_init();
    av_log_set_level(AV_LOG_ERROR);
#endif
}

MediaEngine::~MediaEngine() {
    Stop();
}

void MediaEngine::Fail(const std::string& why) {
    if (session_->stop.load()) return;
    std::cerr << "[MediaEngine] " << uri_ << ": " << why << "\n";
    {
        std::lock_guard<std::mutex> lock(text_mutex_);
        error_ = why;
    }
    state_.store(PlaybackState::Failed);
}

void MediaEngine::SetDecoderName(std::string name) {
    std::lock_guard<std::mutex> lock(text_mutex_);
    decoder_name_ = std::move(name);
}

std::string MediaEngine::DecoderName() const {
    std::lock_guard<std::mutex> lock(text_mutex_);
    return decoder_name_.empty() ? "IDLE" : decoder_name_;
}

std::string MediaEngine::Error() const {
    std::lock_guard<std::mutex> lock(text_mutex_);
    return error_;
}

std::string MediaEngine::StatusLine() const {
    const std::string& what = title_.empty() ? uri_ : title_;
    switch (State()) {
        case PlaybackState::Idle: return "";
        case PlaybackState::Opening: return "OPENING: " + what;
        case PlaybackState::Playing: return "PLAYING: " + what;
        case PlaybackState::Paused: return "PAUSED: " + what;
        case PlaybackState::Ended: return "FINISHED: " + what;
        case PlaybackState::Failed: return "CANNOT PLAY " + what + ": " + Error();
    }
    return "";
}

void MediaEngine::Open(const std::string& uri, const std::string& title, bool fullscreen) {
    const std::string next_uri = uri, next_title = title; // may refer to our own members
    Stop();
    uri_ = next_uri;
    title_ = next_title;
    fullscreen_ = fullscreen;
    session_ = std::make_unique<Session>();
    const uint64_t serial = next_serial_++;
#ifdef BTVOS_HAS_FFMPEG
    session_->serial = serial;
#endif
    bus_.SetPaused(false);
    bus_.Reset(serial);
    state_.store(PlaybackState::Opening);
    thread_ = std::thread(&MediaEngine::Run, this);
}

void MediaEngine::TogglePlayPause() {
    PlaybackState now = State();
    if (now == PlaybackState::Playing || now == PlaybackState::Opening) {
        if (state_.compare_exchange_strong(now, PlaybackState::Paused)) bus_.SetPaused(true);
    } else if (now == PlaybackState::Paused) {
        state_.store(PlaybackState::Playing);
        bus_.SetPaused(false);
    } else if (now == PlaybackState::Failed || now == PlaybackState::Ended) {
        Open(uri_, title_, fullscreen_); // try again
    }
}

void MediaEngine::SeekBy(double seconds) {
#ifdef BTVOS_HAS_FFMPEG
    const PlaybackState now = State();
    if (!session_ || Duration() <= 0.0 || (now != PlaybackState::Playing && now != PlaybackState::Paused)) return;
    std::lock_guard<std::mutex> lock(session_->mutex);
    // Presses that arrive before the first one is carried out add up.
    const double from = session_->seek_wanted ? session_->seek_to : Position();
    session_->seek_to = std::clamp(from + seconds, 0.0, std::max(0.0, Duration() - 1.0));
    session_->seek_wanted = true;
    last_position_.store(session_->seek_to);
    session_->changed.notify_all();
#else
    (void)seconds;
#endif
}

void MediaEngine::Stop() {
    if (session_) {
        session_->stop.store(true);
        std::lock_guard<std::mutex> lock(session_->mutex);
        session_->changed.notify_all();
    }
    if (thread_.joinable()) thread_.join();
    session_.reset();
    bus_.Reset(next_serial_++);
    bus_.SetPaused(false);
    state_.store(PlaybackState::Idle);
    fullscreen_ = false;
    has_video_.store(false);
    duration_.store(0.0);
    last_position_.store(0.0);
    uri_.clear();
    title_.clear();
    std::lock_guard<std::mutex> lock(text_mutex_);
    decoder_name_.clear();
    error_.clear();
}

void MediaEngine::SetMaxFrameSize(int width, int height) {
    max_w_.store(std::max(width, 320));
    max_h_.store(std::max(height, 180));
}

double MediaEngine::Position() const {
    double pts = 0.0;
    if (!bus_.Clock(pts)) return last_position_.load();
    const double end = Duration();
    return std::clamp(pts, 0.0, end > 0.0 ? end : std::max(pts, 0.0));
}

bool MediaEngine::AcquireLatestFrame(VideoFrame& out) {
#ifdef BTVOS_HAS_FFMPEG
    if (!session_) return false;
    Session& s = *session_;
    double now = 0.0;
    const bool running = bus_.Clock(now);
    std::lock_guard<std::mutex> lock(s.mutex);
    bool found = false;
    if (!running) {
        // No sound will ever start the clock, so the picture does.
        if (s.audio_done && !s.frames.empty() && bus_.BufferedFrames() == 0) bus_.StartWallClock(s.frames.front().pts, s.serial);
        if (!s.frames.empty() && !s.showed_first) { // a still until the sound starts
            out = s.frames.front();
            found = s.showed_first = true;
        }
    } else {
        while (!s.frames.empty() && s.frames.front().pts <= now) {
            out = std::move(s.frames.front());
            s.frames.pop_front();
            found = s.showed_first = true;
        }
        if (found) s.changed.notify_all();
    }
    if (s.demux_done && s.video_done && s.audio_done && s.frames.empty() && bus_.BufferedFrames() == 0) {
        PlaybackState playing = PlaybackState::Playing;
        state_.compare_exchange_strong(playing, PlaybackState::Ended);
    }
    return found;
#else
    (void)out;
    return false;
#endif
}

} // namespace btvos::media
