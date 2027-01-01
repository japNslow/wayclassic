# Changelog

## Unreleased

- Added native Android power-off menu and clean container shutdown across all
  3 tested ROMs (Sony Xperia 4.1.2, Samsung TouchWiz 4.4.2, HTC Sense 2.3.3):
  long-press `⏻ Выкл` button (1.2s `KEY_POWER`) on the GUI remote panel,
  `sys.powerctl` / `sys.shutdown.requested` / `ctl.start shutdown` / `reboot()`
  handling with farewell animation playback (`shutdown.qmg`, HTC `shutdown`)
  followed by clean SDL2 window + container exit.
- Added virtual 3-axis accelerometer HAL (`sensors.default.so`) synchronized
  with SDL2 display rotation (`0° / 270° / 90°`) and `/logo.rle` splash decode.

- Added live SDL2 display rotation (`0° / 90° / 270°`) with exact touch
  coordinate mapping via `F8` hotkey, `<fb0>.rot` socket, and compact
  `0° / 90° / 270°` buttons on the GUI remote panel.
- Added local DNS host mapping (`wayclassic net <id> map <domain> <ip>`,
  persisted in `dnsmap.txt`) and unprivileged guest loopback port 80 → 18080
  redirect (IPv4 + dual-stack IPv6 `::ffff:127.0.0.1` via `WAYCLASSIC_HTTP_PORT`)
  in `guest/wc_dns.h` so retro local servers run without APK patching or root.
- Added virtual mobile data (`TYPE_MOBILE CONNECTED`, `rmnet0`, auto-injected
  `WayClassic Internet` APN for `250/01`) and unprivileged host DNS proxy
  (`net.sock` + `guest/wc_dns.h`) with live `NXDOMAIN` domain blocking, recent
  query stream, and mobile data toggle on both the GUI remote panel and
  `wayclassic net` CLI (zero host network or `/etc/resolv.conf` modifications).
  Known limitation: built-in `Browser.apk` loads and renders web pages cleanly,
  while `Chrome.apk` on Android 4.1.2 (API 16) currently renders a white screen
  because its GPU compositor requires full GLES 2.0 command buffer support.
- Extended `libwc_power.so` with `autosuspend_enable`/`autosuspend_disable` and
  pre-created `wait_for_fb_{sleep,wake}` FIFOs for API ≤ 16 so Sony Xperia 4.1.2
  sleeps and wakes cleanly on the power button.
- Added Jelly Bean (API 16–18) Audio HAL v1.0 support in `guest/audio_wc.c`
  with runtime `dlsym` detection of Qualcomm/Sony CAF `set_fm_volume` (`0x54`)
  vtable layout, plus Qualcomm/Sony RIL `SUB1`/`SUB2` preamble handling,
  API 16 `RIL_REQUEST_IMS_REGISTRATION_STATE` (109) and `QUERY_FACILITY_LOCK`
  (42) in `rild.rs` — Sony Xperia T (`LT30p`, Android 4.1.2) now runs with live
  PipeWire audio, loaded virtual SIM, SMS and zero `com.android.phone` crashes.
- Added MP4 recording of the native display and internal audio with F9, the
  control panel or `wayclassic record`. Gingerbread uses a lower frame rate
  and mono AAC. Closing the display finalizes an active recording.
- Restored the Android `/etc` link for Stagefright codec discovery and enabled
  Samsung's `powersnd` service. TouchWiz can decode Vorbis and send boot, UI
  and ringtone PCM to the SDL audio server. FAST output uses 44.1 kHz.
- Fixed the one-byte microphone mute ABI used by KitKat AudioFlinger.
  The phone app can query and toggle mute during simulated calls.
- Retained Binder transaction buffers until `BC_FREE_BUFFER`, including across
  more than 64 intervening transactions. This keeps one-way notifications
  flowing through sleep, wake and incoming calls.
- Added a device key layout, F10/F11 volume controls, HWC blanking and the
  Gingerbread framebuffer sleep/wake events used by HTC Sense.
- Selected the GSM radio and SIM response layout for Gingerbread. Scoped the
  PhoneFactory singleton socket to each image so two ROMs can run together.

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
- **Virtual Cellular SIM, Voice Calls, Cyrillic SMS & Companion GUI Panel (`src/runtime/rild.rs`, `ril_sim.rs`, `ril_pdu.rs`, `display/wayclassic_panel.py`)**:
  - Universal `/dev/socket/rild` Android RIL v9 emulator (`WayClassic` carrier, `USIM READY`, `HSPA+` data `H` icon + signal bars, `I9301IXXUANF5-WC` baseband).
  - Profile-gated Samsung/Qualcomm `CallDetails` (`call_type`, `call_domain`, `extrasCsv`, extra flag) in `GET_CURRENT_CALLS` (`RIL.responseCallList`) plus `UDUB (72)` & `ANSWER` modem command — eliminating `CallDetails.setExtrasFromCsv` NPEs so outgoing/incoming calls transition cleanly (`DIALING → ALERTING → ACTIVE`) and hang up instantly without freezing `InCallScreen`.
  - Two-way GSM 03.40 SMS (UCS-2 Cyrillic + GSM 7-bit + automatic echo replies) and CLI triggers (`wayclassic call`, `wayclassic hangup`, `wayclassic sms`).
  - Auto-launched dark PySide6 companion GUI remote panel (`display/wayclassic_panel.py`) alongside the phone display with hardware buttons (Back, Home, Menu, Volume−/+, Power), virtual SIM call controls (Call/Answer/Hangup), and Cyrillic SMS sender with quick presets over concurrent multi-client `input.sock` + `modem.sock`.

- **Android 2.3.3 Gingerbread & HTC Sense 2.1 Live Interactive Desktop (`src/runtime/{fixer.rs,profiles.rs,runner.rs,namespace.rs,prop_area.rs,input.rs}`, `guest/{gralloc_wc.c,wc_evdev.h}`)**:
  - Verified live on **HTC Desire (`InsertCoin GB Sense 2.1`, Android 2.3.3 / API 10, `armeabi-v7a`)**: full `Zygote` + `dexopt` (183 APKs) + `SurfaceFlinger` (`Android PixelFlinger 1.4`, `480x800`) + `HtcBootAnimation` + Gingerbread slide-to-unlock + live **HTC Sense 2.1 Rosie Desktop** (`All Apps` / `Phone` / `Personalize` curved dock), working touchscreen, GUI remote buttons, and virtual SIM incoming calls!
  - Fixed Android 2.3 `InputReader` touch support (`EVIOCGABS` 20-byte `struct input_absinfo` compatibility in `guest/wc_evdev.h` + Multi-Touch Protocol Type A `SYN_MT_REPORT` in `src/runtime/input.rs` for `api <= 13`), and parked Sense 3.0 GLES2 `HtcLockScreen.apk` in `RomFamily::HtcSense` so the native 2D Gingerbread unlock slider opens directly onto HTC Sense Rosie.
  - `sanitize_legacy_linker`: converts Android 2.x dummy zero-sized `PT_LOAD` (`vaddr=0x0`) in `/system/bin/linker` to `PT_NULL` for modern `qemu-arm`.
  - `patch_kuser_tls_tree`: upgrades Android 2.x hardcoded `*(void**)0xffff0ff0` kuser TLS reads (both Thumb-1 literal-pool loads with PC-rel slide adjustment and conditional ARM `mvn<cc> #0xf000; ldr<cc> [rX, #-0xf]`) to native multi-thread-safe `mrc<cc> p15, 0, rY, c13, c0, 3`.
  - Inherited fd 9 `ANDROID_PROPERTY_WORKSPACE=9,131072` (via `env` to avoid QEMU `-E` comma splitting) for API `< 19`, `ensure_bin_exec` (`0755`) for CWM/TWRP ZIPs, virtual `/sys/class/power_supply/*` & `/sys/power/wake_lock`, `RomFamily::HtcSense` + Android 2.3 `ro.*_ADJ`/`ro.*_MEM` OOM properties, PixelFlinger `0 0 android` for API `<= 13`, and `RGB_565 → RGBA_8888` conversion in `gralloc` `wc_fb_post()`.

- **Host SDL2/PipeWire Audio Bridge (`display/wayclassic_audio.c`, `guest/audio_wc.c`, `guest/wc_binder32.c`)**:
  - Added `wayclassic-audio` host daemon (`SDL_OpenAudioDevice` / PipeWire `s16le 2ch 44100Hz` on `/dev/wc_run/audio.sock`) auto-started and stopped with every container.
  - Android 2.3 `/dev/eac` bridge in `guest/wc_binder32.c`: verified live on **HTC Desire (`htc23`)** opening active PipeWire playback stream (`44100Hz 2ch`).
  - Initial Android 4.4 audio HAL for TouchWiz 4.4.2.

- **CLI Flags `--panel`, `-v`/`--verbose`, `--strace`/`-vv` (`src/main.rs`, `src/runtime/{mod.rs,logtail.rs,namespace.rs}`)**:
  - Companion PySide6 GUI remote panel (`display/wayclassic_panel.py`) is now opt-in via `wayclassic run <id> --panel`.
  - Added live color-coded terminal debugging stream via `-v` / `--verbose` (tails Android `/dev/log/{main,system,radio}` app launches/crashes/RIL/Audio + service logs + `WC_DEBUG=1`) and full QEMU syscall tracing via `--strace` or `-vv`.

- **Sony Xperia T (`LT30p`, Android 4.1.2 Jelly Bean) & Native Sony `.ftf`/`.sin` Importer (`src/importer/ftf.rs`, `src/runtime/{profiles.rs,fixer.rs,runner.rs,supervisor.rs}`)**:
  - Added native Sony Flashtool `.ftf` / `.sin` v2 sparse ext4 (`41`-byte hash-chunk table) and Sony ELF `kernel.sin` ramdisk extraction (`wayclassic import <rom.ftf> <id>`).
  - Verified live on official **Sony Xperia T (`9.1.A.0.489` Europe, Android 4.1.2 / API 16, `720x1280`)**: boots in ~8s with **0 FATAL crashes** through Sony Cosmic Flow `bootanimation` straight onto **Sony Xperia Home** (`WALKMAN`, `Album`, `Movies`, `Sony Select`, thin Sony clock, nav bar).
  - Upgraded `runner.rs` to bind and pass `/dev/socket/{zygote,installd}` as inherited fd 10 (`ANDROID_SOCKET_*`) like real Android `init` (fixes API 16–18 `LD_PRELOAD` constructor ordering), gated GLES 2.0 to API `>= 18`, HWC 1.1 to API `>= 17`, Audio HAL v2.0 to API `>= 19`, safely parked vendor `audio_policy.<board>.so` when `audio_policy.default.so` exists, and deduplicated `ctl.start` + stopped lingering `bootanim` on `sys.boot_completed=1`.

### Next Up (`v0.2.2`)
- Native host-side HWC compositing for 60 FPS animations.
- Additional ROM testing (Android 5–7 & Redmi 9A / MIUI 12.5 HIDL).
