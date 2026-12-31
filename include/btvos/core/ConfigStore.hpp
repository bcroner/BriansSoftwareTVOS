// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "btvos/net/Catalog.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace btvos::core {

inline constexpr size_t kDisplayModeCount = 3;
#ifdef BTVOS_DRM_BACKEND
inline constexpr size_t kDefaultDisplayMode = 0; // the television's own mode
#else
inline constexpr size_t kDefaultDisplayMode = 2; // a window
#endif

struct TvSettings {
    size_t display_mode{kDefaultDisplayMode};
    size_t audio_output_idx{0};
    size_t surround_host_idx{0};
    size_t aerial_timeout_idx{1};
    uint16_t udp_port{9140};
    float volume{0.75f};
    bool watch_remote{false}; // anyone on the network could use it, so it has to be asked for
    std::vector<std::string> surround_hosts{"127.0.0.1", "192.168.1.91", "239.255.9.14"};
    net::ServiceUrls services;
};

class ConfigStore {
public:
    static std::string ConfigDir();
    static std::string ConfigPath();
    static TvSettings Load();
    static bool Save(const TvSettings& cfg);
    static TvSettings Parse(const std::string& text);
    static std::string Format(const TvSettings& cfg);
};

} // namespace btvos::core
