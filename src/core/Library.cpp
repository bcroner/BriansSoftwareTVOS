// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/core/Library.hpp"
#include "btvos/core/ConfigStore.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>

namespace btvos::core {
namespace {
namespace fs = std::filesystem;

std::string Trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::string ReadFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream all;
    all << in.rdbuf();
    return all.str();
}

std::string Attribute(const std::string& line, const std::string& name) {
    const std::string key = name + "=\"";
    const size_t at = line.find(key);
    if (at == std::string::npos) return "";
    const size_t from = at + key.size();
    const size_t to = line.find('"', from);
    return to == std::string::npos ? "" : line.substr(from, to - from);
}

// "arena_wave-shooter" and "ArenaWaveShooter" both read as "Arena Wave Shooter".
std::string TitleFromFileName(const std::string& stem) {
    std::string out;
    for (size_t i = 0; i < stem.size(); ++i) {
        const auto c = static_cast<unsigned char>(stem[i]);
        if (c == '_' || c == '-' || c == ' ') {
            if (!out.empty() && out.back() != ' ') out.push_back(' ');
            continue;
        }
        if (i > 0 && std::isupper(c) && std::islower(static_cast<unsigned char>(stem[i - 1]))) out.push_back(' ');
        out.push_back(out.empty() || out.back() == ' ' ? static_cast<char>(std::toupper(c)) : static_cast<char>(c));
    }
    return out;
}

void Check(GameEntry& g) {
    g.missing.clear();
    if (g.command.empty()) {
        g.missing = "NO PROGRAM GIVEN";
    } else if (g.command[0].find('/') != std::string::npos && ::access(g.command[0].c_str(), X_OK) != 0) {
        g.missing = "NOT INSTALLED: " + g.command[0];
    }
}

} // namespace

std::vector<Channel> ParseM3u(const std::string& text) {
    std::vector<Channel> out;
    Channel next;
    std::istringstream in(text);
    for (std::string raw; std::getline(in, raw);) {
        const std::string line = Trim(raw);
        if (line.rfind("#EXTINF:", 0) == 0) {
            next = {};
            next.number = Attribute(line, "tvg-chno");
            next.group = Attribute(line, "group-title");
            // The name follows the first comma that is not inside quotes.
            bool quoted = false;
            for (size_t i = 0; i < line.size(); ++i) {
                if (line[i] == '"') quoted = !quoted;
                else if (line[i] == ',' && !quoted) {
                    next.name = Trim(line.substr(i + 1));
                    break;
                }
            }
        } else if (!line.empty() && line[0] != '#') {
            next.stream_url = line;
            if (next.name.empty()) next.name = line;
            if (next.number.empty()) next.number = std::to_string(101 + out.size());
            out.push_back(std::move(next));
            next = {};
        }
    }
    return out;
}

std::vector<Channel> LoadChannels() {
    return ParseM3u(ReadFile(ConfigStore::ConfigDir() + "/channels.m3u"));
}

std::vector<GameEntry> ParseGames(const std::string& text) {
    std::vector<GameEntry> out;
    std::istringstream in(text);
    for (std::string raw; std::getline(in, raw);) {
        const std::string line = Trim(raw);
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> parts;
        std::istringstream fields(line);
        for (std::string f; std::getline(fields, f, '|');) parts.push_back(Trim(f));
        if (parts.size() < 4 || parts[0].empty() || parts[1].empty()) continue;
        GameEntry g{parts[0], parts[1], parts[2], {parts.begin() + 3, parts.end()}, "", ""};
        Check(g);
        out.push_back(std::move(g));
    }
    return out;
}

std::vector<GameEntry> DiscoverEngineGames(const std::string& engine_dir) {
    std::vector<GameEntry> out;
    const std::string player = engine_dir + "/build/BriansGamePlayer";
    const std::string editor = engine_dir + "/build/BriansGameEditor";
    std::error_code ec;
    std::vector<fs::path> folders;
    for (const char* place : {"Games", "Sandbox"}) {
        for (const auto& e : fs::directory_iterator(engine_dir + "/" + place, ec)) {
            if (e.is_directory(ec)) folders.push_back(e.path());
        }
    }
    std::sort(folders.begin(), folders.end());
    for (const auto& dir : folders) {
        // A folder is one game. When it holds several scenes, prefer the one named after the folder.
        fs::path scene;
        const std::string suffix = ".bge.json";
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            const std::string file = e.path().filename().string();
            if (file.size() <= suffix.size() || file.compare(file.size() - suffix.size(), suffix.size(), suffix) != 0) continue;
            if (scene.empty() || file == dir.filename().string() + suffix) scene = e.path();
        }
        if (scene.empty()) continue;
        GameEntry g{dir.filename().string(), TitleFromFileName(dir.filename().string()), "BRIANSGAMEENGINE SCENE",
                    {player, scene.string()}, engine_dir, ""};
        Check(g);
        out.push_back(std::move(g));
    }
    if (fs::is_directory(engine_dir, ec)) {
        GameEntry g{"sandbox", "BriansGameEngine Editor", "BUILD YOUR OWN", {editor}, engine_dir, ""};
        Check(g);
        out.push_back(std::move(g));
    }
    return out;
}

std::vector<GameEntry> LoadGames() {
    std::vector<GameEntry> games = ParseGames(ReadFile(ConfigStore::ConfigDir() + "/games.conf"));
    const char* env = std::getenv("BTVOS_GAME_ENGINE_DIR");
    const char* home = std::getenv("HOME");
    const std::string engine = env && *env ? env : std::string(home ? home : "") + "/Documents/GitHub/BriansGameEngine";
    for (auto& g : DiscoverEngineGames(engine)) {
        if (std::none_of(games.begin(), games.end(), [&](const GameEntry& have) { return have.id == g.id; })) games.push_back(std::move(g));
    }
    return games;
}

} // namespace btvos::core
