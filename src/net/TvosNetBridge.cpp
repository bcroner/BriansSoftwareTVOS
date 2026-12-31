// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TvosNetBridge.hpp"
#include "bs_net.h"
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <netdb.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

#ifdef __linux__
#include <fcntl.h>
#include <linux/if_packet.h>
#include <net/ethernet.h>
#include <net/if.h>
#include <sys/ioctl.h>
#endif

namespace {

std::mutex g_raw_mutex; // BriansSoftwareNet has one set of buffers
int g_nic = -1;
uint8_t g_mac[6]{};
std::string g_describe = "SYSTEM STACK";

int nic_send(const void* frame, uint32_t len) {
    uint8_t out[1600]{};
    if (len > sizeof(out)) return -1;
    std::memcpy(out, frame, len);
    // 60 bytes is Ethernet's shortest frame.
    return ::send(g_nic, out, len < 60 ? 60 : len, 0) > 0 ? static_cast<int>(len) : -1;
}

// The library keeps asking until a frame arrives or its own time limit passes, so an empty call rests for up to a
// millisecond rather than spinning.
int nic_recv(void* out, uint32_t max_len) {
    ssize_t n = ::recv(g_nic, out, max_len, MSG_DONTWAIT);
    if (n <= 0) {
        pollfd p{g_nic, POLLIN, 0};
        if (::poll(&p, 1, 1) > 0) n = ::recv(g_nic, out, max_len, MSG_DONTWAIT);
    }
    return n > 0 ? static_cast<int>(n) : 0;
}

uint32_t now_ms() {
    using namespace std::chrono;
    return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void nic_mac(uint8_t mac[6]) { std::memcpy(mac, g_mac, 6); }
void nic_log(const char* msg) { std::fputs(msg, stdout); }

bool open_nic(const char* name) {
#ifdef __linux__
    const int fd = ::socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, htons(ETH_P_ALL));
    if (fd < 0) return false;
    ifreq ifr{};
    std::snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", name);
    sockaddr_ll at{};
    at.sll_family = AF_PACKET;
    at.sll_protocol = htons(ETH_P_ALL);
    at.sll_ifindex = static_cast<int>(::if_nametoindex(name));
    if (at.sll_ifindex == 0 || ::ioctl(fd, SIOCGIFHWADDR, &ifr) < 0 ||
        ::bind(fd, reinterpret_cast<sockaddr*>(&at), sizeof(at)) < 0) {
        ::close(fd);
        return false;
    }
    int on = 1;
    ::setsockopt(fd, SOL_PACKET, PACKET_IGNORE_OUTGOING, &on, sizeof(on));
    std::memcpy(g_mac, ifr.ifr_hwaddr.sa_data, 6);
    g_nic = fd;
    return true;
#else
    (void)name;
    errno = ENOTSUP;
    return false;
#endif
}

} // namespace

namespace btvos {

bool net_bridge_init() {
    const char* name = std::getenv("BTVOS_RAW_NIC");
    if (!name || !*name || g_nic >= 0) return true;
    if (!open_nic(name)) {
        std::fprintf(stderr, "[NetBridge] Cannot open %s: %s. Using the system stack.\n", name, std::strerror(errno));
        return false;
    }
    std::lock_guard<std::mutex> lock(g_raw_mutex);
    const bs_net_nic_ops_t ops{nic_send, nic_recv, nic_mac, nic_log, now_ms};
    bs_net_init(&ops);
    if (!bs_net_get_config()->dhcp_bound) {
        std::fprintf(stderr, "[NetBridge] No DHCP answer on %s. Using the system stack.\n", name);
        ::close(g_nic);
        g_nic = -1;
        return false;
    }
    char ip[16]{};
    bs_net_format_ip(bs_net_get_config()->local_ip, ip);
    g_describe = std::string("BRIANSSOFTWARENET ") + name + " " + ip;
    return true;
}

void net_bridge_shutdown() {
    std::lock_guard<std::mutex> lock(g_raw_mutex);
    if (g_nic >= 0) ::close(g_nic);
    g_nic = -1;
    g_describe = "SYSTEM STACK";
}

bool net_bridge_is_raw() { return g_nic >= 0; }
const char* net_bridge_describe() { return g_describe.c_str(); }

bool net_nslookup(const char* hostname, char* out_ip, size_t out_size) {
    in_addr literal{};
    if (::inet_pton(AF_INET, hostname, &literal) == 1) {
        return ::inet_ntop(AF_INET, &literal, out_ip, static_cast<socklen_t>(out_size)) != nullptr;
    }
    if (net_bridge_is_raw()) {
        std::lock_guard<std::mutex> lock(g_raw_mutex);
        uint32_t ip = 0;
        if (out_size < 16 || std::strlen(hostname) > 253 || bs_net_dns_lookup(hostname, &ip) != 0) return false;
        bs_net_format_ip(ip, out_ip);
        return true;
    }
    addrinfo hints{}, *found = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (::getaddrinfo(hostname, nullptr, &hints, &found) != 0 || !found) return false;
    const auto* sin = reinterpret_cast<const sockaddr_in*>(found->ai_addr);
    const bool ok = ::inet_ntop(AF_INET, &sin->sin_addr, out_ip, static_cast<socklen_t>(out_size)) != nullptr;
    ::freeaddrinfo(found);
    return ok;
}

int net_http_get_raw(const char* host, const char* path, char* out, int max_out) {
    if (!net_bridge_is_raw()) return -1;
    std::lock_guard<std::mutex> lock(g_raw_mutex);
    return bs_net_http_get(host, path, out, max_out);
}

} // namespace btvos
