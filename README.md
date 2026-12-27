# wayclassic

**Waydroid-inspired Linux container runner for classic ARM Android firmwares (2.3–11).**

Run classic Android ROMs — TouchWiz, HTC Sense, MIUI, Xperia, AOSP — directly on Linux using your host kernel's real `binderfs`, `overlayfs`, user-mode `qemu-arm`, and a native SDL2 display window forced onto Intel/AMD Mesa iGPU (bypassing NVIDIA bugs).

## Architecture

- **Real Linux Kernel `binderfs`**: isolated `/dev/binder` per container via `mount -t binder` + `BINDER_CTL_ADD` (Android 5.0+); lightweight 32-bit binder bridge for Android 2.3–4.4.
- **Instant Snapshots via `overlayfs`**: guest `/system` stays immutable read-only; `/data` and runtime edits live in an upper layer with instant snapshot & rollback.
- **User-mode ARM Translation (`qemu-arm`)**: no full VM, no kernel emulation, no MMU overhead — classic Android 2.3–7.x runs fast on modern x86_64 Linux CPUs.
- **Native SDL2 Display (`wayclassic-display`)**: mmap-backed `fb0` viewer (60 FPS) with Wayland/Mesa Iris iGPU preference + mouse/touch & keyboard input (`Esc`=Back, `Home`=Home, `F12`=Power).
- **Firmware Importer**: supports CWM/TWRP ZIPs, Android sparse/raw `system.img`, `.new.dat.br`, `build.prop` skin detection, and `init.rc` service parsing.

## Quick Start

```bash
make all                          # Build Rust CLI, SDL2 display, and ARMv7 guest shims
./target/release/wayclassic doctor
./target/release/wayclassic import /path/to/rom.zip
./target/release/wayclassic list
./target/release/wayclassic run <id>
./target/release/wayclassic install <id> /path/to/app.apk
./target/release/wayclassic snapshot <id> clean-boot
```

## Requirements

- Linux kernel with `binder` (`binderfs`) and `overlay` (`overlayfs`)
- `qemu-arm` (`qemu-user`), `SDL2`, `debugfs` (`e2fsprogs`), `brotli`, `unzip`
- Rust (`cargo`) + `gcc` (optional: Android NDK to rebuild ARMv7 guest shims)

## License

GPL-3.0-or-later
