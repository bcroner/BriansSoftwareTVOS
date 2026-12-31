// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace btvos::net {

struct Url {
    std::string host;
    uint16_t port{80};
    std::string path{"/"};
};
// Plain http only: these are servers in the home. (Media itself goes through FFmpeg, which speaks https.)
bool ParseHttpUrl(const std::string& text, Url& out);

struct HttpResponse {
    int status{0};       // 0 when there was no answer; see error
    std::string body;
    std::string error;   // short, for the screen
    bool Ok() const { return status >= 200 && status < 300; }
};

// Splits a complete raw response, undoing chunked transfer.
HttpResponse ParseHttpResponse(const std::string& raw);

HttpResponse HttpGet(const std::string& url, int timeout_ms = 4000, size_t max_bytes = 8u << 20,
                     const std::atomic<bool>* cancel = nullptr);

} // namespace btvos::net
