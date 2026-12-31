# Changes

## 1.6.0

- A watch running BriansSoftwareWatchOS can be the remote, once Settings allows it.

## 1.5.0

**Works now, and did not before**
- Films, music and channels play their own sound. The shell used to send generated tones to the speakers whatever was playing.
- Picture and sound share one clock, and films run at their own speed. Seeking, progress and running times are new.
- The apps talk to the real servers: BriansFlix's library and posters, the music server's tracks and artwork, and the FreeSpeechPlace feed. The old addresses did not exist on any of them.
- A stream that cannot be opened says why, instead of showing a moving test pattern.
- FreeSpeechPlace posts are marked "signed" only after their Ed25519 signature has been checked.
- The HDMI and TV speaker outputs play sound. They used to go to the network like the first one.
- Games start with their scene file. BriansGamePlayer never had the `--game` option that was passed to it.
- The bootable image boots. Its script was cut off, and left out Mesa's drivers and the kernel modules for the screen. Settings can be kept on a disk.
- The BriansSoftwareNet bridge carries traffic, when asked to with `BTVOS_RAW_NIC`.
- Surround sound can be sent from a Mac. Packets were larger than macOS allows; they now fit an Ethernet frame. Receivers of any version can play them.

**Fixed**
- The screen is laid out for any size. At 4K everything was tiny, and at 720p the second row was cut off.
- `[ ] < > | % , ' ! ?` and others were missing from the font. Accented letters lose their accent instead of vanishing.
- On DRM/KMS: a failed page flip no longer freezes the shell, a wrong pixel format is no longer picked, D-pads and sticks work, and devices plugged in later are noticed.
- "Turn off" turns a set-top box off. It used to restart the shell.
- The receiver evens out network jitter, keeps to one sender, and no longer fills its log.

**Changed**
- Settings has a working screen mode, saved as `display_mode`. `resolution_idx`, which did nothing, is ignored.
- New files: `channels.m3u` and `games.conf`.
- Builds need `libswresample`; `libcrypto` is optional. The 1.2.0 binaries are gone from the repository, and remain under Releases.
