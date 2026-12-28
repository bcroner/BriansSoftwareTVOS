// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace btvos::core {

struct TvSettings {
    size_t resolution_idx{0};
    size_t audio_output_idx{0};
    size_t surround_host_idx{0};
    size_t aerial_timeout_idx{1};
    uint16_t udp_port{9140};
    float volume{0.75f};
};

class ConfigStore {
public:
    static std::string ConfigPath();
    static TvSettings Load();
    static bool Save(const TvSettings& cfg);
};

} // namespace btvos::core
