// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/net/Catalog.hpp"
#include "btvos/core/Json.hpp"
#include "btvos/net/HttpClient.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>

#ifdef BTVOS_HAS_OPENSSL
#include <openssl/evp.h>
#endif

namespace btvos::net {
namespace {

constexpr auto kRefreshEvery = std::chrono::seconds(20);

// Server paths are joined to the server's own address, never followed elsewhere.
std::string Join(const std::string& base, const std::string& path) {
    return path.empty() || path[0] != '/' || path.rfind("//", 0) == 0 ? "" : base + path;
}

bool SafeId(const std::string& id) {
    return !id.empty() && std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_';
    });
}

bool SameItem(const MediaItem& a, const MediaItem& b) {
    return a.id == b.id && a.title == b.title && a.detail == b.detail && a.stream_url == b.stream_url &&
           a.image_url == b.image_url && a.note == b.note;
}
bool SamePost(const BfspFeedPost& a, const BfspFeedPost& b) {
    return a.post_id == b.post_id && a.content == b.content && a.signature == b.signature;
}

// Fetches one list. When a server drops out, what it last offered stays on screen until it is back.
template <class T, class Parse, class Same>
bool Refresh(const std::string& url, const std::atomic<bool>& stop, Parse parse, Same same,
             std::vector<T>& list, std::string& status, const char* noun) {
    std::vector<T> fresh;
    std::string now;
    const HttpResponse r = HttpGet(url, 4000, 8u << 20, &stop);
    bool replaced = false;
    if (!r.Ok()) now = r.status == 0 || r.status >= 500 ? r.error : "ANOTHER APP IS ON THIS PORT";
    else if (!parse(r.body, fresh)) now = "ANOTHER APP IS ON THIS PORT";
    else {
        now = "ONLINE  " + std::to_string(fresh.size()) + " " + noun + (fresh.size() == 1 ? "" : "S");
        replaced = !std::equal(fresh.begin(), fresh.end(), list.begin(), list.end(), same);
    }
    const bool changed = replaced || now != status;
    if (replaced) list = std::move(fresh);
    status = std::move(now);
    return changed;
}

#ifdef BTVOS_HAS_OPENSSL
bool FromHex(const std::string& hex, uint8_t* out, size_t len) {
    if (hex.size() != len * 2) return false;
    auto nibble = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    };
    for (size_t i = 0; i < len; ++i) {
        const int hi = nibble(hex[i * 2]), lo = nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<uint8_t>(hi << 4 | lo);
    }
    return true;
}
#endif

} // namespace

BfspFeedPost::Signature VerifyBfspSignature(const std::string& pubkey_hex, const std::string& reply_to,
                                            const std::string& content, const std::string& signature_hex) {
#ifdef BTVOS_HAS_OPENSSL
    uint8_t key[32], sig[64];
    if (!FromHex(pubkey_hex, key, sizeof(key)) || !FromHex(signature_hex, sig, sizeof(sig))) return BfspFeedPost::Signature::Invalid;
    const std::string message = pubkey_hex + "\n" + reply_to + "\n" + content;
    EVP_PKEY* pkey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, key, sizeof(key));
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    const bool ok = pkey && ctx && EVP_DigestVerifyInit(ctx, nullptr, nullptr, nullptr, pkey) == 1 &&
                    EVP_DigestVerify(ctx, sig, sizeof(sig), reinterpret_cast<const uint8_t*>(message.data()), message.size()) == 1;
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(pkey);
    return ok ? BfspFeedPost::Signature::Valid : BfspFeedPost::Signature::Invalid;
#else
    (void)pubkey_hex; (void)reply_to; (void)content; (void)signature_hex;
    return BfspFeedPost::Signature::NotChecked;
#endif
}

bool ParseFlixShelf(const std::string& json, const std::string& base, std::vector<MediaItem>& out) {
    const auto doc = core::Json::Parse(json);
    if (!doc || !(*doc)["titles"].IsArray()) return false;
    for (const auto& t : (*doc)["titles"].Items()) {
        // Interactive films and games need BriansFlix's own web player.
        if (t["kind"].Str() != "film" || !SafeId(t["id"].Str())) continue;
        MediaItem item;
        item.id = t["id"].Str();
        item.title = t["name"].Str();
        item.detail = t["logline"].Str();
        item.seconds = t["seconds"].Num();
        item.image_url = Join(base, t["poster"].Str());
        if (t["status"].Str() == "ready") {
            item.stream_url = base + "/media/" + item.id + "/hls/master.m3u8";
        } else {
            item.note = (t["status"].Str() == "failed" ? "COULD NOT BE MADE: " : "BEING MADE: ") + t["note"].Str();
        }
        out.push_back(std::move(item));
    }
    return true;
}

bool ParseMusicTracks(const std::string& json, const std::string& base, std::vector<MediaItem>& out) {
    const auto doc = core::Json::Parse(json);
    if (!doc || !(*doc)["tracks"].IsArray()) return false;
    for (const auto& t : (*doc)["tracks"].Items()) {
        MediaItem item;
        const auto& id = t["id"];
        item.id = id.Str().empty() ? std::to_string(static_cast<long long>(id.Num())) : id.Str();
        item.title = t["title"].Str();
        item.detail = t["user"]["name"].Str().empty() ? t["user"]["handle"].Str() : t["user"]["name"].Str();
        item.stream_url = Join(base, t["stream"].Str());
        item.image_url = Join(base, t["art"].Str());
        item.seconds = t["duration"].Num() / 1000.0;
        if (item.stream_url.empty()) continue;
        out.push_back(std::move(item));
    }
    return true;
}

bool ParseBfspFeed(const std::string& json, std::vector<BfspFeedPost>& out) {
    const auto doc = core::Json::Parse(json);
    if (!doc || !(*doc)["posts"].IsArray()) return false;
    for (const auto& p : (*doc)["posts"].Items()) {
        BfspFeedPost post;
        post.post_id = p["post_id"].Str();
        post.author_pubkey = p["author_pubkey"].Str();
        post.reply_to_id = p["reply_to_id"].Str();
        post.content = p["content"].Str();
        if (post.post_id.empty() || post.content.empty()) continue;
        post.signature = VerifyBfspSignature(post.author_pubkey, post.reply_to_id, post.content, p["signature"].Str());
        out.push_back(std::move(post));
    }
    return true;
}

void Catalog::Start(ServiceUrls urls) {
    Stop();
    for (std::string* u : {&urls.flix, &urls.music, &urls.bfsp}) {
        while (!u->empty() && u->back() == '/') u->pop_back();
    }
    urls_ = std::move(urls);
    stop_.store(false);
    thread_ = std::thread(&Catalog::Loop, this);
}

void Catalog::Stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_.store(true);
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void Catalog::RefreshNow() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        refresh_wanted_ = true;
    }
    wake_.notify_all();
}

CatalogSnapshot Catalog::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return latest_;
}

void Catalog::Loop() {
    CatalogSnapshot work;
    auto publish = [&] {
        std::lock_guard<std::mutex> lock(mutex_);
        work.version = version_.load() + 1;
        latest_ = work;
        version_.store(work.version);
    };
    while (!stop_.load()) {
        // Shown as each arrives, so one slow server does not hold up the others.
        if (Refresh(urls_.flix + "/api/shelf?viewer=0", stop_,
                    [&](const std::string& b, auto& v) { return ParseFlixShelf(b, urls_.flix, v); }, SameItem,
                    work.films, work.flix_status, "FILM")) publish();
        if (stop_.load()) break;
        if (Refresh(urls_.music + "/api/tracks", stop_,
                    [&](const std::string& b, auto& v) { return ParseMusicTracks(b, urls_.music, v); }, SameItem,
                    work.tracks, work.music_status, "TRACK")) publish();
        if (stop_.load()) break;
        if (Refresh(urls_.bfsp + "/api/feed", stop_, ParseBfspFeed, SamePost, work.posts, work.bfsp_status, "POST")) publish();

        std::unique_lock<std::mutex> lock(mutex_);
        wake_.wait_for(lock, kRefreshEvery, [&] { return stop_.load() || refresh_wanted_; });
        refresh_wanted_ = false;
    }
}

} // namespace btvos::net
