// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "btvos/core/InputRouter.hpp"
#include <cstdint>
#include <netinet/in.h>
#include <optional>
#include <string>
#include <vector>

namespace btvos::net {

inline constexpr uint16_t kWatchRemotePort = 5556;

// Lets a watch running BriansSoftwareWatchOS act as a remote. One UDP datagram each way:
//
//   watch   REMOTE|<number>|<key>      key: HELLO UP DOWN LEFT RIGHT SELECT BACK PLAY VOLUP VOLDOWN MENU
//   TV      TV|<number>|<state>|<volume 0-100>|<title>
//
// The watch repeats a press until it is answered. A number seen before is answered again but not acted on again.
// There is no password: whoever is on the local network can use it, so it is off until someone turns it on.
class WatchRemote {
public:
    struct Press {
        core::InputAction action{core::InputAction::None}; // None for HELLO and for repeats
        bool new_watch{false};                             // first word from this one
        sockaddr_in from{};
        uint32_t number{0};
    };

    WatchRemote() = default;
    ~WatchRemote() { Stop(); }
    WatchRemote(const WatchRemote&) = delete;
    WatchRemote& operator=(const WatchRemote&) = delete;

    bool Start(uint16_t port = kWatchRemotePort); // 0 picks a free port
    void Stop();
    bool Running() const { return fd_ >= 0; }
    uint16_t Port() const { return port_; }
    const std::string& Problem() const { return problem_; }

    // The next request, if one is waiting. Never blocks.
    std::optional<Press> Next();
    void Reply(const Press& to, const std::string& state, int volume_percent, const std::string& title);

    static bool Parse(const std::string& datagram, uint32_t& number, core::InputAction& action);
    static std::string Format(uint32_t number, const std::string& state, int volume_percent, const std::string& title);
    static bool IsLocal(uint32_t ip_host_order);

private:
    struct Watch {
        uint32_t ip{0};
        uint16_t port{0};
        uint32_t last{0};
    };
    int fd_{-1};
    uint16_t port_{0};
    std::string problem_;
    std::vector<Watch> watches_; // most recent last
};

} // namespace btvos::net
