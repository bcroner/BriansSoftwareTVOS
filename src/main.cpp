// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/core/Compositor.hpp"
#include "btvos/core/FocusGrid.hpp"
#include "btvos/core/InputRouter.hpp"
#include "btvos/media/MediaEngine.hpp"
#include "btvos/media/SpatialAudio.hpp"
#include "btvos/ui/HomeShelf.hpp"

#include <SDL.h>
#include <iostream>
#include <vector>

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
        return 1;
    }

    SDL_Window* window = SDL_CreateWindow(
        "BriansSoftwareTVOS v0.5.0 (GameController + Siri Touchpad + Spatial Audio HUD)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        1280, 720,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI
    );
    SDL_GLContext gl_ctx = SDL_GL_CreateContext(window);
    SDL_GL_SetSwapInterval(1);

    btvos::core::Compositor compositor;
    btvos::core::FocusGrid focus_grid;
    btvos::core::InputRouter input_router;
    btvos::media::MediaEngine media_engine;
    btvos::media::SpatialAudio spatial_audio;
    btvos::ui::HomeShelf home_shelf;

    spatial_audio.BindWirelessSurroundTarget("btvos-surround://9.1.4-living-room");
    home_shelf.PopulateDefaults(focus_grid);

    std::vector<uint8_t> upload_rgba;
    int upload_w = 0;
    int upload_h = 0;

    bool running = true;
    uint64_t last_ticks = SDL_GetTicks64();

    while (running) {
        uint64_t now = SDL_GetTicks64();
        float dt = static_cast<float>(now - last_ticks) / 1000.0f;
        last_ticks = now;

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (input_router.TranslateEvent(ev)) {
                case btvos::core::InputAction::Quit:
                    if (media_engine.IsFullscreen()) media_engine.SetFullscreen(false);
                    else running = false;
                    break;
                case btvos::core::InputAction::Back:
                    if (media_engine.IsFullscreen()) media_engine.SetFullscreen(false);
                    else media_engine.Stop();
                    break;
                case btvos::core::InputAction::ToggleFullscreen:
                    if (!media_engine.ActiveUri().empty()) {
                        media_engine.SetFullscreen(!media_engine.IsFullscreen());
                    }
                    break;
                case btvos::core::InputAction::NavUp:
                    focus_grid.HandleInput(btvos::core::NavDirection::Up);
                    break;
                case btvos::core::InputAction::NavDown:
                    focus_grid.HandleInput(btvos::core::NavDirection::Down);
                    break;
                case btvos::core::InputAction::NavLeft:
                    focus_grid.HandleInput(btvos::core::NavDirection::Left);
                    break;
                case btvos::core::InputAction::NavRight:
                    focus_grid.HandleInput(btvos::core::NavDirection::Right);
                    break;
                case btvos::core::InputAction::PlayPause:
                    media_engine.TogglePlayPause();
                    break;
                case btvos::core::InputAction::VolumeUp:
                    spatial_audio.AdjustVolume(0.05f);
                    home_shelf.TriggerAudioOverlay();
                    break;
                case btvos::core::InputAction::VolumeDown:
                    spatial_audio.AdjustVolume(-0.05f);
                    home_shelf.TriggerAudioOverlay();
                    break;
                case btvos::core::InputAction::CycleAudioOutput:
                    spatial_audio.CycleOutputDevice();
                    home_shelf.TriggerAudioOverlay();
                    break;
                case btvos::core::InputAction::Select:
                    if (const auto* item = focus_grid.CurrentItem()) {
                        std::cout << "[Shell] Selected: " << item->title << "\n";
                        media_engine.OpenStream(item->action_uri);
                    }
                    break;
                case btvos::core::InputAction::None:
                    break;
            }
        }

        focus_grid.Update(dt);
        home_shelf.Update(dt);

        if (media_engine.AcquireLatestFrame(upload_rgba, upload_w, upload_h)) {
            compositor.UploadVideoFrame(upload_rgba.data(), upload_w, upload_h);
        }

        int w = 1280, h = 720;
        SDL_GL_GetDrawableSize(window, &w, &h);
        compositor.BeginFrame(w, h);
        spatial_audio.SetActivePlayback(media_engine.IsPlaying());
        home_shelf.Render(compositor, focus_grid, media_engine, spatial_audio, w, h);
        compositor.EndFrame();
        SDL_GL_SwapWindow(window);
    }

    media_engine.Stop();
    spatial_audio.Stop();
    SDL_GL_DeleteContext(gl_ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
