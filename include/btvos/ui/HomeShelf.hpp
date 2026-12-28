// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "btvos/core/Compositor.hpp"
#include "btvos/core/ConfigStore.hpp"
#include "btvos/core/FocusGrid.hpp"
#include "btvos/media/MediaEngine.hpp"
#include "btvos/media/SpatialAudio.hpp"
#include "btvos/net/BfspFeedClient.hpp"
#include <string>
#include <vector>

namespace btvos::ui {

enum class ActiveScreen { Home, Settings, MusicVisualizer, GameLauncher, Aerial, FreeSpeechGuide };

struct GameEntry {
    std::string id;
    std::string title;
    std::string genre;
    std::string binary_path;
    float r{0.2f}, g{0.4f}, b{0.8f};
};

struct BroadcastChannel {
    std::string number;
    std::string name;
    std::string program;
    std::string category;
    std::string stream_uri;
    float r{0.2f}, g{0.3f}, b{0.4f};
};

class HomeShelf {
public:
    void ApplyConfig(const core::TvSettings& cfg, media::SpatialAudio& audio);
    void PersistConfig(const media::SpatialAudio& audio) const;

    void PopulateDefaults(core::FocusGrid& grid);
    void OpenUri(const std::string& uri, media::MediaEngine& media, media::SpatialAudio& audio);
    void ToggleControlCenter();
    bool IsControlCenterOpen() const { return control_center_open_; }
    bool HandleControlCenterInput(core::NavDirection dir, media::SpatialAudio& audio, bool& out_shutdown);
    bool HandleScreenInput(core::NavDirection dir, media::MediaEngine& media, media::SpatialAudio& audio);
    bool CloseModalScreen();
    bool NotifyUserActivity();

    ActiveScreen CurrentScreen() const { return active_screen_; }
    void TriggerAudioOverlay(float duration_sec = 2.6f);
    void Update(float dt, bool suppress_idle);
    void Render(core::Compositor& comp, const core::FocusGrid& grid,
                const media::MediaEngine& media, const media::SpatialAudio& audio,
                int screen_w, int screen_h);

private:
    void LaunchExternalGame(const GameEntry& game);
    void RenderSpatialVuMeters(core::Compositor& comp, const media::SpatialAudio& audio,
                               float x, float y, float w, float h);
    void RenderAudioOverlay(core::Compositor& comp, const media::SpatialAudio& audio,
                            float screen_w, float screen_h);
    void RenderControlCenter(core::Compositor& comp, const media::SpatialAudio& audio,
                             float screen_w, float screen_h);
    void RenderSettingsScreen(core::Compositor& comp, const media::MediaEngine& media,
                              const media::SpatialAudio& audio, float sw, float sh);
    void RenderMusicVisualizer(core::Compositor& comp, const media::MediaEngine& media,
                               const media::SpatialAudio& audio, float sw, float sh);
    void RenderGameLauncher(core::Compositor& comp, float sw, float sh);
    void RenderAerialScreensaver(core::Compositor& comp, const media::SpatialAudio& audio, float sw, float sh);
    void RenderFreeSpeechGuide(core::Compositor& comp, const media::MediaEngine& media,
                               const media::SpatialAudio& audio, float sw, float sh);

    ActiveScreen active_screen_{ActiveScreen::Home};
    bool control_center_open_{false};
    size_t control_center_row_{0};
    size_t selected_zone_idx_{0};
    std::string network_status_{"CHECKING..."};

    float audio_overlay_timer_{0.0f};
    float anim_time_{0.0f};
    float idle_timer_{0.0f};

    size_t settings_row_{0};
    size_t resolution_idx_{0};
    size_t host_idx_{0};
    size_t aerial_timeout_idx_{1};
    uint16_t udp_port_{9140};

    std::vector<GameEntry> games_;
    size_t selected_game_{0};
    std::string game_launch_status_;

    std::vector<BroadcastChannel> channels_;
    size_t selected_channel_{0};
    net::BfspFeedClient bfsp_client_{"127.0.0.1", 8080};
};

} // namespace btvos::ui
