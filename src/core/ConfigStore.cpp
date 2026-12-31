// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/core/ConfigStore.hpp"
#include "btvos/net/HttpClient.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace btvos::core {
namespace {

bool Number(const std::string& text, double lo, double hi, double& out) {
    char* stop = nullptr;
    const double v = std::strtod(text.c_str(), &stop);
    if (stop == text.c_str() || *stop || !std::isfinite(v) || v < lo || v > hi) return false;
    out = v;
    return true;
}

} // namespace

std::string ConfigStore::ConfigPath() {
    return ConfigDir() + "/settings.conf";
}

// A line that makes no sense is skipped and that setting keeps its default.
TvSettings ConfigStore::Parse(const std::string& text) {
    TvSettings cfg{};
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto eq = line.find('=');
        if (eq == std::string::npos || line[0] == '#') continue;
        const std::string key = line.substr(0, eq);
        const std::string val = line.substr(eq + 1);
        double n = 0.0;
        if (key == "display_mode" && Number(val, 0, kDisplayModeCount - 1, n)) cfg.display_mode = static_cast<size_t>(n);
        else if (key == "audio_output_idx" && Number(val, 0, 2, n)) cfg.audio_output_idx = static_cast<size_t>(n);
        else if (key == "surround_host_idx" && Number(val, 0, 99, n)) cfg.surround_host_idx = static_cast<size_t>(n);
        else if (key == "aerial_timeout_idx" && Number(val, 0, 3, n)) cfg.aerial_timeout_idx = static_cast<size_t>(n);
        else if (key == "udp_port" && Number(val, 1024, 65534, n)) cfg.udp_port = static_cast<uint16_t>(n);
        else if (key == "watch_remote" && Number(val, 0, 1, n)) cfg.watch_remote = n == 1;
        else if (key == "volume" && Number(val, 0, 1, n)) cfg.volume = static_cast<float>(n);
        else if (key == "surround_hosts") {
            std::vector<std::string> hosts;
            std::istringstream list(val);
            for (std::string h; std::getline(list, h, ',');) {
                in_addr ip{};
                if (::inet_pton(AF_INET, h.c_str(), &ip) == 1) hosts.push_back(h);
            }
            if (!hosts.empty()) cfg.surround_hosts = std::move(hosts);
        } else if (key == "flix_url" || key == "music_url" || key == "bfsp_url") {
            net::Url url;
            if (!net::ParseHttpUrl(val, url)) {
                std::cerr << "[ConfigStore] " << key << " must look like http://address:port\n";
                continue;
            }
            (key == "flix_url" ? cfg.services.flix : key == "music_url" ? cfg.services.music : cfg.services.bfsp) = val;
        }
    }
    if (cfg.surround_host_idx >= cfg.surround_hosts.size()) cfg.surround_host_idx = 0;
    return cfg;
}

std::string ConfigStore::Format(const TvSettings& cfg) {
    std::ostringstream out;
    out << "display_mode=" << cfg.display_mode << "\n"
        << "audio_output_idx=" << cfg.audio_output_idx << "\n"
        << "surround_host_idx=" << cfg.surround_host_idx << "\n"
        << "surround_hosts=";
    for (size_t i = 0; i < cfg.surround_hosts.size(); ++i) out << (i ? "," : "") << cfg.surround_hosts[i];
    out << "\n"
        << "aerial_timeout_idx=" << cfg.aerial_timeout_idx << "\n"
        << "udp_port=" << cfg.udp_port << "\n"
        << "volume=" << cfg.volume << "\n"
        << "watch_remote=" << (cfg.watch_remote ? 1 : 0) << "\n"
        << "flix_url=" << cfg.services.flix << "\n"
        << "music_url=" << cfg.services.music << "\n"
        << "bfsp_url=" << cfg.services.bfsp << "\n";
    return out.str();
}

TvSettings ConfigStore::Load() {
    std::ifstream in(ConfigPath());
    std::ostringstream all;
    if (in) all << in.rdbuf();
    return Parse(all.str());
}

// Written beside the old file and swapped in, so that losing power never leaves half a file.
bool ConfigStore::Save(const TvSettings& cfg) {
    const std::string path = ConfigPath(), fresh = path + ".new";
    {
        std::ofstream out(fresh, std::ios::trunc);
        out << Format(cfg);
        if (!out.flush()) return false;
    }
    std::error_code ec;
    std::filesystem::rename(fresh, path, ec);
    return !ec;
}

} // namespace btvos::core
