// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/core/Compositor.hpp"
#include "btvos/core/ConfigStore.hpp"
#include "btvos/core/FocusGrid.hpp"
#include "btvos/core/InputRouter.hpp"
#include "btvos/media/MediaEngine.hpp"
#include "btvos/media/SpatialAudio.hpp"
#include "btvos/ui/HomeShelf.hpp"

#ifdef BTVOS_DRM_BACKEND
#include "btvos/core/DrmBackend.hpp"
#else
#include <SDL.h>
#endif

#include <chrono>
#include <iostream>
#include <vector>

namespace {

void DispatchAction(btvos::core::InputAction action,
                    btvos::core::FocusGrid& focus_grid,
                    btvos::media::MediaEngine& media_engine,
                    btvos::media::SpatialAudio& spatial_audio,
                    btvos::ui::HomeShelf& home_shelf,
                    bool& running) {
    if (action == btvos::core::InputAction::None) return;

    if (home_shelf.NotifyUserActivity()) {
        return;
    }

    if (action == btvos::core::InputAction::ToggleControlCenter) {
        home_shelf.ToggleControlCenter();
        return;
    }

    if (home_shelf.IsControlCenterOpen()) {
        btvos::core::NavDirection dir = btvos::core::NavDirection::Select;
        if (action == btvos::core::InputAction::NavUp) dir = btvos::core::NavDirection::Up;
        else if (action == btvos::core::InputAction::NavDown) dir = btvos::core::NavDirection::Down;
        else if (action == btvos::core::InputAction::NavLeft) dir = btvos::core::NavDirection::Left;
        else if (action == btvos::core::InputAction::NavRight) dir = btvos::core::NavDirection::Right;
        else if (action == btvos::core::InputAction::Back || action == btvos::core::InputAction::Quit) dir = btvos::core::NavDirection::Back;
        else if (action != btvos::core::InputAction::Select) return;

        bool shutdown = false;
        home_shelf.HandleControlCenterInput(dir, spatial_audio, shutdown);
        if (shutdown) running = false;
        return;
    }

    switch (action) {
        case btvos::core::InputAction::Quit:
            if (home_shelf.CloseModalScreen()) return;
            if (media_engine.IsFullscreen()) media_engine.SetFullscreen(false);
            else running = false;
            break;
        case btvos::core::InputAction::Back:
            if (home_shelf.CloseModalScreen()) return;
            if (media_engine.IsFullscreen()) media_engine.SetFullscreen(false);
            else media_engine.Stop();
            break;
        case btvos::core::InputAction::ToggleFullscreen:
            if (!media_engine.ActiveUri().empty()) {
                media_engine.SetFullscreen(!media_engine.IsFullscreen());
            }
            break;
        case btvos::core::InputAction::NavUp:
            if (!home_shelf.HandleScreenInput(btvos::core::NavDirection::Up, media_engine, spatial_audio)) {
                focus_grid.HandleInput(btvos::core::NavDirection::Up);
            }
            break;
        case btvos::core::InputAction::NavDown:
            if (!home_shelf.HandleScreenInput(btvos::core::NavDirection::Down, media_engine, spatial_audio)) {
                focus_grid.HandleInput(btvos::core::NavDirection::Down);
            }
            break;
        case btvos::core::InputAction::NavLeft:
            if (!home_shelf.HandleScreenInput(btvos::core::NavDirection::Left, media_engine, spatial_audio)) {
                focus_grid.HandleInput(btvos::core::NavDirection::Left);
            }
            break;
        case btvos::core::InputAction::NavRight:
            if (!home_shelf.HandleScreenInput(btvos::core::NavDirection::Right, media_engine, spatial_audio)) {
                focus_grid.HandleInput(btvos::core::NavDirection::Right);
            }
            break;
        case btvos::core::InputAction::PlayPause:
            media_engine.TogglePlayPause();
            break;
        case btvos::core::InputAction::VolumeUp:
            spatial_audio.AdjustVolume(0.05f);
            home_shelf.PersistConfig(spatial_audio);
            home_shelf.TriggerAudioOverlay();
            break;
        case btvos::core::InputAction::VolumeDown:
            spatial_audio.AdjustVolume(-0.05f);
            home_shelf.PersistConfig(spatial_audio);
            home_shelf.TriggerAudioOverlay();
            break;
        case btvos::core::InputAction::CycleAudioOutput:
            spatial_audio.CycleOutputDevice();
            home_shelf.PersistConfig(spatial_audio);
            home_shelf.TriggerAudioOverlay();
            break;
        case btvos::core::InputAction::Select:
            if (!home_shelf.HandleScreenInput(btvos::core::NavDirection::Select, media_engine, spatial_audio)) {
                if (const auto* item = focus_grid.CurrentItem()) {
                    std::cout << "[Shell] Selected: " << item->title << "\n";
                    home_shelf.OpenUri(item->action_uri, media_engine, spatial_audio);
                }
            }
            break;
        case btvos::core::InputAction::Refresh:
            home_shelf.HandleScreenInput(btvos::core::NavDirection::Refresh, media_engine, spatial_audio);
            break;
        case btvos::core::InputAction::ToggleControlCenter:
        case btvos::core::InputAction::None:
            break;
    }
}

} // namespace

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;

    btvos::core::Compositor compositor;
    btvos::core::FocusGrid focus_grid;
    btvos::media::MediaEngine media_engine;
    btvos::media::SpatialAudio spatial_audio;
    btvos::ui::HomeShelf home_shelf;

    auto saved_cfg = btvos::core::ConfigStore::Load();
    home_shelf.ApplyConfig(saved_cfg, spatial_audio);
    home_shelf.PopulateDefaults(focus_grid);

    std::vector<uint8_t> upload_rgba;
    int upload_w = 0;
    int upload_h = 0;
    bool running = true;
    auto last_time = std::chrono::steady_clock::now();

#ifdef BTVOS_DRM_BACKEND
    btvos::core::DrmBackend drm;
    if (!drm.Initialize("/dev/dri/card0")) {
        std::cerr << "[TVOS] DRM/KMS initialization failed.\n";
        return 1;
    }

    while (running) {
        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - last_time).count();
        last_time = now;

        btvos::core::InputAction act = btvos::core::InputAction::None;
        while ((act = drm.PollInput()) != btvos::core::InputAction::None) {
            DispatchAction(act, focus_grid, media_engine, spatial_audio, home_shelf, running);
        }

        focus_grid.Update(dt);
        home_shelf.Update(dt, media_engine.IsFullscreen() && media_engine.IsPlaying());
        if (media_engine.AcquireLatestFrame(upload_rgba, upload_w, upload_h)) {
            compositor.UploadVideoFrame(upload_rgba.data(), upload_w, upload_h);
        }

        int w = drm.Width();
        int h = drm.Height();
        compositor.BeginFrame(w, h);
        spatial_audio.SetActivePlayback(media_engine.IsPlaying() || spatial_audio.SweepChannel() >= 0);
        home_shelf.Render(compositor, focus_grid, media_engine, spatial_audio, w, h);
        compositor.EndFrame();
        drm.SwapBuffers();
    }
    drm.Shutdown();
#else
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
        return 1;
    }

    SDL_Window* window = SDL_CreateWindow(
        "BriansSoftwareTVOS v1.0.0 (10-Foot Living Room OS)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        1280, 720,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI
    );
    SDL_GLContext gl_ctx = SDL_GL_CreateContext(window);
    SDL_GL_SetSwapInterval(1);
    btvos::core::InputRouter input_router;

    while (running) {
        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - last_time).count();
        last_time = now;

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            DispatchAction(input_router.TranslateEvent(ev), focus_grid, media_engine, spatial_audio, home_shelf, running);
        }

        focus_grid.Update(dt);
        home_shelf.Update(dt, media_engine.IsFullscreen() && media_engine.IsPlaying());
        if (media_engine.AcquireLatestFrame(upload_rgba, upload_w, upload_h)) {
            compositor.UploadVideoFrame(upload_rgba.data(), upload_w, upload_h);
        }

        int w = 1280, h = 720;
        SDL_GL_GetDrawableSize(window, &w, &h);
        compositor.BeginFrame(w, h);
        spatial_audio.SetActivePlayback(media_engine.IsPlaying() || spatial_audio.SweepChannel() >= 0);
        home_shelf.Render(compositor, focus_grid, media_engine, spatial_audio, w, h);
        compositor.EndFrame();
        SDL_GL_SwapWindow(window);
    }

    SDL_GL_DeleteContext(gl_ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
#endif

    home_shelf.PersistConfig(spatial_audio);
    media_engine.Stop();
    spatial_audio.Stop();
    return 0;
}
