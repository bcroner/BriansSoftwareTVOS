// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "btvos/core/Compositor.hpp"
#include "btvos/core/ConfigStore.hpp"
#include "btvos/core/FocusGrid.hpp"
#include "btvos/media/MediaEngine.hpp"
#include "btvos/media/SpatialAudio.hpp"
#include <string>
#include <vector>

namespace btvos::ui {

enum class ActiveScreen { Home, Settings, MusicVisualizer, GameLauncher, Aerial };

struct GameEntry {
    std::string id;
    std::string title;
    std::string genre;
    std::string binary_path;
    float r{0.2f}, g{0.4f}, b{0.8f};
};

class HomeShelf {
public:
    void ApplyConfig(const core::TvSettings& cfg, media::SpatialAudio& audio);
    void PersistConfig(const media::SpatialAudio& audio) const;

    void PopulateDefaults(core::FocusGrid& grid);
    void OpenUri(const std::string& uri, media::MediaEngine& media, media::SpatialAudio& audio);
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
    void RenderSettingsScreen(core::Compositor& comp, const media::MediaEngine& media,
                              const media::SpatialAudio& audio, float sw, float sh);
    void RenderMusicVisualizer(core::Compositor& comp, const media::MediaEngine& media,
                               const media::SpatialAudio& audio, float sw, float sh);
    void RenderGameLauncher(core::Compositor& comp, float sw, float sh);
    void RenderAerialScreensaver(core::Compositor& comp, const media::SpatialAudio& audio, float sw, float sh);

    ActiveScreen active_screen_{ActiveScreen::Home};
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
};

} // namespace btvos::ui
