// SPDX-License-Identifier: AGPL-3.0-or-later
// What the owner of the TV adds by hand: live channels and games.
#pragma once
#include <string>
#include <vector>

namespace btvos::core {

struct Channel {
    std::string number;
    std::string name;
    std::string group;
    std::string stream_url;
};

struct GameEntry {
    std::string id;
    std::string title;
    std::string genre;
    std::vector<std::string> command; // program, then its arguments
    std::string working_dir;
    std::string missing;              // what has to exist first; empty when it can start
};

// An ordinary IPTV playlist (#EXTM3U / #EXTINF).
std::vector<Channel> ParseM3u(const std::string& text);
std::vector<Channel> LoadChannels();

// One game per line: id | title | genre | program | argument | ...
std::vector<GameEntry> ParseGames(const std::string& text);
// games.conf first, then the BriansGameEngine scenes found on this machine.
std::vector<GameEntry> LoadGames();
std::vector<GameEntry> DiscoverEngineGames(const std::string& engine_dir);

} // namespace btvos::core
