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
#include <random>
#include <netdb.h>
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

// Two things BriansSoftwareNet's TCP leaves out are done here, on the way past:
//  - It sends every request from port 49152, and a server refuses a port it has just finished with. Each request
//    goes out from a port of its own instead.
//  - It takes segments as they come. One that is repeated or out of turn is held back; the server sends it again.
constexpr uint16_t kLibraryPort = 49152;
uint16_t g_port = kLibraryPort;
uint32_t g_expected = 0; // sequence number of the next byte from the server

uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }
uint32_t get32(const uint8_t* p) { return static_cast<uint32_t>(get16(p)) << 16 | get16(p + 2); }
void put16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v >> 8);
    p[1] = static_cast<uint8_t>(v);
}

// The TCP header, or null when the frame is not whole IPv4 TCP with the plain headers the library reads.
uint8_t* tcp_of(uint8_t* frame, size_t len) {
    return len >= 54 && get16(frame + 12) == 0x0800 && frame[14] == 0x45 && frame[23] == 6 &&
           len >= 14u + get16(frame + 16) ? frame + 34 : nullptr;
}

void readdress(uint8_t* tcp) {
    // One's-complement update of the checksum for the changed port.
    uint32_t sum = static_cast<uint16_t>(~get16(tcp + 16)) + static_cast<uint32_t>(static_cast<uint16_t>(~get16(tcp))) + g_port;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    put16(tcp, g_port);
    put16(tcp + 16, static_cast<uint16_t>(~sum));
}

// Whether the library should see this frame.
bool admit(uint8_t* frame, size_t len) {
    uint8_t* tcp = tcp_of(frame, len);
    if (!tcp) return true;
    if (get16(tcp + 2) != g_port) return false;
    const uint32_t seq = get32(tcp + 4);
    const int payload = get16(frame + 16) - 20 - (tcp[12] >> 4) * 4;
    if (payload < 0) return false;
    const bool syn = tcp[13] & 0x02;
    if (syn) g_expected = seq + 1;
    else if ((payload > 0 || (tcp[13] & 0x01)) && seq != g_expected) return false;
    else g_expected += static_cast<uint32_t>(payload);
    put16(tcp + 2, kLibraryPort);
    return true;
}

int nic_send(const void* frame, uint32_t len) {
    uint8_t out[1600]{};
    if (len > sizeof(out)) return -1;
    std::memcpy(out, frame, len);
    if (uint8_t* tcp = tcp_of(out, len); tcp && get16(tcp) == kLibraryPort) readdress(tcp);
    // 60 bytes is Ethernet's shortest frame.
    return ::send(g_nic, out, len < 60 ? 60 : len, 0) > 0 ? static_cast<int>(len) : -1;
}

// BriansSoftwareNet waits by counting calls: 400 thousand for ARP, 800 thousand for DHCP, 30 to 40 million for DNS
// and HTTP. A computer gets through the short counts in a tenth of a second, before a router has answered, so
// each empty call takes at least this long.
std::chrono::nanoseconds g_empty_call{0};

int nic_recv(void* out, uint32_t max_len) {
    const auto until = std::chrono::steady_clock::now() + g_empty_call;
    do {
        const ssize_t n = ::recv(g_nic, out, max_len, MSG_DONTWAIT);
        if (n > 0 && admit(static_cast<uint8_t*>(out), static_cast<size_t>(n))) return static_cast<int>(n);
    } while (std::chrono::steady_clock::now() < until);
    return 0;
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
    const bs_net_nic_ops_t ops{nic_send, nic_recv, nic_mac, nic_log};
    g_empty_call = std::chrono::microseconds(5); // four seconds for DHCP
    for (int attempt = 0; attempt < 3 && !bs_net_get_config()->dhcp_bound; ++attempt) bs_net_init(&ops);
    g_empty_call = std::chrono::nanoseconds(300); // about ten seconds for DNS and HTTP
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
    // The library builds its request in a 512-byte buffer without checking.
    if (!net_bridge_is_raw() || std::strlen(host) + std::strlen(path) > 400) return -1;
    std::lock_guard<std::mutex> lock(g_raw_mutex);
    static std::minstd_rand random{std::random_device{}()};
    g_port = static_cast<uint16_t>(49153 + random() % 16000);
    return bs_net_http_get(host, path, out, max_out);
}

} // namespace btvos
