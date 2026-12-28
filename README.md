# BriansSoftwareTVOS (`v1.0.0`)

Clean-room, open-source 10-foot living-room and smart-TV operating system shell engineered in **C++20** and licensed under **GNU AGPL-3.0-or-later**. Designed to run both as a hardware-accelerated desktop shell (macOS/Linux via SDL2 + OpenGL) and as a bare-metal `PID 1` appliance OS on ARM64/x86_64 set-top boxes (Linux DRM/KMS + GBM/EGL + `evdev`, zero X11/Wayland).

---

## Architecture

```mermaid
flowchart TD
    Input[D-Pad / GameController / Siri Touchpad / evdev] --> Router[InputRouter & Action Dispatcher]
    Router --> Grid[FocusGrid Spatial Navigation]
    Router --> UI[HomeShelf & Modal Apps]

    UI --> Flix[BriansFlix HLS Player: FFmpeg + VideoToolbox]
    UI --> Music[BriansStreamingMusic: 9.1.4 Spatial Visualizer]
    UI --> Games[BriansGameEngine: 10-Foot Arcade Launcher]
    UI --> BFSP[BriansFreeSpeechPlace: Live Channel Guide]
    UI --> Aerial[Aerial 4K: Orbital Telemetry Screensaver]
    UI --> Settings[System Settings & Control Center]

    Flix --> Comp[Compositor: OpenGL / DRM-KMS Texture Blit]
    UI --> Comp
    Settings <--> Config[ConfigStore: ~/.config/btvos/settings.conf]

    Flix --> Audio[SpatialAudio: 14-Ch 9.1.4 UDP/PCM Streamer]
    Music --> Audio
    Audio --> Surround[BriansWirelessSurroundSound / HDMI eARC]
```

---

## `v1.0.0` Feature Matrix

| Subsystem | Module / URI | Capabilities |
| :--- | :--- | :--- |
| **10-Foot Spatial Shell** | `FocusGrid` / `Compositor` | Spring-interpolated card scaling, parallax hero banner, crisp zero-dependency 5×7 bitmap glyph renderer, and live local clock. |
| **Video Streaming** | `BriansFlix` (`bflix://...`) | Multi-threaded `FFmpeg` (`libavformat`/`libavcodec`/`libswscale`) HLS `master.m3u8` decoder with Apple **VideoToolbox** hardware acceleration, PiP hero mode, and fullscreen HUD. |
| **Spatial Audio Engine** | `SpatialAudio` (`btvos-surround://...`) | Real-time 48 kHz 14-channel (`L, R, C, LFE, LS, RS, LRS, RRS, LTF, RTF, LTR, RTR, LW, RW`) `9.1.4` float32 UDP/PCM streamer, live 14-bar VU meter HUD, and sequential speaker sweep test tone. |
| **Lossless Music Stage** | `BriansStreamingMusic` (`bmusic://home`) | Fullscreen 14-channel real-time spatial spectrum analyzer synchronized with `BriansWirelessSurroundSound` and HDMI eARC outputs. |
| **Living Room Arcade** | `BriansGameEngine` (`bgame://launcher`) | Interactive 10-foot game library (`All Clowns`, `Psycho Town`, `Sandbox`) with direct POSIX `fork`/`exec` process launching. |
| **Broadcast Channel Guide** | `BriansFreeSpeechPlace` (`bfsp://feed`) | Two-pane electronic program guide (`CH 101`–`CH 105`) with live video preview pane and instant stream tuning. |
| **Aerial 4K Screensaver** | `btvos://aerial` | Automatic idle-triggered orbital telemetry starfield with configurable timeout (`15s`, `60s`, `180s`, `Off`) and instant wake-on-input. |
| **Control Center & Config** | `btvos://settings` / `M` Menu | Quick-access overlay with live network link detection (`getifaddrs`), speaker sweep test, sleep/shutdown controls, and persistent `~/.config/btvos/settings.conf`. |
| **Bare-Metal Appliance** | `DrmBackend` / `build_tvos_image.sh` | Native Linux DRM/KMS page-flipping + GBM/EGL + `/dev/input/event*` backend and reproducible QEMU ARM64 `initramfs` builder. |

---

## Keymap & Controller Mapping

| Action | Keyboard | GameController (`SDL2`) | Touchpad / Gesture |
| :--- | :--- | :--- | :--- |
| **Navigate Shelves / Menus** | `Up` / `Down` / `Left` / `Right` | `D-Pad` or `Left Analog Stick` | Touchpad Swipe (`Up`/`Down`/`Left`/`Right`) |
| **Select / Launch / Tune** | `Enter` | `A` / `Cross` or `Touchpad Click` | — |
| **Back / Exit Modal / PiP** | `Backspace` / `Esc` | `B` / `Circle` | — |
| **Play / Pause Stream** | `Space` | `Start` / `Options` | — |
| **Toggle Fullscreen Video** | `F` | `X` / `Square` | — |
| **Master Volume Down / Up** | `-` / `+` (`=`) | `L1` / `R1` (`Left/Right Shoulder`) | — |
| **Cycle Audio Output** | `O` | `Y` / `Triangle` | — |
| **System Control Center** | `M` | `Guide` / `Back` / `Select` | — |

---

## Build & Run

### 1. Desktop Preview Host (macOS / Linux via SDL2 + OpenGL)
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/btvos_shell
```

### 2. Bare-Metal Linux DRM/KMS + GBM/EGL Build
```bash
cmake -S . -B build-drm -DCMAKE_BUILD_TYPE=Release -DBTVOS_TARGET_DRM=ON
cmake --build build-drm -j
```

### 3. Standalone QEMU ARM64 Appliance Image
```bash
./scripts/build_tvos_image.sh
./build-appliance/run_qemu_arm64.sh
```

---

## License

Licensed under **GNU AGPL-3.0-or-later**. See [LICENSE](LICENSE) for full terms.
