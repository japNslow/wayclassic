# Changelog

## 0.2.1 — TouchWiz 4.4.2 boot logo + system_server bringup (WIP)

Target: Samsung Galaxy S3 Neo `GT-I9301I`, Android 4.4.2 TouchWiz (`KOT49H.I9301IXXUANF5`).

### Working & Verified Live
- **32-bit Binder v7 IPC (`wayclassic-binderd` + `guest/wc_binder32.c`)**:
  - Direct Linux syscalls (`SYS_openat`/`SYS_mmap2`/`SYS_ioctl`) instead of `dlsym(RTLD_NEXT)` (avoids Android 4.4 Bionic linker deadlocks).
  - Full `F_BIG` (`memfd`) large-transaction support, `opendir("/proc/self/task")` redirect (works around `qemu-arm`'s `call_rcu` thread blocking `Zygote.waitUntilAllThreadsStopped()`), `O_APPEND` on `/dev/log/*`.
  - `servicemanager` + `service list` + `dumpsys` work cleanly (98 live Android + TouchWiz services registered).
- **Graphics & Live Boot Animation (`gralloc.default.so` + `hwcomposer.default.so` + `wayclassic-display`)**:
  - Auto-detects Qualcomm/Samsung `allocSize` `alloc_device_t` ABI shift (`+0x40`/`+0x44`/`+0x48`) via `dlsym`.
  - Double-buffered HWC 1.1 software compositor (`guest/hwcomposer_wc.c`) composites `RGB565`/`RGBA8888`/`RGBX8888` layers directly into `fb0` without flicker.
  - Compact phone-proportioned SDL2 window (`439x780` for `720x1280`) forced onto Intel Iris Xe iGPU.
  - Real Samsung `/system/bin/bootanimation` (`bootsamsung.qmg`) plays live, triggered organically by `SurfaceFlinger` (`ctl.start bootanim`).
- **Dalvik, Zygote & SystemServer**:
  - `guest/wc_healthd.c` registers `batterypropreg` (`IBatteryPropertiesRegistrar`).
  - `src/runtime/daemons.rs` answers `NativeDaemonConnector` sockets (`netd`, `vold`, `mdns`, `dir_enc_report`, `epm`).
  - `guest/wc_shim.c` provides virtual UID/GID tracking (`system_server` runs as `uid=1000`, apps as `u0a*`), `setpriority`/`chown`/`unshare` stubs, and `/dev/socket/{zygote,installd}` bootstrap.
  - `SystemServer` completes `systemReady()`, renders `"Android is upgrading... Starting apps."`, and launches `com.android.systemui` (`PhoneStatusBar`) and `com.sec.android.app.SecSetupWizard`.

### Known Blockers (Remaining for Desktop)
- Upstream `qemu-arm 11.2.0` (`plugins/core.c:267: qemu_plugin_vcpu_init__async: assertion failed`) aborts `system_server` under heavy thread churn during app startup, causing `SurfaceFlinger` to fall back to the boot animation.
- Needs investigation of the `futex_do_wait` stall observed after removing the `pthread_create` serializer, plus `installd` `dexopt` invocation for non-odexed APKs.
