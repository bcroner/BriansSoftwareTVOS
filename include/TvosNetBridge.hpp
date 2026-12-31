// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the shell meets the network. Normally that is the operating system's own stack. On Linux, setting
// BTVOS_RAW_NIC=<interface> uses BriansSoftwareNet instead, over raw Ethernet frames on that interface.
#pragma once
#include <cstddef>

namespace btvos {

// Call once, before any other thread starts. False if raw mode was asked for and could not start;
// the system's stack is then used.
bool net_bridge_init();
void net_bridge_shutdown();
bool net_bridge_is_raw();
// "SYSTEM STACK", or the interface and address that BriansSoftwareNet holds.
const char* net_bridge_describe();

// IPv4 address of a name (or of an address, unchanged) as text. out_size should be at least 16.
bool net_nslookup(const char* hostname, char* out_ip, size_t out_size);
// Raw mode only. The whole response, headers included, or a negative number.
int net_http_get_raw(const char* host, const char* path, char* out, int max_out);

} // namespace btvos
