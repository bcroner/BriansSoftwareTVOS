// SPDX-License-Identifier: AGPL-3.0-or-later
// Apart from ConfigStore.cpp because the surround receiver needs only this.
#include "btvos/core/ConfigStore.hpp"
#include <cstdlib>
#include <filesystem>

namespace btvos::core {

std::string ConfigStore::ConfigDir() {
    const char* home = std::getenv("HOME");
    const std::filesystem::path dir = home && *home ? std::filesystem::path(home) / ".config" / "btvos"
                                                    : std::filesystem::path("/tmp/btvos");
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir.string();
}

} // namespace btvos::core
