# wayclassic

**Waydroid-inspired Linux container runner for classic ARM Android firmwares (2.3–11).**

Run classic Android ROMs — TouchWiz, HTC Sense, MIUI, Xperia, AOSP — directly on Linux using your host kernel's real `binderfs`, `overlayfs`, user-mode `qemu-arm`, and a native SDL2 display window forced onto Intel/AMD Mesa iGPU (bypassing NVIDIA bugs).

## Architecture

- **Real Linux Kernel `binderfs`**: isolated `/dev/binder` per container via `mount -t binder` + `BINDER_CTL_ADD` (Android 5.0+); lightweight 32-bit binder bridge for Android 2.3–4.4.
- **Instant Snapshots via `overlayfs`**: guest `/system` stays immutable read-only; `/data` and runtime edits live in an upper layer with instant snapshot & rollback.
- **User-mode ARM Translation (`qemu-arm`)**: no full VM, no kernel emulation, no MMU overhead — classic Android 2.3–7.x runs fast on modern x86_64 Linux CPUs.
- **Native SDL2 Display (`wayclassic-display`)**: mmap-backed `fb0` viewer (60 FPS) with Wayland/Mesa Iris iGPU preference + mouse/touch & keyboard input (`Esc`=Back, `Home`=Home, `F12`=Power).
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

## Credits

ZIP/OTA firmware extraction (`transfer.list`, `boot.img` ramdisk, `updater-script`) and Android Bionic `PropArea` format are ported to Rust from **[AEmulator](https://github.com/uxazu/aemulator)** (GPL-3.0, based on **[SENSES](https://github.com/Istratii-tech/SENSES)**). See [CREDITS.md](CREDITS.md) for full details.

## Requirements

- Linux kernel with `binder` (`binderfs`) and `overlay` (`overlayfs`)
- `qemu-arm` (`qemu-user`), `SDL2`, `debugfs` (`e2fsprogs`), `brotli`, `unzip`
- Rust (`cargo`) + `gcc` (optional: Android NDK to rebuild ARMv7 guest shims)

## License

GPL-3.0-or-later
