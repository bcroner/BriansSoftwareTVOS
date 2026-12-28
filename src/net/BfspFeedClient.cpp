// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/net/BfspFeedClient.hpp"
#include <arpa/inet.h>
#include <cstring>
#include <netinet/in.h>
#include <sstream>
#include <sys/socket.h>
#include <unistd.h>

namespace btvos::net {

namespace {

std::string unescape_json(const std::string& raw, std::size_t& pos) {
    std::string out;
    while (pos < raw.size()) {
        char c = raw[pos++];
        if (c == '\"') break;
        if (c == '\\' && pos < raw.size()) {
            char esc = raw[pos++];
            switch (esc) {
                case '\"': out.push_back('\"'); break;
                case '\\': out.push_back('\\'); break;
                case 'n': out.push_back(' '); break;
                case 'r': break;
                case 't': out.push_back(' '); break;
                default: out.push_back(esc); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string find_field(const std::string& obj, const std::string& key) {
    const std::string needle = "\"" + key + "\":\"";
    std::size_t pos = obj.find(needle);
    if (pos == std::string::npos) return "";
    pos += needle.size();
    return unescape_json(obj, pos);
}

std::vector<BfspFeedPost> parse_feed_json(const std::string& json) {
    std::vector<BfspFeedPost> result;
    std::size_t arr_pos = json.find("\"posts\":[");
    if (arr_pos == std::string::npos) return result;
    std::size_t cursor = arr_pos + 9;

    while (cursor < json.size()) {
        std::size_t obj_start = json.find('{', cursor);
        if (obj_start == std::string::npos) break;
        std::size_t obj_end = json.find('}', obj_start);
        if (obj_end == std::string::npos) break;

        std::string obj = json.substr(obj_start, obj_end - obj_start + 1);
        BfspFeedPost p;
        p.post_id = find_field(obj, "post_id");
        p.author_pubkey = find_field(obj, "author_pubkey");
        p.reply_to_id = find_field(obj, "reply_to_id");
        p.content = find_field(obj, "content");
        if (!p.post_id.empty() && !p.content.empty()) {
            result.push_back(std::move(p));
        }
        cursor = obj_end + 1;
    }
    return result;
}

} // namespace

BfspFeedClient::BfspFeedClient(std::string host, uint16_t port)
    : host_(std::move(host)), port_(port) {}

BfspFeedClient::~BfspFeedClient() {
    if (worker_.joinable()) {
        worker_.join();
    }
}

void BfspFeedClient::RefreshAsync() {
    if (in_flight_.exchange(true)) return;
    if (worker_.joinable()) {
        worker_.join();
    }
    worker_ = std::thread(&BfspFeedClient::FetchWorker, this);
}

std::vector<BfspFeedPost> BfspFeedClient::GetPosts() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return posts_;
}

std::string BfspFeedClient::StatusLabel() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

void BfspFeedClient::FetchWorker() {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        std::lock_guard<std::mutex> lock(mutex_);
        status_ = "SOCKET ERROR";
        in_flight_.store(false);
        return;
    }

    timeval tv{};
    tv.tv_sec = 1;
    tv.tv_usec = 500000;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port_);
    ::inet_pton(AF_INET, host_.c_str(), &addr.sin_addr);

    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        ::close(fd);
        std::lock_guard<std::mutex> lock(mutex_);
        status_ = "OFFLINE (START BFSP_NODE :8080)";
        in_flight_.store(false);
        return;
    }

    const std::string req =
        "GET /api/feed HTTP/1.1\r\nHost: 127.0.0.1:8080\r\nConnection: close\r\n\r\n";
    ::send(fd, req.data(), req.size(), 0);

    std::string response;
    char buf[4096];
    ssize_t n = 0;
    while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
        response.append(buf, static_cast<std::size_t>(n));
    }
    ::close(fd);

    const std::size_t body_pos = response.find("\r\n\r\n");
    if (body_pos != std::string::npos) {
        auto parsed = parse_feed_json(response.substr(body_pos + 4));
        std::lock_guard<std::mutex> lock(mutex_);
        posts_ = std::move(parsed);
        status_ = "LIVE (" + std::to_string(posts_.size()) + " VERIFIED POSTS)";
    } else {
        std::lock_guard<std::mutex> lock(mutex_);
        status_ = "INVALID RESPONSE";
    }
    in_flight_.store(false);
}

} // namespace btvos::net
