# Changelog

## 0.2.1 — TouchWiz 4.4.2 Live Boot Animation & Interactive Desktop

Target: Samsung Galaxy S3 Neo `GT-I9301I`, Android 4.4.2 TouchWiz (`KOT49H.I9301IXXUANF5`).

### Working & Verified Live
- **Shared PID+Mount Namespace & Bionic 4.4 Compatibility (`src/runtime/namespace.rs`, `src/runtime/prop_area.rs`)**:
  - Runs the container in a single shared `unshare -Urmpf --mount-proc` PID namespace so all guest PIDs/TIDs stay `< 65535` (eliminating Android 4.4 Bionic's 16-bit recursive `pthread_mutex_t` deadlock on high host PIDs).
  - Fixed Bionic v1 `prop_area` TOC offset (`32`, max 247 props) and switched `write_prop_area` to in-place writes without `O_TRUNC` (eliminating `SIGBUS` across live processes on `setprop`).
  - Supports local patched `build/qemu-arm` when present without modifying system `/usr/bin/qemu-arm`.
- **32-bit Binder v7 IPC & `execve` Bridge (`wayclassic-binderd` + `guest/wc_binder32.c` + `guest/wc_shim.c`)**:
  - Direct Linux syscalls (`SYS_openat`/`SYS_mmap2`/`SYS_ioctl`), `F_BIG` (`memfd`) large transactions, `opendir("/proc/self/task")` redirect, and `O_APPEND` on `/dev/log/*`.
  - Transparent `execve`/`execv`/`execl` `ENOEXEC` fallback to `/usr/bin/qemu-arm` so `installd` runs `/system/bin/dexopt` natively (all 94 TouchWiz apps optimize cleanly into `/data/dalvik-cache`).
- **Graphics, Boot Animation & Live Touch Input (`gralloc.default.so` + `hwcomposer.default.so` + `guest/wc_evdev.h`)**:
  - Auto-detects Qualcomm/Samsung `allocSize` `alloc_device_t` ABI shift (`+0x40`/`+0x44`/`+0x48`).
  - Fast double-buffered HWC 1.1 software compositor (`1:1` scanline `memcpy` + division-free bit-shift alpha blend) driving `bootsamsung.qmg` and full TouchWiz UI flicker-free in a compact `439x780` SDL2 window on Intel Iris Xe iGPU.
  - Virtual `evdev` Multi-Touch Type B + keys (`Esc`=Back, `Home`, `F2`=Menu, `F12`=Power) over `/dev/wc_run/event0.sock` with `CLOCK_MONOTONIC` timestamps and `/system/usr/idc/wayclassic_touch.idc` — recognized by `EventHub`/`InputReader` as `wayclassic_touch` (`720x1280`).
- **Full Android 4.4.2 System Stack & Live TouchWiz Desktop**:
  - `guest/wc_healthd.c` sends the 17-field Samsung `BatteryProperties` Parcel callback (`100%` charging in live status bar).
  - `mediaserver` (`audio.primary.default.so`), `keystore` (`keystore.default.so`), `drmserver`, `installd`, `SystemUI` (`PhoneStatusBar` + clock + battery), and **TouchWiz Easy Home Desktop** (Clock, Weather, Calendar widgets, Camera/Gallery/Internet/Phone/Contacts/Messages icons) run live with interactive mouse/touch input.

### Next Up (`v0.2.2`)
- Software OpenGL ES 2.0 (`EGL_OPENGL_ES2_BIT` via SwiftShader/Mesa) for `SecLauncher3` (`ShadowGen`) and `Gallery`.
- Host audio output (PipeWire/SDL2) including `PowerOn.ogg` boot sound and UI click sounds.
