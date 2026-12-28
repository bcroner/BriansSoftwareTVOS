# BriansSoftwareTVOS

Clean-room, open-source 10-foot smart-TV and living-room operating system shell licensed under **GNU AGPL-3.0-or-later**.

## Architecture
```mermaid
flowchart TD
    Remote[D-Pad / Gamepad / Siri-Style Remote] --> FocusGrid[FocusGrid Spatial Navigation]
    FocusGrid --> HomeShelf[10-Foot Hero & App Shelves]
    HomeShelf --> Compositor[Compositor: OpenGL / DRM-KMS]
    HomeShelf --> MediaEngine[MediaEngine: BriansFlix HLS]
    MediaEngine --> SpatialAudio[SpatialAudio: BriansWirelessSurroundSound 9.1.4]
```

## Build & Run (macOS / Linux)
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/btvos_shell
```
