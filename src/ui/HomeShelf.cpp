// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/ui/HomeShelf.hpp"
#include "btvos/ui/FontRenderer.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <ifaddrs.h>
#include <iomanip>
#include <iostream>
#include <net/if.h>
#include <sstream>
#include <unistd.h>

namespace btvos::ui {
namespace {

constexpr std::array<const char*, 3> kResPresets = {
    "3840X2160 4K HDR10 120HZ",
    "1920X1080 FULL HD 60HZ",
    "1280X720 HD WINDOWED"
};

constexpr std::array<const char*, 3> kSurroundHosts = {
    "127.0.0.1",
    "192.168.1.91",
    "239.255.9.14"
};

constexpr std::array<const char*, 4> kAerialLabels = {
    "15 SECONDS",
    "60 SECONDS",
    "180 SECONDS",
    "OFF"
};

constexpr std::array<float, 4> kAerialSeconds = {
    15.0f, 60.0f, 180.0f, 0.0f
};

std::string DetectNetworkLink() {
    ifaddrs* ifap = nullptr;
    if (::getifaddrs(&ifap) != 0 || !ifap) {
        return "LINK: OFFLINE";
    }
    std::string result = "LINK: LOOPBACK ONLY";
    for (ifaddrs* ifa = ifap; ifa != nullptr; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
        if ((ifa->ifa_flags & IFF_UP) == 0 || (ifa->ifa_flags & IFF_LOOPBACK) != 0) continue;
        char ip[INET_ADDRSTRLEN]{};
        auto* sin = reinterpret_cast<sockaddr_in*>(ifa->ifa_addr);
        if (::inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip))) {
            result = std::string(ifa->ifa_name) + " (" + ip + ")";
            break;
        }
    }
    ::freeifaddrs(ifap);
    return result;
}

std::vector<std::string> BuildZoneTargetList(const media::SpatialAudio& audio,
                                             std::vector<std::string>* out_display_labels = nullptr) {
    std::vector<std::string> ids = {"ALL"};
    if (out_display_labels) out_display_labels->push_back("ALL ZONES");

    auto live = audio.GetDiscoveredZones();
    if (!live.empty()) {
        for (const auto& z : live) {
            ids.push_back(z.name);
            if (out_display_labels) {
                int pct = static_cast<int>(std::round(z.gain * 100.0f));
                std::string status = z.muted ? "MUTED" : (std::to_string(pct) + "%");
                out_display_labels->push_back(z.name + " [" + status + "]");
            }
        }
    } else {
        for (const char* fallback : {"LIVINGROOM", "PATIO", "BEDROOM"}) {
            ids.emplace_back(fallback);
            if (out_display_labels) out_display_labels->emplace_back(fallback);
        }
    }
    return ids;
}

std::string FormattedLocalClock() {
    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm local_tm{};
#if defined(_WIN32)
    localtime_s(&local_tm, &tt);
#else
    localtime_r(&tt, &local_tm);
#endif
    std::ostringstream oss;
    oss << std::put_time(&local_tm, "%I:%M %p");
    return oss.str();
}

} // namespace

void HomeShelf::ApplyConfig(const core::TvSettings& cfg, media::SpatialAudio& audio) {
    resolution_idx_ = cfg.resolution_idx % kResPresets.size();
    host_idx_ = cfg.surround_host_idx % kSurroundHosts.size();
    aerial_timeout_idx_ = cfg.aerial_timeout_idx % kAerialLabels.size();
    udp_port_ = cfg.udp_port;
    audio.SetVolume(cfg.volume);
    audio.SetOutputIndex(cfg.audio_output_idx);
    audio.BindWirelessSurroundTarget(audio.ActiveOutput().id, kSurroundHosts[host_idx_], udp_port_);
    network_status_ = DetectNetworkLink();
}

void HomeShelf::PersistConfig(const media::SpatialAudio& audio) const {
    core::TvSettings cfg{};
    cfg.resolution_idx = resolution_idx_;
    cfg.audio_output_idx = audio.ActiveOutputIndex();
    cfg.surround_host_idx = host_idx_;
    cfg.aerial_timeout_idx = aerial_timeout_idx_;
    cfg.udp_port = udp_port_;
    cfg.volume = audio.Volume();
    core::ConfigStore::Save(cfg);
}

void HomeShelf::PopulateDefaults(core::FocusGrid& grid) {
    grid.AddShelf({
        "TOP APPS",
        {
            {1, "BRIANSFLIX", "4K HDR + SPATIAL AUDIO", "bflix://home", 0.72f, 0.12f, 0.18f},
            {2, "BRIANSMUSIC", "LOSSLESS HI-FI + 9.1.4 VISUALIZER", "bmusic://home", 0.14f, 0.58f, 0.34f},
            {3, "BRIANSGAMEENGINE", "LIVING ROOM ARCADE & LAUNCHER", "bgame://launcher", 0.18f, 0.38f, 0.78f},
            {4, "FREESPEECHPLACE", "LIVE CHANNEL GUIDE & STREAMS", "bfsp://feed", 0.22f, 0.26f, 0.34f},
            {5, "AERIAL 4K", "UNIVERSE TELEMETRY SCREENSAVER", "btvos://aerial", 0.10f, 0.28f, 0.46f},
            {6, "SETTINGS", "DISPLAY, EARC & 9.1.4 NETWORK", "btvos://settings", 0.32f, 0.35f, 0.40f}
        }
    });

    grid.AddShelf({
        "UP NEXT ON BRIANSFLIX",
        {
            {101, "GEN CINEMATIC CONTINUITY", "INTERACTIVE SCI-FI SHOWCASE", "bflix://play/gcc-showcase/master.m3u8", 0.12f, 0.44f, 0.52f},
            {102, "UNIVERSE COMPUTER SIM", "LIVE TELEMETRY & RENDER FEED", "bflix://play/ucs-live/master.m3u8", 0.20f, 0.52f, 0.28f},
            {103, "PSYCHO TOWN", "METAVERSE PREMIERE", "bgame://launch/psychotown", 0.48f, 0.18f, 0.56f}
        }
    });

    const char* home = std::getenv("HOME");
    std::string base = home ? (std::string(home) + "/Documents/GitHub/BriansGameEngine/build") : "./";
    games_ = {
        {"allclowns", "ALL CLOWNS", "ACTION / PASSION EDITION", base + "/BriansGamePlayer", 0.78f, 0.16f, 0.22f},
        {"psychotown", "PSYCHO TOWN", "OPEN-WORLD METAVERSE", base + "/BriansGamePlayer", 0.48f, 0.18f, 0.62f},
        {"sandbox", "BRIANSGAMEENGINE SANDBOX", "C++20 3D RUNTIME + MINIAUDIO 3D", base + "/BriansGameEditor", 0.16f, 0.42f, 0.80f}
    };

    channels_ = {
        {"CH 101", "BFSP LIVE TOWN HALL", "OPEN PUBLIC FORUM & DEBATE", "LIVE", "bflix://play/bfsp-101/master.m3u8", 0.22f, 0.42f, 0.72f},
        {"CH 102", "INDIE DEV & OPEN SOURCE", "C++20 ENGINE & OS SHOWCASE", "TECH", "bflix://play/bfsp-102/master.m3u8", 0.16f, 0.56f, 0.38f},
        {"CH 103", "UNIVERSE SIM TELEMETRY", "REAL-TIME COSMOLOGY STREAM", "SCIENCE", "bflix://play/ucs-live/master.m3u8", 0.14f, 0.36f, 0.62f},
        {"CH 104", "CREATOR CINEMA FEED", "GENERATIVE CONTINUITY REEL", "FILM", "bflix://play/gcc-showcase/master.m3u8", 0.68f, 0.18f, 0.26f},
        {"CH 105", "9.1.4 SPATIAL RADIO", "UNCOMPRESSED LOSSLESS STAGE", "AUDIO", "bmusic://stream/spatial-master-9.1.4", 0.46f, 0.22f, 0.64f}
    };
}

void HomeShelf::ToggleControlCenter() {
    control_center_open_ = !control_center_open_;
    if (control_center_open_) {
        control_center_row_ = 0;
        network_status_ = DetectNetworkLink();
    }
}

bool HomeShelf::HandleControlCenterInput(core::NavDirection dir, media::SpatialAudio& audio, bool& out_shutdown) {
    if (!control_center_open_) return false;

    if (dir == core::NavDirection::Back) {
        control_center_open_ = false;
        return true;
    }

    auto zone_ids = BuildZoneTargetList(audio);
    constexpr size_t kMenuItems = 8;

    if (dir == core::NavDirection::Up) {
        control_center_row_ = (control_center_row_ == 0) ? (kMenuItems - 1) : (control_center_row_ - 1);
    } else if (dir == core::NavDirection::Down) {
        control_center_row_ = (control_center_row_ + 1) % kMenuItems;
    } else if (dir == core::NavDirection::Left || dir == core::NavDirection::Right || dir == core::NavDirection::Select) {
        int step = (dir == core::NavDirection::Left) ? -1 : 1;
        std::string zone = zone_ids[selected_zone_idx_ % zone_ids.size()];

        if (control_center_row_ == 0) {
            audio.CycleOutputDevice();
            PersistConfig(audio);
        } else if (control_center_row_ == 1) {
            selected_zone_idx_ = (selected_zone_idx_ + zone_ids.size() + step) % zone_ids.size();
        } else if (control_center_row_ == 2) {
            audio.SendZoneControl(zone, media::SpatialAudio::kCmdToggleMute, 0.0f);
        } else if (control_center_row_ == 3) {
            float delta = (dir == core::NavDirection::Left) ? -0.10f : 0.10f;
            audio.SendZoneControl(zone, media::SpatialAudio::kCmdDeltaGain, delta);
        } else if (control_center_row_ == 4) {
            audio.StartSpeakerSweep();
        } else if (control_center_row_ == 5) {
            control_center_open_ = false;
            active_screen_ = ActiveScreen::Aerial;
        } else if (control_center_row_ == 6) {
            control_center_open_ = false;
            active_screen_ = ActiveScreen::Settings;
            settings_row_ = 0;
        } else if (control_center_row_ == 7) {
            out_shutdown = true;
        }
    }
    return true;
}

void HomeShelf::LaunchExternalGame(const GameEntry& game) {
    if (std::filesystem::exists(game.binary_path)) {
        pid_t pid = ::fork();
        if (pid == 0) {
            ::execl(game.binary_path.c_str(), game.binary_path.c_str(), "--game", game.id.c_str(), nullptr);
            ::_exit(127);
        }
        game_launch_status_ = "LAUNCHED PROCESS: " + game.title + " (PID " + std::to_string(pid) + ")";
        std::cout << "[GameLauncher] " << game_launch_status_ << "\n";
    } else {
        game_launch_status_ = "READY TO LAUNCH: " + game.title + " (BUILD BRIANSGAMEENGINE TO RUN)";
        std::cout << "[GameLauncher] Binary not found at " << game.binary_path << "\n";
    }
}

bool HomeShelf::NotifyUserActivity() {
    idle_timer_ = 0.0f;
    if (active_screen_ == ActiveScreen::Aerial) {
        active_screen_ = ActiveScreen::Home;
        return true;
    }
    return false;
}

void HomeShelf::OpenUri(const std::string& uri, media::MediaEngine& media, media::SpatialAudio& audio) {
    if (uri == "bfsp://feed") {
        active_screen_ = ActiveScreen::FreeSpeechGuide;
        bfsp_client_.RefreshAsync();
        if (!channels_.empty() && media.ActiveUri().empty()) {
            media.OpenStream(channels_[selected_channel_].stream_uri);
            media.SetFullscreen(false);
        }
        return;
    }
    if (uri == "btvos://aerial") {
        active_screen_ = ActiveScreen::Aerial;
        return;
    }
    if (uri == "btvos://settings") {
        active_screen_ = ActiveScreen::Settings;
        settings_row_ = 0;
        return;
    }
    if (uri == "bmusic://home") {
        active_screen_ = ActiveScreen::MusicVisualizer;
        if (media.ActiveUri().empty()) {
            media.OpenStream("bmusic://stream/spatial-master-9.1.4");
            media.SetFullscreen(false);
        }
        audio.SetActivePlayback(true);
        return;
    }
    if (uri.rfind("bgame://", 0) == 0) {
        active_screen_ = ActiveScreen::GameLauncher;
        for (size_t i = 0; i < games_.size(); ++i) {
            if (uri.find(games_[i].id) != std::string::npos) {
                selected_game_ = i;
                LaunchExternalGame(games_[i]);
                break;
            }
        }
        return;
    }
    media.OpenStream(uri);
}

bool HomeShelf::CloseModalScreen() {
    if (control_center_open_) {
        control_center_open_ = false;
        return true;
    }
    if (active_screen_ != ActiveScreen::Home) {
        active_screen_ = ActiveScreen::Home;
        return true;
    }
    return false;
}

bool HomeShelf::HandleScreenInput(core::NavDirection dir, media::MediaEngine& media, media::SpatialAudio& audio) {
    if (active_screen_ == ActiveScreen::Home) return false;

    if (dir == core::NavDirection::Back || active_screen_ == ActiveScreen::Aerial) {
        active_screen_ = ActiveScreen::Home;
        return true;
    }

    if (active_screen_ == ActiveScreen::FreeSpeechGuide) {
        if (dir == core::NavDirection::Up && !channels_.empty()) {
            selected_channel_ = (selected_channel_ == 0) ? (channels_.size() - 1) : (selected_channel_ - 1);
        } else if (dir == core::NavDirection::Down && !channels_.empty()) {
            selected_channel_ = (selected_channel_ + 1) % channels_.size();
        } else if (dir == core::NavDirection::Select && !channels_.empty()) {
            media.OpenStream(channels_[selected_channel_].stream_uri);
            media.SetFullscreen(false);
        } else if (dir == core::NavDirection::PlayPause) {
            media.TogglePlayPause();
        } else if (dir == core::NavDirection::Refresh) {
            bfsp_client_.RefreshAsync();
        }
        return true;
    }

    if (active_screen_ == ActiveScreen::MusicVisualizer) {
        if (dir == core::NavDirection::PlayPause || dir == core::NavDirection::Select) {
            media.TogglePlayPause();
        }
        return true;
    }

    if (active_screen_ == ActiveScreen::GameLauncher) {
        if (dir == core::NavDirection::Left && selected_game_ > 0) --selected_game_;
        else if (dir == core::NavDirection::Right && selected_game_ + 1 < games_.size()) ++selected_game_;
        else if (dir == core::NavDirection::Select && !games_.empty()) {
            LaunchExternalGame(games_[selected_game_]);
        }
        return true;
    }

    constexpr size_t kNumRows = 5;
    if (dir == core::NavDirection::Up) {
        settings_row_ = (settings_row_ == 0) ? (kNumRows - 1) : (settings_row_ - 1);
    } else if (dir == core::NavDirection::Down) {
        settings_row_ = (settings_row_ + 1) % kNumRows;
    } else if (dir == core::NavDirection::Left || dir == core::NavDirection::Right || dir == core::NavDirection::Select) {
        int step = (dir == core::NavDirection::Left) ? -1 : 1;
        if (settings_row_ == 0) {
            resolution_idx_ = (resolution_idx_ + kResPresets.size() + step) % kResPresets.size();
        } else if (settings_row_ == 1) {
            audio.CycleOutputDevice();
        } else if (settings_row_ == 2) {
            host_idx_ = (host_idx_ + kSurroundHosts.size() + step) % kSurroundHosts.size();
            audio.BindWirelessSurroundTarget(audio.ActiveOutput().id, kSurroundHosts[host_idx_], udp_port_);
        } else if (settings_row_ == 3) {
            udp_port_ = static_cast<uint16_t>(udp_port_ + step);
            audio.BindWirelessSurroundTarget(audio.ActiveOutput().id, kSurroundHosts[host_idx_], udp_port_);
        } else if (settings_row_ == 4) {
            aerial_timeout_idx_ = (aerial_timeout_idx_ + kAerialLabels.size() + step) % kAerialLabels.size();
        }
        PersistConfig(audio);
    }
    return true;
}

void HomeShelf::TriggerAudioOverlay(float duration_sec) {
    audio_overlay_timer_ = duration_sec;
}

void HomeShelf::Update(float dt, bool suppress_idle) {
    anim_time_ += dt;
    if (audio_overlay_timer_ > 0.0f) {
        audio_overlay_timer_ = std::max(0.0f, audio_overlay_timer_ - dt);
    }

    float limit = kAerialSeconds[aerial_timeout_idx_];
    if (suppress_idle || control_center_open_ || limit <= 0.0f || active_screen_ != ActiveScreen::Home) {
        idle_timer_ = 0.0f;
        return;
    }

    idle_timer_ += dt;
    if (idle_timer_ >= limit) {
        active_screen_ = ActiveScreen::Aerial;
        idle_timer_ = 0.0f;
    }
}

void HomeShelf::RenderControlCenter(core::Compositor& comp, const media::SpatialAudio& audio,
                                    float screen_w, float screen_h) {
    if (!control_center_open_) return;

    comp.DrawRect(0.0f, 0.0f, screen_w, screen_h, 0.01f, 0.02f, 0.04f, 0.65f);
    float panel_w = 460.0f;
    float px = screen_w - panel_w - 36.0f;
    float py = 36.0f;
    float ph = screen_h - 72.0f;

    comp.DrawRect(px - 3.0f, py - 3.0f, panel_w + 6.0f, ph + 6.0f, 0.22f, 0.78f, 0.55f, 0.90f);
    comp.DrawRect(px, py, panel_w, ph, 0.05f, 0.07f, 0.12f, 0.97f);

    FontRenderer::DrawText("CONTROL CENTER (M)", px + 24.0f, py + 24.0f, 2.6f, 1.0f, 1.0f, 1.0f, 1.0f);
    FontRenderer::DrawText(FormattedLocalClock(), px + 24.0f, py + 56.0f, 2.0f, 0.65f, 0.82f, 0.98f, 0.92f);

    comp.DrawRect(px + 20.0f, py + 88.0f, panel_w - 40.0f, 64.0f, 0.08f, 0.12f, 0.20f, 0.95f);
    FontRenderer::DrawText("NETWORK: " + network_status_, px + 32.0f, py + 100.0f, 1.7f, 0.35f, 0.98f, 0.62f, 1.0f);
    FontRenderer::DrawText("SURROUND: " + std::string(kSurroundHosts[host_idx_]) + ":" + std::to_string(udp_port_),
                           px + 32.0f, py + 126.0f, 1.6f, 0.75f, 0.85f, 0.96f, 0.92f);

    int sweep_ch = audio.SweepChannel();
    std::string sweep_label = (sweep_ch >= 0)
        ? ("TESTING CH: " + std::string(media::SpatialAudio::kChannelLabels[sweep_ch]))
        : "9.1.4 SPEAKER SWEEP TEST";

    std::vector<std::string> zone_labels;
    BuildZoneTargetList(audio, &zone_labels);
    std::string zone_label = zone_labels[selected_zone_idx_ % zone_labels.size()];
    size_t live_count = audio.GetDiscoveredZones().size();

    const std::array<std::string, 8> items = {{
        "AUDIO: " + audio.ActiveOutput().label,
        "ZONE (" + std::to_string(live_count) + " LIVE): < " + zone_label + " >",
        "REMOTE ZONE: TOGGLE MUTE",
        "REMOTE ZONE GAIN: < -10% / +10% >",
        sweep_label,
        "SLEEP NOW (AERIAL 4K)",
        "OPEN SYSTEM SETTINGS",
        "SHUTDOWN / EXIT TVOS"
    }};

    for (size_t i = 0; i < items.size(); ++i) {
        float iy = py + 166.0f + static_cast<float>(i) * 48.0f;
        bool focused = (i == control_center_row_);
        bool is_shutdown = (i == 7);
        comp.DrawRoundedCard(px + 20.0f, iy, panel_w - 40.0f, 38.0f,
                             focused ? (is_shutdown ? 0.68f : 0.16f) : 0.10f,
                             focused ? (is_shutdown ? 0.16f : 0.36f) : 0.14f,
                             focused ? (is_shutdown ? 0.22f : 0.48f) : 0.21f, focused);
        FontRenderer::DrawText(items[i], px + 32.0f, iy + 12.0f, 1.65f, 1.0f, 1.0f, 1.0f, 1.0f);
    }

    FontRenderer::DrawText("UP/DOWN: SELECT   ENTER: ACTIVATE   M / ESC: CLOSE",
                           px + 24.0f, py + ph - 32.0f, 1.5f, 0.62f, 0.74f, 0.88f, 0.90f);
}

void HomeShelf::RenderSpatialVuMeters(core::Compositor& comp, const media::SpatialAudio& audio,
                                      float x, float y, float w, float h) {
    comp.DrawRect(x, y, w, h, 0.05f, 0.07f, 0.11f, 0.88f);
    FontRenderer::DrawText("9.1.4 SURROUND UDP", x + 10.0f, y + 8.0f, 1.6f, 0.55f, 0.85f, 1.0f, 0.95f);

    const auto levels = audio.GetChannelLevels();
    const float bar_area_y = y + 26.0f;
    const float bar_max_h = h - 44.0f;
    const float slot_w = (w - 20.0f) / static_cast<float>(media::SpatialAudio::kNumChannels);
    const float bar_w = std::max(6.0f, slot_w - 5.0f);

    for (size_t i = 0; i < media::SpatialAudio::kNumChannels; ++i) {
        float bx = x + 10.0f + static_cast<float>(i) * slot_w;
        comp.DrawRect(bx, bar_area_y, bar_w, bar_max_h, 0.14f, 0.18f, 0.25f, 0.85f);

        float lvl = std::clamp(levels[i], 0.0f, 1.0f);
        float fill_h = bar_max_h * lvl;
        float r = (lvl > 0.82f) ? 0.95f : ((lvl > 0.55f) ? 0.95f : 0.18f);
        float g = (lvl > 0.82f) ? 0.25f : ((lvl > 0.55f) ? 0.82f : 0.88f);
        float b = (lvl > 0.55f) ? 0.20f : 0.48f;
        comp.DrawRect(bx, bar_area_y + (bar_max_h - fill_h), bar_w, fill_h, r, g, b, 0.95f);

        FontRenderer::DrawText(media::SpatialAudio::kChannelLabels[i], bx, y + h - 14.0f, 1.2f, 0.78f, 0.84f, 0.92f, 0.90f);
    }
}

void HomeShelf::RenderAudioOverlay(core::Compositor& comp, const media::SpatialAudio& audio,
                                   float screen_w, float screen_h) {
    if (audio_overlay_timer_ <= 0.0f) return;

    float alpha = std::min(1.0f, audio_overlay_timer_ * 2.0f);
    float box_w = 540.0f;
    float box_h = 205.0f;
    float bx = (screen_w - box_w) * 0.5f;
    float by = (screen_h - box_h) * 0.5f;

    comp.DrawRect(bx - 4.0f, by - 4.0f, box_w + 8.0f, box_h + 8.0f, 0.20f, 0.78f, 0.48f, 0.85f * alpha);
    comp.DrawRect(bx, by, box_w, box_h, 0.05f, 0.07f, 0.12f, 0.95f * alpha);

    int pct = static_cast<int>(std::round(audio.Volume() * 100.0f));
    FontRenderer::DrawText("MASTER VOLUME: " + std::to_string(pct) + " PCT",
                           bx + 24.0f, by + 20.0f, 2.5f, 1.0f, 1.0f, 1.0f, alpha);

    float bar_w = box_w - 48.0f;
    comp.DrawRect(bx + 24.0f, by + 50.0f, bar_w, 16.0f, 0.16f, 0.20f, 0.28f, alpha);
    comp.DrawRect(bx + 24.0f, by + 50.0f, bar_w * audio.Volume(), 16.0f, 0.22f, 0.88f, 0.48f, alpha);

    FontRenderer::DrawText("SPATIAL AUDIO OUTPUT (O / Y BUTTON):",
                           bx + 24.0f, by + 84.0f, 1.8f, 0.65f, 0.78f, 0.92f, alpha);

    const auto& outputs = audio.Outputs();
    for (size_t i = 0; i < outputs.size(); ++i) {
        float row_y = by + 110.0f + static_cast<float>(i) * 28.0f;
        bool selected = (i == audio.ActiveOutputIndex());
        if (selected) {
            comp.DrawRect(bx + 20.0f, row_y - 4.0f, box_w - 40.0f, 24.0f, 0.16f, 0.45f, 0.32f, 0.90f * alpha);
        }
        std::string prefix = selected ? "> " : "  ";
        FontRenderer::DrawText(prefix + outputs[i].label, bx + 28.0f, row_y, 2.0f,
                               selected ? 0.35f : 0.78f, selected ? 1.0f : 0.82f, selected ? 0.62f : 0.88f, alpha);
    }
}

void HomeShelf::RenderSettingsScreen(core::Compositor& comp, const media::MediaEngine& media,
                                     const media::SpatialAudio& audio, float sw, float sh) {
    comp.DrawRect(60.0f, 58.0f, sw - 120.0f, sh - 116.0f, 0.06f, 0.08f, 0.13f, 0.96f);
    FontRenderer::DrawText("SYSTEM SETTINGS (SAVED TO ~/.CONFIG/BTVOS/SETTINGS.CONF)",
                           96.0f, 84.0f, 2.8f, 1.0f, 1.0f, 1.0f, 1.0f);
    FontRenderer::DrawText("UP/DOWN: SELECT   LEFT/RIGHT/ENTER: CHANGE   BACKSPACE: HOME",
                           96.0f, 124.0f, 1.9f, 0.60f, 0.78f, 0.95f, 0.90f);

    const std::array<std::pair<std::string, std::string>, 5> rows = {{
        {"DISPLAY OUTPUT MODE", kResPresets[resolution_idx_]},
        {"AUDIO OUTPUT DEVICE", audio.ActiveOutput().label},
        {"WIRELESS SURROUND IP", kSurroundHosts[host_idx_]},
        {"9.1.4 UDP PCM PORT", std::to_string(udp_port_)},
        {"AERIAL SCREENSAVER IDLE", kAerialLabels[aerial_timeout_idx_]}
    }};

    for (size_t i = 0; i < rows.size(); ++i) {
        float ry = 166.0f + static_cast<float>(i) * 58.0f;
        bool focused = (i == settings_row_);
        comp.DrawRoundedCard(96.0f, ry, sw - 192.0f, 44.0f,
                             focused ? 0.16f : 0.10f,
                             focused ? 0.32f : 0.13f,
                             focused ? 0.44f : 0.20f, focused);
        FontRenderer::DrawText(rows[i].first, 120.0f, ry + 13.0f, 2.2f, 0.92f, 0.95f, 1.0f, 1.0f);
        float val_w = FontRenderer::MeasureWidth(rows[i].second, 2.2f);
        FontRenderer::DrawText(rows[i].second, sw - 120.0f - val_w, ry + 13.0f, 2.2f,
                               0.32f, 0.96f, 0.62f, 1.0f);
    }

    float info_y = sh - 145.0f;
    comp.DrawRect(96.0f, info_y, sw - 192.0f, 72.0f, 0.04f, 0.06f, 0.10f, 0.90f);
    FontRenderer::DrawText("VIDEO PIPELINE: " + media.HardwareBackend() +
                           "   |   UDP PACKETS SENT: " + std::to_string(audio.PacketsSent()),
                           118.0f, info_y + 14.0f, 1.9f, 0.72f, 0.85f, 0.96f, 0.95f);
    FontRenderer::DrawText("LICENSE: GNU AGPL-3.0-OR-LATER   |   VERSION: BRIANSSOFTWARETVOS 1.3.1",
                           118.0f, info_y + 42.0f, 1.8f, 0.58f, 0.70f, 0.82f, 0.90f);
}

void HomeShelf::RenderMusicVisualizer(core::Compositor& comp, const media::MediaEngine& media,
                                      const media::SpatialAudio& audio, float sw, float sh) {
    comp.DrawRect(0.0f, 0.0f, sw, sh, 0.03f, 0.04f, 0.08f, 1.0f);
    FontRenderer::DrawText("BRIANSSTREAMINGMUSIC  |  9.1.4 LOSSLESS SPATIAL STAGE",
                           64.0f, 32.0f, 3.0f, 0.30f, 0.95f, 0.65f, 1.0f);
    std::string state = std::string(media.IsPlaying() ? "PLAYING: " : "PAUSED: ") + audio.ActiveOutput().label;
    FontRenderer::DrawText(state, 64.0f, 72.0f, 2.2f, 0.82f, 0.90f, 0.98f, 0.92f);

    const auto levels = audio.GetChannelLevels();
    const float margin_x = 72.0f;
    const float usable_w = sw - margin_x * 2.0f;
    const float slot_w = usable_w / static_cast<float>(media::SpatialAudio::kNumChannels);
    const float bar_w = std::max(18.0f, slot_w - 16.0f);
    const float base_y = sh - 120.0f;
    const float max_h = sh - 260.0f;

    for (size_t i = 0; i < media::SpatialAudio::kNumChannels; ++i) {
        float wave = 0.12f * std::abs(std::sin(anim_time_ * 3.5f + static_cast<float>(i) * 0.6f));
        float lvl = std::clamp(levels[i] + (media.IsPlaying() ? wave : 0.0f), 0.04f, 1.0f);
        float bh = max_h * lvl;
        float bx = margin_x + static_cast<float>(i) * slot_w;

        comp.DrawRect(bx, base_y - max_h, bar_w, max_h, 0.08f, 0.11f, 0.18f, 0.70f);
        float r = 0.15f + 0.80f * lvl;
        float g = 0.92f - 0.45f * lvl;
        float b = 0.55f + 0.35f * (1.0f - lvl);
        comp.DrawRect(bx, base_y - bh, bar_w, bh, r, g, b, 0.95f);
        FontRenderer::DrawText(media::SpatialAudio::kChannelLabels[i], bx + 4.0f, base_y + 14.0f, 2.2f, 0.90f, 0.95f, 1.0f, 1.0f);
    }

    FontRenderer::DrawText("SPACE: PLAY/PAUSE   -/+: VOLUME   O: OUTPUT   M: MENU   BACKSPACE: HOME",
                           64.0f, sh - 46.0f, 2.0f, 0.65f, 0.78f, 0.90f, 0.92f);
}

void HomeShelf::RenderGameLauncher(core::Compositor& comp, float sw, float sh) {
    comp.DrawRect(60.0f, 58.0f, sw - 120.0f, sh - 116.0f, 0.05f, 0.07f, 0.13f, 0.96f);
    FontRenderer::DrawText("BRIANSGAMEENGINE  |  10-FOOT LIVING ROOM ARCADE",
                           96.0f, 88.0f, 3.2f, 0.35f, 0.75f, 1.0f, 1.0f);
    FontRenderer::DrawText("LEFT/RIGHT: SELECT TITLE   ENTER: LAUNCH EXECUTABLE   BACKSPACE: HOME",
                           96.0f, 134.0f, 2.0f, 0.72f, 0.82f, 0.95f, 0.90f);

    float card_w = (sw - 240.0f) / 3.0f;
    float card_h = sh * 0.44f;
    float card_y = 185.0f;

    for (size_t i = 0; i < games_.size(); ++i) {
        const auto& g = games_[i];
        bool focused = (i == selected_game_);
        float cx = 96.0f + static_cast<float>(i) * (card_w + 24.0f);
        comp.DrawRoundedCard(cx, card_y, card_w, card_h, g.r, g.g, g.b, focused);
        FontRenderer::DrawText(g.title, cx + 20.0f, card_y + 32.0f, 2.5f, 1.0f, 1.0f, 1.0f, 1.0f);
        FontRenderer::DrawText(g.genre, cx + 20.0f, card_y + 72.0f, 1.8f, 0.88f, 0.92f, 0.98f, 0.92f);
        FontRenderer::DrawText(focused ? "[ PRESS ENTER TO PLAY ]" : "READY",
                               cx + 20.0f, card_y + card_h - 38.0f, 1.8f, 0.30f, 0.98f, 0.60f, 1.0f);
    }

    if (!game_launch_status_.empty()) {
        comp.DrawRect(96.0f, sh - 132.0f, sw - 192.0f, 48.0f, 0.12f, 0.25f, 0.18f, 0.95f);
        FontRenderer::DrawText(game_launch_status_, 116.0f, sh - 116.0f, 2.1f, 0.35f, 0.98f, 0.62f, 1.0f);
    }
}

void HomeShelf::RenderAerialScreensaver(core::Compositor& comp, const media::SpatialAudio& audio, float sw, float sh) {
    comp.DrawRect(0.0f, 0.0f, sw, sh, 0.01f, 0.02f, 0.04f, 1.0f);

    for (int i = 0; i < 65; ++i) {
        float fi = static_cast<float>(i);
        float speed = 14.0f + static_cast<float>((i * 19) % 45);
        float sx = std::fmod(fi * 173.0f + anim_time_ * speed, sw);
        float sy = std::fmod(fi * 97.0f + std::sin(anim_time_ * 0.2f + fi) * 18.0f + sh, sh);
        float sz = (i % 4 == 0) ? 4.0f : 2.5f;
        float twinkle = 0.45f + 0.55f * std::abs(std::sin(anim_time_ * 1.4f + fi));
        comp.DrawRect(sx, sy, sz, sz, 0.72f, 0.86f, 1.0f, twinkle);
    }

    float cx = sw * 0.5f + std::sin(anim_time_ * 0.18f) * 140.0f;
    float cy = sh * 0.52f + std::cos(anim_time_ * 0.14f) * 60.0f;
    for (int ring = 1; ring <= 5; ++ring) {
        float fr = static_cast<float>(ring);
        float rx = 90.0f * fr;
        float ry = 42.0f * fr;
        for (int seg = 0; seg < 48; ++seg) {
            float ang = (static_cast<float>(seg) / 48.0f) * 6.28318f + anim_time_ * (0.25f / fr);
            float px = cx + std::cos(ang) * rx;
            float py = cy + std::sin(ang) * ry;
            comp.DrawRect(px, py, 5.0f, 5.0f, 0.15f + 0.10f * fr, 0.55f + 0.08f * fr, 0.95f, 0.70f);
        }
    }

    std::string clock_str = FormattedLocalClock();
    FontRenderer::DrawText(clock_str, 72.0f, sh - 156.0f, 6.5f, 1.0f, 1.0f, 1.0f, 0.95f);
    FontRenderer::DrawText("UNIVERSE COMPUTER SIMULATION  |  ORBITAL TELEMETRY FEED (4K AERIAL)",
                           74.0f, sh - 88.0f, 2.2f, 0.58f, 0.85f, 1.0f, 0.90f);
    FontRenderer::DrawText("AUDIO: " + audio.ActiveOutput().label + "   (PRESS ANY KEY TO WAKE)",
                           74.0f, sh - 54.0f, 1.9f, 0.45f, 0.92f, 0.68f, 0.88f);
}

void HomeShelf::RenderFreeSpeechGuide(core::Compositor& comp, const media::MediaEngine& media,
                                      const media::SpatialAudio& audio, float sw, float sh) {
    comp.DrawRect(60.0f, 58.0f, sw - 120.0f, sh - 116.0f, 0.05f, 0.07f, 0.12f, 0.96f);
    FontRenderer::DrawText("BRIANSFREESPEECHPLACE  |  LIVE CHANNEL GUIDE (BFSP://FEED)",
                           96.0f, 84.0f, 2.9f, 0.45f, 0.82f, 1.0f, 1.0f);
    FontRenderer::DrawText("UP/DOWN: BROWSE   ENTER: TUNE   R: REFRESH FEED   F: FULLSCREEN   BACKSPACE: HOME",
                           96.0f, 124.0f, 1.8f, 0.68f, 0.80f, 0.94f, 0.90f);

    float list_w = (sw - 216.0f) * 0.56f;
    float preview_x = 96.0f + list_w + 24.0f;
    float preview_w = (sw - 216.0f) * 0.44f;

    for (size_t i = 0; i < channels_.size(); ++i) {
        const auto& ch = channels_[i];
        float ry = 166.0f + static_cast<float>(i) * 74.0f;
        bool focused = (i == selected_channel_);
        comp.DrawRoundedCard(96.0f, ry, list_w, 60.0f,
                             focused ? ch.r : 0.10f,
                             focused ? ch.g : 0.13f,
                             focused ? ch.b : 0.19f, focused);
        FontRenderer::DrawText(ch.number + "  " + ch.name, 114.0f, ry + 12.0f, 2.2f, 1.0f, 1.0f, 1.0f, 1.0f);
        FontRenderer::DrawText("[" + ch.category + "] " + ch.program, 114.0f, ry + 38.0f, 1.7f, 0.82f, 0.90f, 0.98f, 0.92f);
    }

    float preview_y = 166.0f;
    float preview_h = 240.0f;
    comp.DrawRect(preview_x, preview_y, preview_w, preview_h, 0.08f, 0.11f, 0.17f, 1.0f);
    if (!media.ActiveUri().empty()) {
        comp.DrawVideoFrame(preview_x, preview_y, preview_w, preview_h, 0.92f);
    }

    if (!channels_.empty()) {
        const auto& sel = channels_[selected_channel_];
        FontRenderer::DrawText("ON AIR: " + sel.number + " - " + sel.name,
                               preview_x, preview_y + preview_h + 16.0f, 2.0f, 0.35f, 0.98f, 0.62f, 1.0f);
        FontRenderer::DrawText("URI: " + sel.stream_uri, preview_x, preview_y + preview_h + 42.0f, 1.5f, 0.62f, 0.78f, 0.92f, 0.90f);
    }

    // Live BriansFreeSpeechPlace (.bdb + Ed25519) Feed Panel
    const float feed_y = preview_y + preview_h + 68.0f;
    const float feed_h = std::max(120.0f, (sh - 175.0f) - feed_y);
    comp.DrawRect(preview_x, feed_y, preview_w, feed_h, 0.07f, 0.10f, 0.16f, 0.96f);
    FontRenderer::DrawText("LIVE BFSP://FEED [" + bfsp_client_.StatusLabel() + "]",
                           preview_x + 12.0f, feed_y + 10.0f, 1.55f, 0.38f, 0.85f, 1.0f, 1.0f);

    const auto live_posts = bfsp_client_.GetPosts();
    float py = feed_y + 36.0f;
    for (size_t i = 0; i < live_posts.size() && py + 34.0f < feed_y + feed_h; ++i) {
        const auto& post = live_posts[i];
        std::string short_key = post.author_pubkey.size() > 12
            ? post.author_pubkey.substr(0, 12) + "..." : post.author_pubkey;
        std::string header = post.post_id + "  [" + short_key + "]";
        std::string body = post.content.size() > 64 ? post.content.substr(0, 61) + "..." : post.content;
        FontRenderer::DrawText(header, preview_x + 12.0f, py, 1.35f, 0.35f, 0.95f, 0.65f, 0.95f);
        FontRenderer::DrawText(body, preview_x + 12.0f, py + 16.0f, 1.45f, 0.92f, 0.95f, 1.0f, 0.95f);
        py += 38.0f;
    }

    RenderSpatialVuMeters(comp, audio, preview_x, sh - 165.0f, preview_w, 86.0f);
}

void HomeShelf::Render(core::Compositor& comp, const core::FocusGrid& grid,
                       const media::MediaEngine& media, const media::SpatialAudio& audio,
                       int screen_w, int screen_h) {
    const float sw = static_cast<float>(screen_w);
    const float sh = static_cast<float>(screen_h);

    if (active_screen_ == ActiveScreen::Aerial) {
        RenderAerialScreensaver(comp, audio, sw, sh);
        RenderControlCenter(comp, audio, sw, sh);
        return;
    }

    if (media.IsFullscreen() && !media.ActiveUri().empty()) {
        comp.DrawVideoFrame(0.0f, 0.0f, sw, sh, 1.0f);
        comp.DrawRect(0.0f, sh - 96.0f, sw, 96.0f, 0.02f, 0.03f, 0.05f, 0.82f);
        std::string hud = std::string(media.IsPlaying() ? "PLAYING [" : "PAUSED [") +
                          media.HardwareBackend() + "]: " + media.ActiveUri();
        FontRenderer::DrawText(hud, 40.0f, sh - 68.0f, 2.2f, 0.90f, 0.96f, 1.0f, 0.95f);
        FontRenderer::DrawText("F: PIP   SPACE: PAUSE   -/+: VOL   O: AUDIO OUT   M: MENU   BACKSPACE: EXIT",
                               40.0f, sh - 34.0f, 1.6f, 0.65f, 0.75f, 0.88f, 0.90f);
        RenderSpatialVuMeters(comp, audio, sw - 430.0f, sh - 88.0f, 390.0f, 80.0f);
        RenderAudioOverlay(comp, audio, sw, sh);
        RenderControlCenter(comp, audio, sw, sh);
        return;
    }

    if (active_screen_ == ActiveScreen::FreeSpeechGuide) {
        FontRenderer::DrawText("BRIANSSOFTWARETVOS 1.3.1", 64.0f, 22.0f, 2.5f, 0.65f, 0.72f, 0.85f, 0.90f);
        std::string clock_str = FormattedLocalClock();
        FontRenderer::DrawText(clock_str, sw - 64.0f - FontRenderer::MeasureWidth(clock_str, 3.0f), 20.0f, 3.0f);
        RenderFreeSpeechGuide(comp, media, audio, sw, sh);
        RenderAudioOverlay(comp, audio, sw, sh);
        RenderControlCenter(comp, audio, sw, sh);
        return;
    }

    if (active_screen_ == ActiveScreen::Settings) {
        FontRenderer::DrawText("BRIANSSOFTWARETVOS 1.3.1", 64.0f, 22.0f, 2.5f, 0.65f, 0.72f, 0.85f, 0.90f);
        std::string clock_str = FormattedLocalClock();
        FontRenderer::DrawText(clock_str, sw - 64.0f - FontRenderer::MeasureWidth(clock_str, 3.0f), 20.0f, 3.0f);
        RenderSettingsScreen(comp, media, audio, sw, sh);
        RenderAudioOverlay(comp, audio, sw, sh);
        RenderControlCenter(comp, audio, sw, sh);
        return;
    }

    if (active_screen_ == ActiveScreen::MusicVisualizer) {
        RenderMusicVisualizer(comp, media, audio, sw, sh);
        RenderAudioOverlay(comp, audio, sw, sh);
        RenderControlCenter(comp, audio, sw, sh);
        return;
    }

    if (active_screen_ == ActiveScreen::GameLauncher) {
        FontRenderer::DrawText("BRIANSSOFTWARETVOS 1.3.1", 64.0f, 22.0f, 2.5f, 0.65f, 0.72f, 0.85f, 0.90f);
        std::string clock_str = FormattedLocalClock();
        FontRenderer::DrawText(clock_str, sw - 64.0f - FontRenderer::MeasureWidth(clock_str, 3.0f), 20.0f, 3.0f);
        RenderGameLauncher(comp, sw, sh);
        RenderAudioOverlay(comp, audio, sw, sh);
        RenderControlCenter(comp, audio, sw, sh);
        return;
    }

    FontRenderer::DrawText("BRIANSSOFTWARETVOS 1.3.1  (M: CONTROL CENTER)", 64.0f, 22.0f, 2.4f, 0.65f, 0.72f, 0.85f, 0.90f);
    std::string clock_str = FormattedLocalClock();
    float clock_w = FontRenderer::MeasureWidth(clock_str, 3.0f);
    FontRenderer::DrawText(clock_str, sw - 64.0f - clock_w, 20.0f, 3.0f, 0.95f, 0.97f, 1.0f, 0.95f);

    const auto* current = grid.CurrentItem();
    float hr = current ? current->r * 0.65f : 0.10f;
    float hg = current ? current->g * 0.65f : 0.18f;
    float hb = current ? current->b * 0.65f : 0.26f;
    float hero_y = 58.0f;
    float hero_h = sh * 0.34f;
    comp.DrawRect(60.0f, hero_y, sw - 120.0f, hero_h, hr, hg, hb, 0.95f);

    if (!media.ActiveUri().empty()) {
        comp.DrawVideoFrame(60.0f, hero_y, sw - 120.0f, hero_h, 0.55f);
    }

    RenderSpatialVuMeters(comp, audio, sw - 470.0f, hero_y + 18.0f, 390.0f, 92.0f);

    if (current) {
        FontRenderer::DrawText(current->title, 96.0f, hero_y + 36.0f, 5.0f, 1.0f, 1.0f, 1.0f, 1.0f);
        FontRenderer::DrawText(current->subtitle, 96.0f, hero_y + 92.0f, 2.8f, 0.82f, 0.88f, 0.95f, 0.92f);
        FontRenderer::DrawText("OUT: " + audio.ActiveOutput().label + "   (-/+ VOL, O OUTPUT)",
                               96.0f, hero_y + hero_h - 42.0f, 2.0f, 0.70f, 0.95f, 0.78f, 0.90f);
    }

    if (!media.ActiveUri().empty()) {
        std::string status = std::string(media.IsPlaying() ? "HLS [" : "PAUSED [") +
                             media.HardwareBackend() + "]: " + media.ActiveUri() + " (F: FULLSCREEN)";
        float status_w = FontRenderer::MeasureWidth(status, 2.0f);
        FontRenderer::DrawText(status, sw - 96.0f - status_w, hero_y + hero_h - 42.0f, 2.0f, 0.25f, 0.95f, 0.55f, 1.0f);
    }

    const auto& shelves = grid.Shelves();
    float start_y = hero_y + hero_h + 48.0f;
    for (size_t s = 0; s < shelves.size(); ++s) {
        const auto& shelf = shelves[s];
        float shelf_y = start_y + static_cast<float>(s) * 235.0f;
        FontRenderer::DrawText(shelf.category, 80.0f, shelf_y - 30.0f, 2.6f, 0.80f, 0.85f, 0.92f, 0.90f);

        for (size_t i = 0; i < shelf.items.size(); ++i) {
            const auto& item = shelf.items[i];
            float base_w = 310.0f;
            float base_h = 165.0f;
            float w = base_w * item.focus_scale;
            float h = base_h * item.focus_scale;
            float x = 80.0f + static_cast<float>(i) * 350.0f - shelf.scroll_offset_x - (w - base_w) * 0.5f;
            float y = shelf_y - (h - base_h) * 0.5f;

            bool focused = (s == grid.ActiveShelfIndex() && i == shelf.active_index);
            comp.DrawRoundedCard(x, y, w, h, item.r, item.g, item.b, focused);
            FontRenderer::DrawText(item.title, x + 16.0f, y + h - 36.0f, 2.2f, 1.0f, 1.0f, 1.0f, 0.96f);
        }
    }

    RenderAudioOverlay(comp, audio, sw, sh);
    RenderControlCenter(comp, audio, sw, sh);
}

} // namespace btvos::ui
