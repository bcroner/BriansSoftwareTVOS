// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/net/HttpClient.hpp"
#include "TvosNetBridge.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace btvos::net {
namespace {

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The value of a header, or "". `head` is lower-cased and starts with the status line.
std::string Header(const std::string& head, const std::string& name) {
    const size_t at = head.find("\r\n" + name + ":");
    if (at == std::string::npos) return "";
    size_t from = at + name.size() + 3;
    size_t to = head.find("\r\n", from);
    if (to == std::string::npos) to = head.size();
    while (from < to && head[from] == ' ') ++from;
    while (to > from && head[to - 1] == ' ') --to;
    return head.substr(from, to - from);
}

bool Dechunk(const std::string& in, std::string& out) {
    size_t at = 0;
    while (true) {
        const size_t eol = in.find("\r\n", at);
        if (eol == std::string::npos) return false;
        char* stop = nullptr;
        const std::string line = in.substr(at, eol - at);
        const unsigned long long n = std::strtoull(line.c_str(), &stop, 16);
        if (stop == line.c_str()) return false;
        at = eol + 2;
        if (n == 0) return true;
        if (n > in.size() - at) return false;
        out.append(in, at, static_cast<size_t>(n));
        at += static_cast<size_t>(n) + 2;
        if (at > in.size()) return false;
    }
}

HttpResponse Problem(std::string why) {
    HttpResponse r;
    r.error = std::move(why);
    return r;
}

struct Socket {
    int fd{-1};
    ~Socket() { if (fd >= 0) ::close(fd); }
};

} // namespace

bool ParseHttpUrl(const std::string& text, Url& out) {
    const std::string scheme = "http://";
    if (text.rfind(scheme, 0) != 0) return false;
    if (std::any_of(text.begin(), text.end(), [](unsigned char c) { return c <= 0x20 || c == 0x7F; })) return false;
    const size_t slash = text.find('/', scheme.size());
    const std::string where = text.substr(scheme.size(), slash == std::string::npos ? slash : slash - scheme.size());
    out = Url{};
    if (slash != std::string::npos) out.path = text.substr(slash);
    const size_t colon = where.rfind(':');
    out.host = where.substr(0, colon);
    if (colon != std::string::npos) {
        char* stop = nullptr;
        const std::string digits = where.substr(colon + 1);
        const long port = std::strtol(digits.c_str(), &stop, 10);
        if (digits.empty() || *stop || port < 1 || port > 65535) return false;
        out.port = static_cast<uint16_t>(port);
    }
    return !out.host.empty() && out.host.find('@') == std::string::npos;
}

HttpResponse ParseHttpResponse(const std::string& raw) {
    const size_t end = raw.find("\r\n\r\n");
    if (raw.rfind("HTTP/1.", 0) != 0 || end == std::string::npos || raw.size() < 12) return Problem("NOT A WEB SERVER");
    const std::string head = Lower(raw.substr(0, end));
    HttpResponse r;
    const int status = std::atoi(raw.c_str() + 9);
    std::string body = raw.substr(end + 4);
    if (Header(head, "transfer-encoding").find("chunked") != std::string::npos) {
        if (!Dechunk(body, r.body)) return Problem("ANSWER CUT SHORT");
    } else {
        const std::string length = Header(head, "content-length");
        if (!length.empty()) {
            const unsigned long long n = std::strtoull(length.c_str(), nullptr, 10);
            if (body.size() < n) return Problem("ANSWER CUT SHORT");
            body.resize(static_cast<size_t>(n));
        }
        r.body = std::move(body);
    }
    r.status = status;
    if (!r.Ok()) r.error = "HTTP " + std::to_string(status);
    return r;
}

HttpResponse HttpGet(const std::string& url, int timeout_ms, size_t max_bytes, const std::atomic<bool>* cancel) {
    using SteadyClock = std::chrono::steady_clock;
    Url u;
    if (!ParseHttpUrl(url, u)) return Problem("BAD ADDRESS");
    const auto deadline = SteadyClock::now() + std::chrono::milliseconds(timeout_ms);
    // Waits for the socket in short steps, so that closing the shell never hangs on a slow server.
    auto wait = [&](int fd, short events) {
        while (!(cancel && cancel->load())) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - SteadyClock::now()).count();
            if (left <= 0) return false;
            pollfd p{fd, events, 0};
            const int rc = ::poll(&p, 1, static_cast<int>(std::min<long long>(left, 100)));
            if (rc > 0) return true;
            if (rc < 0 && errno != EINTR) return false;
        }
        return false;
    };

    char ip[INET_ADDRSTRLEN]{};
    if (!net_nslookup(u.host.c_str(), ip, sizeof(ip))) return Problem("UNKNOWN HOST");

    if (net_bridge_is_raw()) {
        std::string body(std::min<size_t>(max_bytes, 1u << 20), '\0');
        if (u.port != 80) return Problem("RAW MODE: PORT 80 ONLY");
        const int n = net_http_get_raw(u.host.c_str(), u.path.c_str(), body.data(), static_cast<int>(body.size()));
        if (n < 0) return Problem("OFFLINE");
        body.resize(static_cast<size_t>(n));
        return ParseHttpResponse(body);
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(u.port);
    ::inet_pton(AF_INET, ip, &addr.sin_addr);
    Socket s;
    s.fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s.fd < 0) return Problem("NO SOCKET");
    ::fcntl(s.fd, F_SETFD, FD_CLOEXEC);
    ::fcntl(s.fd, F_SETFL, O_NONBLOCK);
#ifdef SO_NOSIGPIPE
    int on = 1;
    ::setsockopt(s.fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
    if (::connect(s.fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        int err = errno;
        if (err == EINPROGRESS) {
            if (!wait(s.fd, POLLOUT)) return Problem("NO ANSWER");
            socklen_t len = sizeof(err);
            ::getsockopt(s.fd, SOL_SOCKET, SO_ERROR, &err, &len);
        }
        if (err != 0) return Problem("OFFLINE");
    }

    const std::string host = u.port == 80 ? u.host : u.host + ":" + std::to_string(u.port);
    const std::string req = "GET " + u.path + " HTTP/1.1\r\nHost: " + host +
        "\r\nUser-Agent: BriansSoftwareTVOS/" BTVOS_VERSION "\r\nAccept: */*\r\nConnection: close\r\n\r\n";
    for (size_t sent = 0; sent < req.size();) {
        if (!wait(s.fd, POLLOUT)) return Problem("NO ANSWER");
        const ssize_t n = ::send(s.fd, req.data() + sent, req.size() - sent, MSG_NOSIGNAL);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (n <= 0) return Problem("CONNECTION LOST");
        sent += static_cast<size_t>(n);
    }

    std::string raw;
    char buf[16384];
    while (true) {
        if (!wait(s.fd, POLLIN)) return Problem("NO ANSWER");
        const ssize_t n = ::recv(s.fd, buf, sizeof(buf), 0);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (n < 0) return Problem("CONNECTION LOST");
        if (n == 0) break;
        raw.append(buf, static_cast<size_t>(n));
        if (raw.size() > max_bytes) return Problem("ANSWER TOO LARGE");
    }
    return ParseHttpResponse(raw);
}

} // namespace btvos::net
