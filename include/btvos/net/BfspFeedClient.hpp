// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace btvos::net {

struct BfspFeedPost {
    std::string post_id;
    std::string author_pubkey;
    std::string content;
    std::string reply_to_id;
    bool verified{true};
};

class BfspFeedClient {
public:
    BfspFeedClient(std::string host = "127.0.0.1", uint16_t port = 8080);
    ~BfspFeedClient();

    void RefreshAsync();
    std::vector<BfspFeedPost> GetPosts() const;
    std::string StatusLabel() const;

private:
    void FetchWorker();

    std::string host_;
    uint16_t port_;
    std::atomic<bool> in_flight_{false};
    mutable std::mutex mutex_;
    std::vector<BfspFeedPost> posts_;
    std::string status_{"IDLE"};
    std::thread worker_;
};

} // namespace btvos::net
