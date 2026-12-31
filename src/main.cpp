// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TvosNetBridge.hpp"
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

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <thread>

namespace {

using namespace btvos;

volatile std::sig_atomic_t g_stop = 0;
void OnSignal(int) { g_stop = 1; }

struct Shell {
    core::FocusGrid grid;
    media::SpatialAudio audio;
    media::MediaEngine media{audio.Bus()}; // after audio, so that it is gone before the bus is
    ui::HomeShelf home{grid, media, audio};
    core::Compositor comp;
    media::VideoFrame frame;
    std::chrono::steady_clock::time_point last{std::chrono::steady_clock::now()};

    void Frame(int width, int height) {
        const auto now = std::chrono::steady_clock::now();
        // After a stall (a game, a closed lid) carry on from here instead of leaping ahead.
        const float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.25f);
        last = now;
        media.SetMaxFrameSize(width, height);
        comp.BeginFrame(width, height);
        home.ServeRemote();
        home.Update(dt, comp.Width());
        if (media.AcquireLatestFrame(frame)) comp.UploadVideoFrame(frame.rgba.data(), frame.width, frame.height, frame.aspect);
        else if (!media.HasMedia() || media.State() == media::PlaybackState::Opening) comp.DropVideoFrame();
        home.Render(comp);
        comp.EndFrame();
    }
};

#ifdef BTVOS_DRM_BACKEND
int RunScreen(Shell& shell) {
    static constexpr int kModes[core::kDisplayModeCount][2] = {{0, 0}, {1920, 1080}, {1280, 720}};
    core::DrmBackend drm;
    const int* want = kModes[shell.home.DisplayMode()];
    if (!drm.Initialize(want[0], want[1])) return 1;
    int failures = 0;
    while (!g_stop) {
        if (shell.home.GameRunning()) {
            drm.Suspend();
            while (shell.home.GameRunning() && !g_stop) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                shell.home.ServeRemote(); // only to say that a game is running
                shell.home.Update(0.1f, shell.comp.Width());
            }
            drm.Resume();
        }
        for (core::InputAction act; (act = drm.PollInput()) != core::InputAction::None;) {
            shell.home.Handle(act); // there is no desktop to go back to, so only "Turn off" leaves
            if (shell.home.GameRunning()) break;
        }
        if (shell.home.ShutdownRequested()) break;
        shell.Frame(drm.Width(), drm.Height());
        if (drm.SwapBuffers()) {
            failures = 0;
        } else {
            if (++failures == 100) std::cerr << "[TVOS] The screen is not accepting frames\n";
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
    return 0;
}
#else
void ApplyDisplayMode(SDL_Window* window, size_t mode) {
    SDL_SetWindowFullscreen(window, mode == 0 ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    if (mode == 0) return;
    SDL_SetWindowSize(window, mode == 1 ? 1920 : 1280, mode == 1 ? 1080 : 720);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
}

int RunScreen(Shell& shell) {
    SDL_Window* window = SDL_CreateWindow("BriansSoftwareTVOS " BTVOS_VERSION, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                          1280, 720, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_GLContext gl = window ? SDL_GL_CreateContext(window) : nullptr;
    if (!gl) {
        std::cerr << "[TVOS] No OpenGL window: " << SDL_GetError() << "\n";
        if (window) SDL_DestroyWindow(window);
        return 1;
    }
    const bool vsync = SDL_GL_SetSwapInterval(1) == 0;
    size_t mode = core::kDefaultDisplayMode;
    {
        core::InputRouter input;
        bool running = true;
        while (running && !g_stop) {
            const auto started = std::chrono::steady_clock::now();
            if (shell.home.DisplayMode() != mode) ApplyDisplayMode(window, mode = shell.home.DisplayMode());
            SDL_Event ev;
            while (running && SDL_PollEvent(&ev)) {
                const core::InputAction action = input.TranslateEvent(ev);
                // Controllers reach us even while a game is in front.
                if (shell.home.GameRunning() && action != core::InputAction::Quit) continue;
                running = shell.home.Handle(action);
            }
            int w = 0, h = 0;
            SDL_GL_GetDrawableSize(window, &w, &h);
            shell.Frame(w, h);
            if (shell.home.ShutdownRequested()) running = false; // chosen from the watch
            SDL_GL_SwapWindow(window);
            // Hidden windows and some drivers do not wait for the screen.
            const bool hidden = SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN);
            if (!vsync || hidden) std::this_thread::sleep_until(started + std::chrono::milliseconds(hidden ? 50 : 16));
        }
    }
    SDL_GL_DeleteContext(gl);
    SDL_DestroyWindow(window);
    return 0;
}
#endif

int Usage(const char* name, int code) {
    (code ? std::cerr : std::cout)
        << "Usage: " << name << " [--open URI] [--version] [--help]\n"
        << "  --open URI   start with a stream or file playing, or on a screen:\n"
        << "               bmusic://home  bfsp://feed  bgame://launcher  btvos://settings  btvos://aerial\n";
    return code;
}

} // namespace

int main(int argc, char** argv) {
    std::string open;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--version") {
            std::cout << "BriansSoftwareTVOS " BTVOS_VERSION "\n";
            return 0;
        }
        if (arg == "--help" || arg == "-h") return Usage(argv[0], 0);
        if (arg == "--open" && i + 1 < argc) open = argv[++i];
        else return Usage(argv[0], 2);
    }
    std::signal(SIGINT, OnSignal);
    std::signal(SIGTERM, OnSignal);
    std::signal(SIGPIPE, SIG_IGN);

#ifndef BTVOS_DRM_BACKEND
    // SDL starts and stops while there is only one thread.
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::cerr << "[TVOS] SDL: " << SDL_GetError() << "\n";
        return 1;
    }
    SDL_InitSubSystem(SDL_INIT_AUDIO); // without sound hardware, the network outputs still work
#endif
    net_bridge_init();
    int code;
    bool turn_off;
    {
        Shell shell;
        shell.home.ApplyConfig(core::ConfigStore::Load());
        if (!open.empty()) shell.home.OpenUri(open);
        code = RunScreen(shell);
        turn_off = shell.home.ShutdownRequested();
        shell.home.PersistConfig();
        shell.media.Stop();
        shell.audio.Stop();
    }
    net_bridge_shutdown();
#ifndef BTVOS_DRM_BACKEND
    SDL_Quit();
#endif
    // On a set-top box the service sets this, for example to "systemctl poweroff".
    if (const char* command = std::getenv("BTVOS_POWER_CMD"); turn_off && command && *command) {
        if (std::system(command) != 0) std::cerr << "[TVOS] Failed: " << command << "\n";
    }
    return code;
}
