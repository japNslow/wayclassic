# wayclassic

**[🇬🇧 English](README.md) · [🇷🇺 Русский](README.ru.md)**

**Waydroid-inspired Linux container runner for classic ARM Android firmwares (2.3–11).**

Run classic Android ROMs — Sony Xperia UI, HTC Sense, Samsung TouchWiz, MIUI, AOSP — directly on Linux using unprivileged `unshare`, `overlayfs`, user-mode `qemu-arm`/`qemu-aarch64`, and a native SDL2 display forced onto Intel/AMD Mesa iGPU (bypassing NVIDIA bugs).

## Tested ROMs & Stability Ranking

| Tier | Firmware | Android | Experience |
| --- | --- | --- | --- |
| 🥇 **Most stable & smooth** | **Sony Xperia T (`LT30p`, Xperia UI)** | Android 4.1.2 (API 16) | Smooth ~8s boot (`SONY → XPERIA → wave`), 0 FATAL crashes, PipeWire audio, SIM/SMS/calls, `H+` + `NXDOMAIN`, `0°/270°/90°` accelerometer rotation, YouTube 2012, VK 3.0, clean power-off |
| 🥈 **Smooth & accelerated (API 19)** | **Samsung Galaxy S3 Neo (`GT-I9301I`, TouchWiz)** | Android 4.4.2 (API 19) | Hardware Intel/AMD Mesa EGL (no `llvmpipe`) + native x86_64 HWC 1.2 compositor: very smooth lockscreen swipe animation, smooth app-open & 55 FPS drawer animations, translucent status bar, 0 startup crashes, audio, SIM, `H+`, `shutdown.qmg`; **widgets/gadgets can still occasionally trigger a black artifact** |
| 🥉 **Fast retro 2011** | **HTC Desire (HTC Sense 2.1)** | Android 2.3.3 (API 10) | Snappy Rosie home, audio (`/dev/eac`), auto-active `LatinIME` keyboard, SIM/calls, `H`, YouTube 2011 & Twitter 2.1.2, sleep/wake & shutdown; occasional `SystemUI` restarts and legacy Android 2.3 TLS |

| 🥇 Sony Xperia T (4.1.2) | 🥈 Samsung S3 Neo (4.4.2) | 🥉 HTC Desire (2.3.3) |
| :---: | :---: | :---: |
| ![Sony Xperia T Android 4.1.2](docs/screenshots/xperia412.png) | ![Samsung Galaxy S3 Neo Android 4.4.2](docs/screenshots/tw442.png) | ![HTC Desire Android 2.3.3](docs/screenshots/htc23.png) |

> See [README.ru.md](README.ru.md) for the full Russian breakdown of working features and current limitations.

## Architecture

- **Real Linux Kernel `binderfs`**: isolated `/dev/binder` per container via `mount -t binder` + `BINDER_CTL_ADD` (Android 5.0+); lightweight 32-bit binder bridge for Android 2.3–4.4.
- **Instant Snapshots via `overlayfs`**: guest `/system` stays immutable read-only; `/data` and runtime edits live in an upper layer with instant snapshot & rollback.
- **User-mode ARM Translation (`qemu-arm`)**: no full VM, no kernel emulation, no MMU overhead — classic Android 2.3–7.x runs fast on modern x86_64 Linux CPUs.
- **Native SDL2 Display (`wayclassic-display`)**: mmap-backed `fb0` viewer (60 FPS) with Wayland/Mesa Iris iGPU preference + mouse/touch & keyboard input (`Esc`=Back, `Home`=Home, `F10`/`F11`=Volume down/up, `F12`=Power).
- **32-bit Android App & Service Runner**: Bionic `/dev/__properties__` (`v1`/`v2`), lightweight `binder32` (Binder v7) bridge for Android 2.3–4.4, plus `wayclassic shell` and `wayclassic app` for launching 32-bit APKs / Dalvik classes.
- **Basic 64-bit (`arm64-v8a`) Support**: automatic per-ELF 32/64-bit detection (`qemu-aarch64` for 64-bit binaries + `qemu-arm` for 32-bit binaries), dual-arch NDK guest shims (`arm` + `arm64`), and real Linux kernel `binderfs` (`binder`, `hwbinder`, `vndbinder`).
- **Firmware Importer (ported from [AEmulator](https://github.com/uxazu/aemulator))**: CWM/TWRP ZIPs (`system/` + `updater-script` symlinks/perms), Block-OTA `*.new.dat(.br)` + `*.transfer.list` (`system`/`vendor`/`product`/`system_ext`/`odm`), `boot.img` ramdisk (`ANDROID!`/MTK/`cpio`), Samsung Odin `.tar`/`.tar.md5`, and sparse/raw `.img`.

## Quick Start

```bash
make all                                   # Build Rust CLI, SDL2 display, and ARM32 + ARM64 guest shims
./target/release/wayclassic doctor
./target/release/wayclassic import /path/to/rom.zip
./target/release/wayclassic list
./target/release/wayclassic run <id>
./target/release/wayclassic shell <id> /system/bin/getprop
./target/release/wayclassic app <id> /path/to/app.apk
./target/release/wayclassic snapshot <id> clean-boot
```

## Record the phone screen with internal sound

Press **F9** in the phone window to start or stop recording, or use the recording
button in the `--panel` remote. The window title shows **● REC**. Closing the
window normally finishes the MP4. Wait for the terminal's saved message before
moving it. Requires Python 3.9+ and FFmpeg with AAC, MPEG-4 Part 2 and libx264.

```bash
wayclassic record tw442 start
wayclassic record tw442 stop
```

Files appear on the host in
`~/.local/share/wayclassic/images/<id>/shared/Movies/ScreenRecorder/`
(or under `$WAYCLASSIC_HOME/images/<id>/shared/Movies/ScreenRecorder/`).
Playback and recordings share a stereo-linked leveler. Quiet effects get up to
18 dB of gain, loud peaks are limited, and mute stays silent. To use the original
levels, launch with `WAYCLASSIC_LEVEL=0 wayclassic run tw442`.
The recorder reads the native framebuffer and the phone's SDL playback stream.
Window resizing, host notifications, the remote, desktop audio and microphone
are excluded. A blanked display records black and silence is preserved.

| Profile | Native size on tested image | Video target | Audio target |
| --- | --- | --- | --- |
| API ≤ 13 (htc23) | 480×800 | MPEG-4 Part 2, 15 fps, 1.1 Mbps | AAC mono, 64 kbps |
| API ≥ 14 (tw442) | 720×1280 | H.264 Baseline, 24 fps, 3 Mbps | AAC stereo, 96 kbps |

These are era-inspired settings. Encoding runs on the host. Run `make test-record`
with ffprobe installed to check both profiles using a virtual SDL device.

## Testing audio, calls and wake

Build with the Android NDK installed so `make all` refreshes the guest libraries.
Existing imports pick up the libraries and key layout on the next launch.

```bash
wayclassic run tw442 --panel    # or htc23
wayclassic call tw442 5550101   # from a second terminal
wayclassic hangup tw442
```

- Unlock the phone and press **F11** if it is in vibrate mode. **F10** lowers the volume.
  The runtime preserves Android's ringer setting. The terminal prints the SDL driver
  and a stream line when the guest sends PCM.
- Press **F12** once to sleep and again to wake. Swipe to unlock and check that
  touch input works. The panel sends the same power key.
- The panel can also answer or end virtual calls. The modem simulates call
  states locally. It does not connect to a carrier or capture host microphone audio.
- `make test` runs the Rust suite and native tests for the HAL and Binder buffer lifetime.
  With `-v`, the Android log stream starts at the current boot.

## Credits

ZIP/OTA firmware extraction (`transfer.list`, `boot.img` ramdisk, `updater-script`) and Android Bionic `PropArea` format are ported to Rust from **[AEmulator](https://github.com/uxazu/aemulator)** (GPL-3.0, based on **[SENSES](https://github.com/Istratii-tech/SENSES)**). See [CREDITS.md](CREDITS.md) for full details.

## Requirements

- Linux kernel with `binder` (`binderfs`) and `overlay` (`overlayfs`)
- `qemu-arm` (`qemu-user`), `SDL2`, `debugfs` (`e2fsprogs`), `brotli`, `unzip`
- Rust (`cargo`) + `gcc` (optional: Android NDK to rebuild ARMv7 guest shims)

## License

GPL-3.0-or-later
