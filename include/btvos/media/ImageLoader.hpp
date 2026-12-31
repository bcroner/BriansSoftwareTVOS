// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace btvos::media {

struct Image {
    std::vector<uint8_t> rgba;
    int width{0};
    int height{0};
};

// JPEG, PNG or WebP, scaled down to max_width. Empty when it cannot be read.
std::optional<Image> DecodeImage(const std::string& bytes, int max_width);

// Fetches posters and cover art in the background.
class ImageLoader {
public:
    ImageLoader() = default;
    ~ImageLoader();
    // Asks for the picture if nobody has yet. Hands it over once, when it has arrived.
    std::optional<Image> Take(const std::string& url);

private:
    void Loop();

    std::atomic<bool> stop_{false};
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::string> wanted_;
    std::set<std::string> known_; // waiting, being fetched, or failed
    std::map<std::string, Image> ready_;
    std::thread thread_;
};

} // namespace btvos::media
