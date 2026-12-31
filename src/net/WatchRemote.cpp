// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/net/WatchRemote.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace btvos::net {

bool WatchRemote::Start(uint16_t port) {
    Stop();
    problem_.clear();
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_addr.s_addr = htonl(INADDR_ANY);
    at.sin_port = htons(port);
    socklen_t len = sizeof(at);
    if (fd < 0 || ::bind(fd, reinterpret_cast<sockaddr*>(&at), len) != 0) {
        problem_ = std::strerror(errno);
        if (fd >= 0) ::close(fd);
        return false;
    }
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    ::fcntl(fd, F_SETFL, O_NONBLOCK);
    ::getsockname(fd, reinterpret_cast<sockaddr*>(&at), &len);
    port_ = ntohs(at.sin_port);
    fd_ = fd;
    return true;
}

void WatchRemote::Stop() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
    watches_.clear();
}

bool WatchRemote::IsLocal(uint32_t ip) {
    return (ip >> 24) == 127 || (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8 || (ip >> 16) == 0xA9FE;
}

bool WatchRemote::Parse(const std::string& d, uint32_t& number, core::InputAction& action) {
    using A = core::InputAction;
    static constexpr struct { const char* name; A action; } kKeys[] = {
        {"HELLO", A::None}, {"UP", A::NavUp}, {"DOWN", A::NavDown}, {"LEFT", A::NavLeft}, {"RIGHT", A::NavRight},
        {"SELECT", A::Select}, {"BACK", A::Back}, {"PLAY", A::PlayPause}, {"VOLUP", A::VolumeUp}, {"VOLDOWN", A::VolumeDown},
        {"MENU", A::ToggleControlCenter}};
    if (d.size() > 40 || d.compare(0, 7, "REMOTE|") != 0) return false;
    uint64_t n = 0;
    size_t i = 7;
    for (; i < d.size() && d[i] >= '0' && d[i] <= '9' && i < 17; ++i) n = n * 10 + static_cast<uint64_t>(d[i] - '0');
    if (i == 7 || i >= d.size() || d[i] != '|' || n == 0 || n > 0xFFFFFFFFu) return false;
    for (const auto& k : kKeys) {
        if (d.compare(i + 1, std::string::npos, k.name) != 0) continue;
        number = static_cast<uint32_t>(n);
        action = k.action;
        return true;
    }
    return false;
}

std::string WatchRemote::Format(uint32_t number, const std::string& state, int volume, const std::string& title) {
    std::string t = title;
    std::replace_if(t.begin(), t.end(), [](unsigned char c) { return c < 0x20 || c == '|'; }, ' ');
    if (t.size() > 60) {
        size_t n = 60;
        while (n > 0 && (static_cast<unsigned char>(t[n]) & 0xC0) == 0x80) --n; // whole UTF-8 characters only
        t.resize(n);
    }
    return "TV|" + std::to_string(number) + "|" + state + "|" + std::to_string(std::clamp(volume, 0, 100)) + "|" + t;
}

std::optional<WatchRemote::Press> WatchRemote::Next() {
    for (int tries = 0; fd_ >= 0 && tries < 32; ++tries) {
        char buf[64];
        Press p;
        socklen_t len = sizeof(p.from);
        const ssize_t n = ::recvfrom(fd_, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&p.from), &len);
        if (n < 0) return std::nullopt;
        const uint32_t ip = ntohl(p.from.sin_addr.s_addr);
        if (!IsLocal(ip) || !Parse(std::string(buf, static_cast<size_t>(n)), p.number, p.action)) continue;
        const auto it = std::find_if(watches_.begin(), watches_.end(), [&](const Watch& w) { return w.ip == ip && w.port == p.from.sin_port; });
        p.new_watch = it == watches_.end();
        if (!p.new_watch) {
            if (it->last == p.number) p.action = core::InputAction::None;
            watches_.erase(it);
        } else if (watches_.size() == 8) {
            watches_.erase(watches_.begin());
        }
        watches_.push_back({ip, p.from.sin_port, p.number});
        return p;
    }
    return std::nullopt;
}

void WatchRemote::Reply(const Press& to, const std::string& state, int volume, const std::string& title) {
    const std::string d = Format(to.number, state, volume, title);
    if (fd_ >= 0) (void)::sendto(fd_, d.data(), d.size(), 0, reinterpret_cast<const sockaddr*>(&to.from), sizeof(to.from));
}

} // namespace btvos::net
