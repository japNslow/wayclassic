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
- **Full Hardware-Accelerated OpenGL ES 2.0 Bridge (`wayclassic-gl`) & Modular ROM Profiles (`src/runtime/profiles.rs`)**:
  - Separated OS-family quirks (`TouchWiz`, `Miui`, `Generic`) out of the core runtime and parked busy Qualcomm `liblocationservice.so` (`log/main` dropped 78x from 25.4 MB to ~400 KB).
  - Host Mesa Intel Iris Xe surfaceless GLES 2.0 server (`glserver/wayclassic_gl.c`) + ARM32/ARM64 guest `libEGL_wayclassic.so`, `libGLESv1_CM_wayclassic.so`, `libGLESv2_wayclassic.so` with zero-copy `SCM_RIGHTS` `OP_EGL_SWAP_FD`, shadow IBO client vertex array upload, texture binding restore in `surf_create()`, and fast 32-bit `hwcomposer` blending.
  - Raised Binder max threads from 4 to Android's native 15 (`guest/wc_binder32.c`), eliminating `ActivityManager` `ContentProvider` Binder-pool deadlocks, and virtualized `stat`/`lstat`/`fstat` UIDs in `guest/wc_shim.c` (fixing MultiDex apps).
  - Verified live with **zero crashes**: full regular **TouchWiz Home (`SecLauncher3`)**, App Drawer, **Settings → About device**, Samsung Keyboard, and crisp glyph rendering.
- **Virtual Cellular SIM, Voice Calls & Cyrillic SMS (`src/runtime/rild.rs`, `ril_sim.rs`, `ril_pdu.rs`)**:
  - Universal `/dev/socket/rild` Android RIL v9 emulator (`WayClassic` carrier, `USIM READY`, `HSPA+` data `H` icon + signal bars, `I9301IXXUANF5-WC` baseband).
  - Live outgoing/incoming voice calls (auto-ring/answer timer + hangup) and two-way GSM 03.40 SMS (UCS-2 Cyrillic + GSM 7-bit + automatic echo replies).
  - Added CLI triggers: `wayclassic call <id> <number>`, `wayclassic hangup <id>`, and `wayclassic sms <id> <from> <text>`.

### Next Up (`v0.2.2`)
- Host audio output (PipeWire/SDL2) including `PowerOn.ogg` boot sound and UI/ringtone audio.
- Native host-side HWC compositing for 60 FPS animations.
- Additional ROM testing (Android 5–7 & Redmi 9A / MIUI 12.5 HIDL).
