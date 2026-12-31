# BriansSoftwareTVOS

An open-source living-room TV shell in C++20. It runs as an app on a Mac or Linux desktop, and as the only program on a set-top box, drawing straight to the screen through Linux DRM/KMS with no X11 or Wayland.

![Home screen](docs/home.png)

| App | What it does |
| --- | --- |
| **BriansFlix** | Plays the films on your [BriansFlix](https://github.com/bcroner/BriansFlix) server, with its posters. |
| **BriansMusic** | Plays your [BriansStreamingMusic](https://github.com/bcroner/BriansStreamingMusic) server track after track, with a meter for each of 14 channels. |
| **FreeSpeechPlace** | A channel guide (your own IPTV list, plus films and music) beside the [BriansFreeSpeechPlace](https://github.com/bcroner/BriansFreeSpeechPlace) feed. Each post's Ed25519 signature is checked on the TV. |
| **BriansGameEngine** | Starts [BriansGameEngine](https://github.com/bcroner/BriansGameEngine) scenes, or any other game you list. |
| **Aerial** | A screensaver. It comes on by itself when nothing is playing. |

## Run it

```sh
git clone --recursive https://github.com/bcroner/BriansSoftwareTVOS.git
cd BriansSoftwareTVOS

# Mac
brew install sdl2 ffmpeg openssl@3 pkg-config cmake
# Debian or Ubuntu
sudo apt install build-essential cmake pkg-config libsdl2-dev libgl1-mesa-dev libssl-dev \
  libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev

cmake -S . -B build
cmake --build build -j
./build/btvos_shell
```

`btvos_shell --open <address or file>` starts with something playing. FFmpeg 5.1 or newer is needed.

## Point it at your servers

Everything is in `~/.config/btvos/`. The shell writes `settings.conf` the first time it closes. Close it before editing.

```ini
flix_url=http://127.0.0.1:8400
music_url=http://127.0.0.1:8080
bfsp_url=http://127.0.0.1:8080
surround_hosts=127.0.0.1,192.168.1.91,239.255.9.14
```

- The music server and FreeSpeechPlace both use port 8080 unless told otherwise. To run both on one machine, start one elsewhere, for example `bfsp_node 8081`, and change its line here.
- BriansFlix answers only its own machine by default. For a TV elsewhere in the house, start it with `--host 0.0.0.0`.
- The Settings screen shows whether each server answers.

**Channels.** Save an ordinary IPTV playlist as `~/.config/btvos/channels.m3u`:

```
#EXTM3U
#EXTINF:-1 tvg-chno="7" group-title="News",Harbour Live
https://example.com/live.m3u8
```

**Games.** Scenes in `~/Documents/GitHub/BriansGameEngine` (`Sandbox/` and `Games/`) are found by themselves; set `BTVOS_GAME_ENGINE_DIR` if it is somewhere else. List anything else in `~/.config/btvos/games.conf`:

```
# id | title | genre | program | argument | argument ...
psychotown | Psycho Town | Open world | /opt/bge/BriansGamePlayer | /opt/games/psychotown.bge.json
```

## Controls

| Action | Keyboard | Gamepad |
| --- | --- | --- |
| Move; 10 seconds back or on while playing | Arrows | D-pad, left stick, or a touchpad swipe |
| Open, play, pause | Enter | A |
| Back | Backspace | B |
| Play or pause | Space | Start |
| Full screen or small | F | X |
| Volume | `-` `+` | L1 R1 |
| Next sound output | O | Y |
| Control Center: surround zones, speaker test, turn off | M | Guide or Select |
| Look for new titles | R | |

Media keys and TV remotes that act as keyboards work too. On a desktop, Esc goes back and then closes the shell.

## A watch as the remote

[BriansSoftwareWatchOS](https://github.com/bcroner/BriansSoftwareWatchOS) has a TV Remote app. On the TV, open Settings and turn on **Watch as a remote**; then open TV Remote on the watch. It finds the TV by itself, and shows what is playing.

There is no password: while this is on, anyone on your local network could work the TV. It uses UDP port 5556, and answers only private (home network) addresses. In `settings.conf` it is `watch_remote=1`.

## Sound

Choose the output with O:

- **Wireless surround 9.1.4** sends 14 channels of 48 kHz float PCM over your network to `btvos-surround-receiver`, one per room. Send to one address, or to the group `239.255.9.14` for every room at once.
- **HDMI / eARC 5.1** and **TV speakers 2.0** play on this machine.

A stream's own channels go to the matching speakers. Stereo stays stereo: nothing is invented to fill the rest. In a room with two speakers, the receiver folds all 14 channels down.

Start a room:

```sh
./build/btvos-surround-receiver 9140 239.255.9.14 "Living Room"
./deploy/install_macos_surround_node.sh "Living Room"      # at login, on a Mac
sudo ./deploy/install_surround_node.sh "Living Room"       # as a service, on Linux
```

Rooms appear in the Control Center within a second. Give each its own name.

## As a set-top box

**On an installed Debian or Ubuntu**, with no desktop running:

```sh
sudo apt install build-essential cmake pkg-config libdrm-dev libgbm-dev libegl-dev libgl1-mesa-dev libasound2-dev \
  libssl-dev libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev
sudo ./deploy/install_tvos_kiosk.sh
```

Settings are then in `/var/lib/btvos/.config/btvos/`.

**As an image that boots into the shell** and nothing else:

```sh
./scripts/build_tvos_image.sh arm64      # or amd64; needs Docker
./build-appliance/run_qemu.sh            # try it in a virtual machine
```

This makes a kernel (`vmlinuz`) and a root file system (`btvos-initramfs.cpio.gz`) for your boot loader. It runs from memory. To keep settings, add a disk or USB stick with a partition named `BTVOS`; the files go in its `btvos` folder. Kernel options: `btvos.open=<address>`, and a time zone such as `btvos.tz=PST8PDT,M3.2.0,M11.1.0`.

## Environment variables

| Name | What it does |
| --- | --- |
| `BTVOS_GAME_ENGINE_DIR` | Where BriansGameEngine is |
| `BTVOS_HWACCEL=off` | Decode video on the CPU, if VideoToolbox or VAAPI misbehaves |
| `BTVOS_ALSA_DEVICE` | ALSA device for the set-top box build, such as `hdmi:CARD=PCH,DEV=0` |
| `BTVOS_POWER_CMD` | What "Turn off" runs, such as `systemctl poweroff` |
| `BTVOS_RAW_NIC` | Linux, as root: look up servers with [BriansSoftwareNet](https://github.com/bcroner/BriansSoftwareNet)'s own TCP/IP on this network interface, which must have no address of its own. Port 80 only, and streams still use the system's network. |

## Not there yet

- Interactive films and games made by BriansFlix need its web player, so they are not listed.
- No subtitles, HDR output or Dolby decoding to height channels.
- The image has no Wi-Fi setup; use a cable.
- Games written for a desktop, BriansGamePlayer included, need X11 or Wayland. On the set-top box, list them in `games.conf` through a small compositor such as `cage`.
- The surround stream is not encrypted. Use it on a network you trust.

## Code

| Folder | What is in it |
| --- | --- |
| `src/ui` | Screens: `HomeShelf.cpp` decides, `HomeShelfRender.cpp` draws |
| `src/media` | Playback (`MediaEngine`), the clock that keeps picture and sound together (`AudioBus`), outputs |
| `src/net` | What the servers offer (`Catalog`), HTTP, the BriansSoftwareNet bridge |
| `src/core` | Drawing, input, settings, DRM/KMS |
| `tools` | The surround receiver |
| `tests` | `ctest --test-dir build`. `boot_image.sh` starts the image in QEMU. |

To release: change the version in `CMakeLists.txt`, describe it in `CHANGELOG.md`, and push a tag such as `v1.6.0`.

## License

[GNU AGPL 3.0 or later](LICENSE). If you run a changed version for other people over a network, you must offer them its source.
