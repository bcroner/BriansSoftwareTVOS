// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace btvos::net {

struct ServiceUrls {
    std::string flix{"http://127.0.0.1:8400"};
    std::string music{"http://127.0.0.1:8080"};
    std::string bfsp{"http://127.0.0.1:8080"};
};

// Something a server offers to play.
struct MediaItem {
    std::string id;
    std::string title;
    std::string detail;      // one line: the logline, or the artist
    std::string stream_url;  // empty while it is still being made
    std::string image_url;
    std::string note;        // why it cannot be played yet
    double seconds{0.0};
};

struct BfspFeedPost {
    enum class Signature { Valid, Invalid, NotChecked };
    std::string post_id;
    std::string author_pubkey;
    std::string content;
    std::string reply_to_id;
    Signature signature{Signature::NotChecked};
};

struct CatalogSnapshot {
    std::vector<MediaItem> films;
    std::vector<MediaItem> tracks;
    std::vector<BfspFeedPost> posts;
    std::string flix_status{"CONNECTING"};
    std::string music_status{"CONNECTING"};
    std::string bfsp_status{"CONNECTING"};
    unsigned version{0}; // goes up when anything above changes
};

// Readers for each server's reply. False when the text is not that server's.
bool ParseFlixShelf(const std::string& json, const std::string& base, std::vector<MediaItem>& out);
bool ParseMusicTracks(const std::string& json, const std::string& base, std::vector<MediaItem>& out);
bool ParseBfspFeed(const std::string& json, std::vector<BfspFeedPost>& out);
// BriansFreeSpeechPlace signs "author\nreply_to\ncontent" with Ed25519.
BfspFeedPost::Signature VerifyBfspSignature(const std::string& pubkey_hex, const std::string& reply_to,
                                            const std::string& content, const std::string& signature_hex);

// Asks the three servers what they have, now and then, on its own thread.
class Catalog {
public:
    ~Catalog() { Stop(); }
    void Start(ServiceUrls urls);
    void Stop();
    void RefreshNow();
    unsigned Version() const { return version_.load(); }
    CatalogSnapshot Snapshot() const;
    const ServiceUrls& Urls() const { return urls_; }

private:
    void Loop();

    ServiceUrls urls_;
    std::atomic<bool> stop_{false};
    std::atomic<unsigned> version_{0};
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    bool refresh_wanted_{false};
    CatalogSnapshot latest_;
    std::thread thread_;
};

} // namespace btvos::net
