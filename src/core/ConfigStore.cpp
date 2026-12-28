// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/core/ConfigStore.hpp"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace btvos::core {

std::string ConfigStore::ConfigPath() {
    const char* home = std::getenv("HOME");
    std::filesystem::path dir = home ? std::filesystem::path(home) / ".config" / "btvos"
                                     : std::filesystem::path("/tmp/btvos");
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return (dir / "settings.conf").string();
}

TvSettings ConfigStore::Load() {
    TvSettings cfg{};
    std::ifstream in(ConfigPath());
    if (!in.is_open()) return cfg;

    std::string line;
    while (std::getline(in, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);
        try {
            if (key == "resolution_idx") cfg.resolution_idx = static_cast<size_t>(std::stoul(val)) % 3;
            else if (key == "audio_output_idx") cfg.audio_output_idx = static_cast<size_t>(std::stoul(val)) % 3;
            else if (key == "surround_host_idx") cfg.surround_host_idx = static_cast<size_t>(std::stoul(val)) % 3;
            else if (key == "aerial_timeout_idx") cfg.aerial_timeout_idx = static_cast<size_t>(std::stoul(val)) % 4;
            else if (key == "udp_port") cfg.udp_port = static_cast<uint16_t>(std::stoul(val));
            else if (key == "volume") cfg.volume = std::clamp(std::stof(val), 0.0f, 1.0f);
        } catch (...) {
        }
    }
    std::cout << "[ConfigStore] Loaded settings from " << ConfigPath() << "\n";
    return cfg;
}

bool ConfigStore::Save(const TvSettings& cfg) {
    std::ofstream out(ConfigPath(), std::ios::trunc);
    if (!out.is_open()) return false;
    out << "resolution_idx=" << cfg.resolution_idx << "\n";
    out << "audio_output_idx=" << cfg.audio_output_idx << "\n";
    out << "surround_host_idx=" << cfg.surround_host_idx << "\n";
    out << "aerial_timeout_idx=" << cfg.aerial_timeout_idx << "\n";
    out << "udp_port=" << cfg.udp_port << "\n";
    out << "volume=" << cfg.volume << "\n";
    return true;
}

} // namespace btvos::core
