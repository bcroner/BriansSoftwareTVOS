// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "btvos/core/Compositor.hpp"
#include "btvos/core/ConfigStore.hpp"
#include "btvos/core/FocusGrid.hpp"
#include "btvos/core/InputRouter.hpp"
#include "btvos/core/Library.hpp"
#include "btvos/media/ImageLoader.hpp"
#include "btvos/media/MediaEngine.hpp"
#include "btvos/media/SpatialAudio.hpp"
#include "btvos/net/Catalog.hpp"
#include "btvos/net/WatchRemote.hpp"
#include <string>
#include <sys/types.h>
#include <vector>

namespace btvos::ui {

enum class ActiveScreen { Home, Settings, Music, Games, Aerial, Guide };

// Every screen of the shell: what is shown, what is selected, and what a press does.
class HomeShelf {
public:
    HomeShelf(core::FocusGrid& grid, media::MediaEngine& media, media::SpatialAudio& audio);
    ~HomeShelf();
    HomeShelf(const HomeShelf&) = delete;
    HomeShelf& operator=(const HomeShelf&) = delete;

    void ApplyConfig(const core::TvSettings& cfg);
    void PersistConfig() const;

    void OpenUri(const std::string& uri);
    // One press. False when the press asks to leave the shell.
    bool Handle(core::InputAction action);
    // Turns the watch remote on or off as the settings say, and does what it asks. Call every frame.
    void ServeRemote();
    bool RemoteRunning() const { return remote_.Running(); }
    void Update(float dt, float canvas_width);
    void Render(core::Compositor& comp);
    void ShowMessage(const std::string& text, float seconds = 5.0f);

    ActiveScreen Screen() const { return screen_; }
    bool ControlCenterOpen() const { return control_center_open_; }
    size_t DisplayMode() const { return settings_.display_mode; }
    bool ShutdownRequested() const { return shutdown_requested_; }
    // While a game runs, it has the screen, the sound and the input.
    bool GameRunning() const { return game_pid_ > 0; }

private:
    using Nav = core::NavDirection;

    bool HandleBack();
    void HandleNav(Nav dir);
    void HandleControlCenter(Nav dir);
    void HandleGuide(Nav dir);
    void HandleMusic(Nav dir);
    void HandleGames(Nav dir);
    void HandleSettings(Nav dir);
    void HandlePlayer(Nav dir);

    void TakeCatalog();
    void RebuildGuide();
    void RebuildShelves();
    void PlayItem(const net::MediaItem& item, bool fullscreen);
    void PlayTrackAt(size_t index);
    void WatchPlayback();
    void LaunchGame(const core::GameEntry& game);
    void WatchGame();
    std::vector<std::string> ZoneNames() const;

    bool Picture(core::Compositor& comp, const std::string& url, float x, float y, float w, float h, float alpha);
    void RenderHeader(core::Compositor& comp);
    void RenderHome(core::Compositor& comp);
    void RenderPlayer(core::Compositor& comp);
    void RenderProgress(core::Compositor& comp, float x, float y, float w);
    void RenderMeters(core::Compositor& comp, float x, float y, float w, float h, float label_scale);
    void RenderSettings(core::Compositor& comp);
    void RenderMusic(core::Compositor& comp);
    void RenderGames(core::Compositor& comp);
    void RenderAerial(core::Compositor& comp);
    void RenderGuide(core::Compositor& comp);
    void RenderVolume(core::Compositor& comp);
    void RenderControlCenter(core::Compositor& comp);
    void RenderMessage(core::Compositor& comp);

    core::FocusGrid& grid_;
    media::MediaEngine& media_;
    media::SpatialAudio& audio_;
    net::Catalog catalog_;
    net::CatalogSnapshot shown_;
    media::ImageLoader images_;
    core::TvSettings settings_;
    net::WatchRemote remote_;

    ActiveScreen screen_{ActiveScreen::Home};
    bool control_center_open_{false};
    bool shutdown_requested_{false};
    size_t control_row_{0};
    std::string control_zone_{"ALL"};
    size_t settings_row_{0};
    std::string network_status_;

    float anim_time_{0.0f};
    float idle_timer_{0.0f};
    float volume_timer_{0.0f};
    float hud_timer_{0.0f};
    float message_timer_{0.0f};
    std::string message_;

    std::vector<core::GameEntry> games_;
    size_t selected_game_{0};
    pid_t game_pid_{-1};
    std::string game_title_;
    bool resume_after_game_{false};

    std::vector<core::Channel> own_channels_;
    std::vector<core::Channel> guide_;
    size_t selected_channel_{0};
    size_t first_post_{0};

    size_t selected_track_{0};
    std::string playing_track_; // set while music is queued
    bool failure_reported_{false};
};

} // namespace btvos::ui
