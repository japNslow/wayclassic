# Credits & Acknowledgements

`wayclassic` is licensed under **GPL-3.0-or-later**.

## Borrowed & Ported Algorithms

The following components in `wayclassic` were ported to Rust and adapted from **[AEmulator](https://github.com/uxazu/aemulator)** (by `uxazu`, GPL-3.0), which itself builds upon the original **[SENSES emulator](https://github.com/Istratii-tech/SENSES)** (by `Istratii-tech`):

- **ZIP & Block-OTA Firmware Extraction** (`src/importer/transfer_list.rs`, `src/importer/updater_script.rs`, `src/importer/mod.rs`):
  - Multi-format Recovery ZIP detection (CWM/TWRP `system/`, wrapper folder stripping, embedded `.img` / Odin `.tar.md5`),
  - Block-OTA `*.transfer.list` + `*.new.dat` / `*.new.dat.br` sparse reconstruction (`system`, `vendor`, `product`, `system_ext`, `odm`),
  - `META-INF/com/google/android/updater-script` symlink and permission parsing.
- **Boot Image Ramdisk Parser** (`src/importer/boot_img.rs`):
  - Standard `ANDROID!` boot header + MediaTek `0x58881688` ramdisk header handling and `cpio` (`070701`/`070702`) extraction.
- **Android Bionic Property Area Format** (`src/runtime/prop_area.rs`):
  - Binary `/dev/__properties__` layout (v1 `0x45434f76` for Android 2.3–7.1 and v2 `0xfc6ed0ab` for Android 8.0+).
- **Android 4.x Property Service & Userspace Binder Daemon** (`src/runtime/prop_service.rs`, `binderd/binderd.c`, `binderd/bproto.h`):
  - `/dev/socket/property_service` 128-byte `setprop` / `ctl.start` daemon and `SOCK_SEQPACKET` userspace Binder broker for Android 2.3–4.4 32-bit protocol v7.

## Inspiration

- **[Waydroid](https://waydro.id/)** — Linux kernel `binderfs` + container architecture for running Android natively on Linux.
- **QEMU user-mode (`qemu-arm`, `qemu-aarch64`)** — ARM32/ARM64 user-space binary translation.
