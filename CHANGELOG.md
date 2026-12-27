# Changelog

## 0.2.1 — TouchWiz 4.4 groundwork (WIP)

Target: Samsung Galaxy S3 Neo `GT-I9301I`, Android 4.4.2 TouchWiz (`I9301IXXUANF5`).

### Done
- **Odin `.tar` / `.tar.md5` importer** (`src/importer/odin_tar.rs`): `system.img.ext4` (sparse → raw → `debugfs`) + `boot.img` ramdisk.
- `boot.img`: fixed Qualcomm `dt_size` at offset 40 being misread as header v3; fixed pipe deadlock on >64 KB ramdisks.
- `unsparse`: output is extended to the full filesystem size (trailing `DONT_CARE` chunks).
- Full TouchWiz `BOOTCLASSPATH` (27 jars) and all `init.rc` services are now imported.
- **Property service** (`src/runtime/prop_service.rs`, ported from AEmulator): `setprop`, `persist.*`, `ctl.start/stop`, `sys.boot_completed`.
- **Supervisor** (`src/runtime/supervisor.rs`): ordered start `servicemanager → surfaceflinger → zygote…`, `ctl.start bootanim` handling, TouchWiz props.
- **Unprivileged container** (`src/runtime/namespace.rs`): `unshare -Urm` + bind mounts + `chroot`, clean guest environment (`env -i`, no host env leak).
- **`wayclassic-binderd`** (userspace Binder daemon, ported from AEmulator) + rewritten 32-bit Binder v7 translator `guest/wc_binder32.c`.
- `gralloc_wc.c`: cross-process buffer mapping (`owner_pid`), framebuffer size from the `WCFB` header.
- Guest libs no longer use API 21+ symbols (`__cmsg_nxthdr`, `dprintf`).
- Verified live: `wayclassic shell tw442 /system/bin/getprop ro.build.display.id` → `KOT49H.I9301IXXUANF5`.

### Not finished yet
- **Binder IPC is not working yet.** `open("/dev/binder")` is intercepted and connects to `wayclassic-binderd`,
  but the following `mmap`/`ioctl` calls never reach the shim (`servicemanager` and `service list` stall).
  Next step: trace with `WC_STRACE=1 WC_DEBUG=1 scripts/test_binder_tw.sh tw442`.
- Because of that, `surfaceflinger`, the boot animation (`bootanimation` / `bootsamsung.qmg`) and TouchWiz Home do **not** start yet.
- Samsung `.qmg` boot logo needs a decoder or a fallback to `bootanimation.zip`.
- Interactive `/system/bin/sh` in the guest hangs without a tty.
