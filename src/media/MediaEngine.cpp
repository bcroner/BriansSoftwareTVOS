// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/media/MediaEngine.hpp"
#include <chrono>
#include <cmath>
#include <iostream>

#ifdef BTVOS_HAS_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}
#endif

namespace btvos::media {

MediaEngine::~MediaEngine() {
    Stop();
}

std::string MediaEngine::ResolveStreamUrl(const std::string& uri) {
    const std::string prefix = "bflix://play/";
    if (uri.rfind(prefix, 0) == 0) {
        return "http://localhost:8080/" + uri.substr(prefix.size());
    }
    if (uri == "bflix://home") {
        return "http://localhost:8080/master.m3u8";
    }
    return uri;
}

bool MediaEngine::OpenStream(const std::string& uri) {
    Stop();
    active_uri_ = uri;
    stop_requested_.store(false);
    playing_.store(true);
    fullscreen_.store(uri.find(".m3u8") != std::string::npos);

    std::string resolved = ResolveStreamUrl(uri);
    std::cout << "[MediaEngine] Opening HLS stream: " << resolved << "\n";
    decode_thread_ = std::thread(&MediaEngine::DecodeLoop, this, resolved);
    return true;
}

void MediaEngine::TogglePlayPause() {
    if (!active_uri_.empty()) {
        bool next = !playing_.load();
        playing_.store(next);
        std::cout << "[MediaEngine] " << (next ? "Playing" : "Paused") << ": " << active_uri_ << "\n";
    }
}

void MediaEngine::Stop() {
    stop_requested_.store(true);
    playing_.store(false);
    fullscreen_.store(false);
    if (decode_thread_.joinable()) {
        decode_thread_.join();
    }
    active_uri_.clear();
    hw_backend_ = "IDLE";
}

bool MediaEngine::AcquireLatestFrame(std::vector<uint8_t>& out_rgba, int& out_w, int& out_h) {
    std::lock_guard<std::mutex> lock(frame_mutex_);
    if (!frame_dirty_ || frame_rgba_.empty()) return false;
    out_rgba = frame_rgba_;
    out_w = frame_w_;
    out_h = frame_h_;
    frame_dirty_ = false;
    return true;
}

void MediaEngine::DecodeLoop(std::string resolved_url) {
#ifdef BTVOS_HAS_FFMPEG
    avformat_network_init();
    AVFormatContext* fmt_ctx = nullptr;
    AVDictionary* opts = nullptr;
    av_dict_set(&opts, "rw_timeout", "2000000", 0);

    if (avformat_open_input(&fmt_ctx, resolved_url.c_str(), nullptr, &opts) == 0 &&
        avformat_find_stream_info(fmt_ctx, nullptr) >= 0) {
        int vid_idx = av_find_best_stream(fmt_ctx, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (vid_idx >= 0) {
            AVStream* st = fmt_ctx->streams[vid_idx];
            const AVCodec* dec = avcodec_find_decoder(st->codecpar->codec_id);
            AVCodecContext* dec_ctx = avcodec_alloc_context3(dec);
            avcodec_parameters_to_context(dec_ctx, st->codecpar);

            AVBufferRef* hw_ctx = nullptr;
#ifdef __APPLE__
            if (av_hwdevice_ctx_create(&hw_ctx, AV_HWDEVICE_TYPE_VIDEOTOOLBOX, nullptr, nullptr, 0) == 0) {
                dec_ctx->hw_device_ctx = av_buffer_ref(hw_ctx);
                hw_backend_ = "VIDEOTOOLBOX HW";
            } else
#endif
            {
                hw_backend_ = "FFMPEG SW";
            }

            if (avcodec_open2(dec_ctx, dec, nullptr) == 0) {
                AVPacket* pkt = av_packet_alloc();
                AVFrame* frame = av_frame_alloc();
                AVFrame* sw_frame = av_frame_alloc();
                SwsContext* sws = nullptr;

                while (!stop_requested_.load()) {
                    if (!playing_.load()) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(16));
                        continue;
                    }
                    if (av_read_frame(fmt_ctx, pkt) < 0) {
                        av_seek_frame(fmt_ctx, vid_idx, 0, AVSEEK_FLAG_BACKWARD);
                        continue;
                    }
                    if (pkt->stream_index == vid_idx && avcodec_send_packet(dec_ctx, pkt) == 0) {
                        while (avcodec_receive_frame(dec_ctx, frame) == 0) {
                            AVFrame* src = frame;
                            if (frame->hw_frames_ctx && av_hwframe_transfer_data(sw_frame, frame, 0) == 0) {
                                src = sw_frame;
                            }
                            int w = src->width;
                            int h = src->height;
                            sws = sws_getCachedContext(sws, w, h, static_cast<AVPixelFormat>(src->format),
                                                       w, h, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
                            std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
                            uint8_t* dst_planes[1] = { rgba.data() };
                            int dst_stride[1] = { w * 4 };
                            sws_scale(sws, src->data, src->linesize, 0, h, dst_planes, dst_stride);

                            {
                                std::lock_guard<std::mutex> lock(frame_mutex_);
                                frame_rgba_ = std::move(rgba);
                                frame_w_ = w;
                                frame_h_ = h;
                                frame_dirty_ = true;
                            }
                            std::this_thread::sleep_for(std::chrono::milliseconds(16));
                        }
                    }
                    av_packet_unref(pkt);
                }
                sws_freeContext(sws);
                av_frame_free(&sw_frame);
                av_frame_free(&frame);
                av_packet_free(&pkt);
            }
            if (hw_ctx) av_buffer_unref(&hw_ctx);
            avcodec_free_context(&dec_ctx);
            avformat_close_input(&fmt_ctx);
            return;
        }
    }
    if (fmt_ctx) avformat_close_input(&fmt_ctx);
#endif

    hw_backend_ = "BRIANSFLIX SYNTH STREAM";
    const int w = 640;
    const int h = 360;
    std::vector<uint8_t> buf(static_cast<size_t>(w) * h * 4, 255);
    uint32_t tick = 0;

    while (!stop_requested_.load()) {
        if (!playing_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                size_t idx = (static_cast<size_t>(y) * w + x) * 4;
                buf[idx + 0] = static_cast<uint8_t>((x + tick * 3) & 0xFF);
                buf[idx + 1] = static_cast<uint8_t>((y + tick * 2) & 0xFF);
                buf[idx + 2] = static_cast<uint8_t>(((x ^ y) + tick * 5) & 0xFF);
                buf[idx + 3] = 255;
            }
        }
        {
            std::lock_guard<std::mutex> lock(frame_mutex_);
            frame_rgba_ = buf;
            frame_w_ = w;
            frame_h_ = h;
            frame_dirty_ = true;
        }
        ++tick;
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
}

} // namespace btvos::media
