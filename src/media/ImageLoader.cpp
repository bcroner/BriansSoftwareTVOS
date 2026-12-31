// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/media/ImageLoader.hpp"
#include "btvos/net/HttpClient.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef BTVOS_HAS_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}
#endif

namespace btvos::media {

std::optional<Image> DecodeImage(const std::string& bytes, int max_width) {
#ifdef BTVOS_HAS_FFMPEG
    AVCodecID id = AV_CODEC_ID_NONE;
    if (bytes.rfind("\xFF\xD8", 0) == 0) id = AV_CODEC_ID_MJPEG;
    else if (bytes.rfind("\x89PNG", 0) == 0) id = AV_CODEC_ID_PNG;
    else if (bytes.size() > 12 && bytes.compare(0, 4, "RIFF") == 0 && bytes.compare(8, 4, "WEBP") == 0) id = AV_CODEC_ID_WEBP;
    const AVCodec* codec = id == AV_CODEC_ID_NONE ? nullptr : avcodec_find_decoder(id);
    if (!codec) return std::nullopt;

    std::optional<Image> result;
    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    AVPacket* pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    if (ctx) ctx->max_pixels = 64LL << 20; // a poster is never larger; a hostile file may claim to be
    if (ctx && pkt && frame && av_new_packet(pkt, static_cast<int>(bytes.size())) == 0) {
        std::memcpy(pkt->data, bytes.data(), bytes.size());
        if (avcodec_open2(ctx, codec, nullptr) == 0 && avcodec_send_packet(ctx, pkt) == 0 &&
            avcodec_send_packet(ctx, nullptr) == 0 && avcodec_receive_frame(ctx, frame) == 0) {
            Image img;
            img.width = std::min(frame->width, max_width);
            img.height = std::max(1, static_cast<int>(std::lround(static_cast<double>(frame->height) * img.width / frame->width)));
            SwsContext* sws = sws_getContext(frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
                                             img.width, img.height, AV_PIX_FMT_RGBA, SWS_AREA, nullptr, nullptr, nullptr);
            if (sws) {
                img.rgba.resize(static_cast<size_t>(img.width) * img.height * 4);
                uint8_t* planes[1] = {img.rgba.data()};
                int strides[1] = {img.width * 4};
                if (sws_scale(sws, frame->data, frame->linesize, 0, frame->height, planes, strides) > 0) result = std::move(img);
                sws_freeContext(sws);
            }
        }
    }
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    return result;
#else
    (void)bytes; (void)max_width;
    return std::nullopt;
#endif
}

ImageLoader::~ImageLoader() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_.store(true);
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

std::optional<Image> ImageLoader::Take(const std::string& url) {
    if (url.empty()) return std::nullopt;
    std::lock_guard<std::mutex> lock(mutex_);
    if (auto it = ready_.find(url); it != ready_.end()) {
        std::optional<Image> out(std::move(it->second));
        ready_.erase(it);
        return out;
    }
    if (known_.insert(url).second) {
        wanted_.push_back(url);
        if (!thread_.joinable()) thread_ = std::thread(&ImageLoader::Loop, this);
        wake_.notify_all();
    }
    return std::nullopt;
}

void ImageLoader::Loop() {
    while (true) {
        std::string url;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [&] { return stop_.load() || !wanted_.empty(); });
            if (stop_.load()) return;
            url = std::move(wanted_.front());
            wanted_.pop_front();
        }
        const auto reply = net::HttpGet(url, 6000, 16u << 20, &stop_);
        auto image = reply.Ok() ? DecodeImage(reply.body, 640) : std::nullopt;
        std::lock_guard<std::mutex> lock(mutex_);
        if (image) {
            ready_[url] = std::move(*image);
            known_.erase(url); // may be asked for again after the screen lets go of it
        }
    }
}

} // namespace btvos::media
