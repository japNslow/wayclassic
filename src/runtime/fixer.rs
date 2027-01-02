use std::ffi::CString;
use std::fs;
use std::io;
use std::os::unix::ffi::OsStrExt;
use std::path::Path;

extern "C" { fn mkfifo(path: *const std::ffi::c_char, mode: u32) -> i32; }

const BASE_DIRS: &[&str] = &[
    "data/app", "data/anr", "data/dalvik-cache", "data/data", "data/local/tmp",
    "data/misc/keystore", "data/misc/systemkeys", "data/misc/user", "data/property",
    "data/system", "data/tombstones", "dev/graphics", "dev/input", "dev/log",
    "dev/socket", "dev/wc_task/1", "cache", "mnt/asec", "mnt/obb", "mnt/sdcard",
    "mnt/shell/emulated/0", "storage/emulated/0", "storage/emulated/legacy", "proc", "sys",
];

const PARK_HAL_PREFIXES: &[&str] = &[
    "gralloc.", "hwcomposer.", "overlay.", "copybit.", "sensors.", "camera.", "gps.", "nfc.", "lights.",
    "audio.primary.", "keystore.", "power.",
];

pub fn prepare_tree(root: &Path, guest_build_dir: &Path, api: u32) -> io::Result<()> {
    for d in BASE_DIRS {
        fs::create_dir_all(root.join(d))?;
    }
    for log_name in ["main", "events", "radio", "system"] {
        let f = root.join("dev/log").join(log_name);
        if !f.exists() { let _ = fs::write(&f, b""); }
    }
    setup_virtual_sysfs(root)?;
    if api <= 16 {
        for name in ["sys/power/wait_for_fb_sleep", "sys/power/wait_for_fb_wake"] {
            let p = root.join(name);
            if !p.exists() {
                if let Ok(c) = CString::new(p.as_os_str().as_bytes()) {
                    unsafe { mkfifo(c.as_ptr(), 0o600); }
                }
            }
        }
    }
    // We skip init.rc. Stagefright opens /etc/media_codecs.xml even on ROMs
    // that store the decoder registry under /system/etc.
    let etc = root.join("etc");
    if root.join("system/etc").is_dir() {
        if !etc.is_symlink() && !etc.exists() {
            std::os::unix::fs::symlink("system/etc", &etc)?;
        } else if !etc.is_symlink() && etc.is_dir() {
            let codecs = etc.join("media_codecs.xml");
            if root.join("system/etc/media_codecs.xml").is_file() && !codecs.is_symlink() && !codecs.exists() {
                std::os::unix::fs::symlink("../system/etc/media_codecs.xml", codecs)?;
            }
        }
    }
    let vendor_link = root.join("vendor");
    if !vendor_link.exists() && root.join("system/vendor").is_dir() {
        let _ = std::os::unix::fs::symlink("system/vendor", &vendor_link);
    }
    park_vendor_hals(root)?;
    ensure_bin_exec(root)?;
    sanitize_legacy_linker(root)?;
    if api <= 13 { patch_kuser_tls_tree(root)?; }
    configure_software_egl(root, guest_build_dir, api)?;
    ensure_wayclassic_apn(root)?;
    if !root.join("dev/eac").exists() { let _ = fs::write(root.join("dev/eac"), b""); }
    install_guest_shims(root, guest_build_dir, api)?;
    let idc_dir = root.join("system/usr/idc");
    let _ = fs::create_dir_all(&idc_dir);
    let _ = fs::write(idc_dir.join("wayclassic_touch.idc"), "touch.deviceType = touchScreen\ntouch.orientationAware = 1\n");
    // Generic.kl on Samsung maps 102 to MOVE_HOME. Describe the buttons of
    // this particular device and let Android handle wake and long presses.
    let layout_dir = root.join("system/usr/keylayout");
    fs::create_dir_all(&layout_dir)?;
    fs::write(layout_dir.join("wayclassic_touch.kl"), concat!(
        "key 102 HOME WAKE\n",
        "key 114 VOLUME_DOWN\n",
        "key 115 VOLUME_UP\n",
        "key 116 POWER WAKE\n",
        "key 139 MENU\n",
        "key 158 BACK\n",
    ))?;
    Ok(())
}

/// Ensure `/system/etc/apns-conf.xml` contains a default APN for the virtual SIM (`250`/`01`)
/// so `GsmDataConnectionTracker` brings up `TYPE_MOBILE` even on ROMs with an empty APN table.
pub fn ensure_wayclassic_apn(root: &Path) -> io::Result<()> {
    let apn_path = root.join("system/etc/apns-conf.xml");
    let entry = "  <apn carrier=\"WayClassic Internet\" mcc=\"250\" mnc=\"01\" apn=\"internet\" type=\"default,supl,mms\" protocol=\"IP\" roaming_protocol=\"IP\" />\n";
    let existing = fs::read_to_string(&apn_path).unwrap_or_default();
    if existing.contains("mcc=\"250\"") && existing.contains("mnc=\"01\"") { return Ok(()); }
    if let Some(p) = apn_path.parent() { fs::create_dir_all(p)?; }
    let updated = if let Some(idx) = existing.rfind("</apns>") {
        format!("{}{entry}{}", &existing[..idx], &existing[idx..])
    } else {
        format!("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<apns version=\"7\">\n{entry}</apns>\n")
    };
    fs::write(&apn_path, updated)?;
    // Drop a stale empty telephony.db created before the APN was added so TelephonyProvider reloads it.
    let db_dir = root.join("data/data/com.android.providers.telephony/databases");
    for f in ["telephony.db", "telephony.db-journal", "telephony.db-wal", "telephony.db-shm"] {
        let _ = fs::remove_file(db_dir.join(f));
    }
    Ok(())
}

/// Populate minimal virtual sysfs nodes (`/sys/power/wake_lock`, `/sys/class/power_supply/*`)
/// required by Android 2.3–4.x `BatteryService`, `PowerManagerService`, and `mediaserver`.
fn setup_virtual_sysfs(root: &Path) -> io::Result<()> {
    let entries: &[(&str, &str)] = &[
        ("sys/power/wake_lock", ""),
        ("sys/power/wake_unlock", ""),
        ("sys/power/state", "mem\n"),
        ("sys/class/switch/h2w/state", "0\n"),
        ("sys/class/sec/sec_key/wakeup_keys", "116,102\n"),
        ("sys/class/power_supply/ac/type", "Mains\n"),
        ("sys/class/power_supply/ac/online", "1\n"),
        ("sys/class/power_supply/usb/type", "USB\n"),
        ("sys/class/power_supply/usb/online", "0\n"),
        ("sys/class/power_supply/battery/type", "Battery\n"),
        ("sys/class/power_supply/battery/status", "Charging\n"),
        ("sys/class/power_supply/battery/health", "Good\n"),
        ("sys/class/power_supply/battery/present", "1\n"),
        ("sys/class/power_supply/battery/capacity", "100\n"),
        ("sys/class/power_supply/battery/voltage_now", "4200000\n"),
        ("sys/class/power_supply/battery/batt_vol", "4200\n"),
        ("sys/class/power_supply/battery/temp", "250\n"),
        ("sys/class/power_supply/battery/batt_temp", "250\n"),
        ("sys/class/power_supply/battery/technology", "Li-ion\n"),
        ("sys/class/net/lo/ifindex", "1\n"),
        ("sys/class/net/lo/mtu", "65536\n"),
        ("sys/class/net/lo/flags", "0x49\n"),
        ("sys/class/net/lo/address", "00:00:00:00:00:00\n"),
        ("sys/class/net/lo/operstate", "unknown\n"),
        ("sys/class/net/lo/type", "772\n"),
        ("sys/class/net/rmnet0/ifindex", "2\n"),
        ("sys/class/net/rmnet0/mtu", "1500\n"),
        ("sys/class/net/rmnet0/flags", "0x1043\n"),
        ("sys/class/net/rmnet0/address", "02:00:00:00:00:01\n"),
        ("sys/class/net/rmnet0/operstate", "up\n"),
        ("sys/class/net/rmnet0/type", "1\n"),
    ];
    for (rel, val) in entries {
        let p = root.join(rel);
        if let Some(d) = p.parent() { fs::create_dir_all(d)?; }
        if !p.exists() { let _ = fs::write(&p, val); }
    }
    Ok(())
}

/// Ensure binaries in `/system/bin`, `/system/xbin`, and `/sbin` are executable (`0755`).
/// CWM/TWRP ZIP archives store entries without Unix +x and rely on `set_perm_recursive`.
fn ensure_bin_exec(root: &Path) -> io::Result<()> {
    use std::os::unix::fs::PermissionsExt;
    for rel in ["system/bin", "system/xbin", "sbin"] {
        let dir = root.join(rel);
        let Ok(rd) = fs::read_dir(&dir) else { continue; };
        for ent in rd.flatten() {
            let p = ent.path();
            if let Ok(md) = fs::symlink_metadata(&p) {
                if md.file_type().is_file() && (md.permissions().mode() & 0o111) == 0 {
                    let _ = fs::set_permissions(&p, fs::Permissions::from_mode(0o755));
                }
            }
        }
    }
    Ok(())
}

/// Android 2.x `/system/bin/linker` contains a dummy zero-sized `PT_LOAD` at vaddr 0x0 that makes
/// modern `qemu-arm` reject it with EINVAL/ENOEXEC. Turning zero-sized PT_LOAD into PT_NULL fixes it cleanly.
fn sanitize_legacy_linker(root: &Path) -> io::Result<()> {
    let p = root.join("system/bin/linker");
    let Ok(mut b) = fs::read(&p) else { return Ok(()); };
    if b.len() < 52 || &b[0..4] != b"\x7fELF" || b[4] != 1 { return Ok(()); }
    let phoff = u32::from_le_bytes(b[28..32].try_into().unwrap()) as usize;
    let phent = u16::from_le_bytes(b[42..44].try_into().unwrap()) as usize;
    let phnum = u16::from_le_bytes(b[44..46].try_into().unwrap()) as usize;
    let mut changed = false;
    for i in 0..phnum {
        let o = phoff + i * phent;
        if o + 32 > b.len() { break; }
        let p_type = u32::from_le_bytes(b[o..o + 4].try_into().unwrap());
        let p_filesz = u32::from_le_bytes(b[o + 16..o + 20].try_into().unwrap());
        let p_memsz = u32::from_le_bytes(b[o + 20..o + 24].try_into().unwrap());
        if p_type == 1 && p_filesz == 0 && p_memsz == 0 {
            b[o..o + 4].copy_from_slice(&0u32.to_le_bytes()); // PT_NULL
            changed = true;
        }
    }
    if changed {
        let tmp = p.with_extension("tmp");
        fs::write(&tmp, &b)?;
        use std::os::unix::fs::PermissionsExt;
        let _ = fs::set_permissions(&tmp, fs::Permissions::from_mode(0o755));
        fs::rename(&tmp, &p)?;
    }
    Ok(())
}

/// Upgrade Android 2.x hardcoded kuser TLS reads (`*(void**)0xffff0ff0`, both Thumb literal-pool
/// and ARM `mvn<cc> rX, #0xf000; ldr<cc> rY, [rX, #-0xf]`) to native `mrc<cc> p15, 0, rY, c13, c0, 3`
/// so multi-threaded Gingerbread binaries use QEMU's real per-thread `TPIDRURO` register.
fn patch_kuser_tls_bytes(b: &mut [u8]) -> usize {
    if b.len() < 64 || &b[0..4] != b"\x7fELF" || b[4] != 1 { return 0; }
    let mut n = 0usize;
    let mut pos = 0usize;
    while pos + 4 <= b.len() {
        if &b[pos..pos + 4] == b"\xf0\x0f\xff\xff" {
            let start = pos.saturating_sub(1028) & !1;
            let mut a = start;
            while a + 2 <= pos {
                let hw = u16::from_le_bytes([b[a], b[a + 1]]);
                if (hw & 0xF800) == 0x4800 {
                    let rx = (hw >> 8) & 7;
                    let tgt = ((a + 4) & !3) + (((hw & 0xFF) as usize) << 2);
                    if tgt == pos {
                        for off in (2..24).step_by(2) {
                            if a + off + 2 > b.len() { break; }
                            let hw2 = u16::from_le_bytes([b[a + off], b[a + off + 1]]);
                            if (hw2 & 0xFFC0) == 0x6800 && ((hw2 >> 3) & 7) == rx {
                                let ry = hw2 & 7;
                                // Adjust any PC-relative Thumb loads inside [a+2..a+off) before sliding by -2 bytes.
                                let mut p = a + 2;
                                while p < a + off {
                                    let ins = u16::from_le_bytes([b[p], b[p + 1]]);
                                    let is32 = matches!(ins >> 11, 0x1D | 0x1E | 0x1F);
                                    let delta = ((p + 4) & !3) - ((p + 2) & !3);
                                    if is32 && p + 4 <= a + off {
                                        if ins == 0xF8DF && delta > 0 {
                                            let lo = u16::from_le_bytes([b[p + 2], b[p + 3]]);
                                            let nlo = (lo & 0xF000) | ((lo & 0x0FFF) + delta as u16);
                                            b[p + 2..p + 4].copy_from_slice(&nlo.to_le_bytes());
                                        }
                                        p += 4;
                                    } else {
                                        if (ins & 0xF800) == 0x4800 && delta > 0 {
                                            let nins = (ins & 0xFF00) | ((ins & 0x00FF) + (delta as u16 / 4));
                                            b[p..p + 2].copy_from_slice(&nins.to_le_bytes());
                                        }
                                        p += 2;
                                    }
                                }
                                b.copy_within(a + 2..a + off, a);
                                let dst = a + off - 2;
                                b[dst..dst + 2].copy_from_slice(&0xEE1Du16.to_le_bytes());
                                b[dst + 2..dst + 4].copy_from_slice(&((ry << 12) | 0x0F70).to_le_bytes());
                                n += 1; break;
                            }
                        }
                    }
                }
                a += 2;
            }
            pos += 4;
        } else { pos += 1; }
    }
    let mut a = 0usize;
    while a + 8 <= b.len() {
        let w = u32::from_le_bytes(b[a..a + 4].try_into().unwrap());
        let cc = w & 0xF000_0000;
        if cc != 0xF000_0000 && (w & 0x0FFF_0FFF) == 0x03E0_0A0F {
            let rx = (w >> 12) & 0xF;
            for off in (4..28).step_by(4) {
                if a + off + 4 > b.len() { break; }
                let w2 = u32::from_le_bytes(b[a + off..a + off + 4].try_into().unwrap());
                if (w2 & 0xF000_0000) == cc && (w2 & 0x0FF0_0FFF) == 0x0510_000F && ((w2 >> 16) & 0xF) == rx {
                    let ry = (w2 >> 12) & 0xF;
                    b[a..a + 4].copy_from_slice(&(cc | 0x01A0_0000).to_le_bytes());
                    b[a + off..a + off + 4].copy_from_slice(&(cc | 0x0E1D_0F70 | (ry << 12)).to_le_bytes());
                    n += 1; break;
                }
            }
        }
        a += 4;
    }
    n
}

fn patch_kuser_tls_tree(root: &Path) -> io::Result<()> {
    for rel in ["system/lib", "system/lib/egl", "system/bin"] {
        let dir = root.join(rel);
        let Ok(rd) = fs::read_dir(&dir) else { continue; };
        for ent in rd.flatten() {
            let p = ent.path();
            if fs::symlink_metadata(&p).map(|m| !m.file_type().is_file()).unwrap_or(true) { continue; }
            let Ok(mut b) = fs::read(&p) else { continue; };
            if patch_kuser_tls_bytes(&mut b) > 0 {
                let tmp = p.with_extension("wctmp");
                fs::write(&tmp, &b)?;
                if let Ok(md) = fs::metadata(&p) { let _ = fs::set_permissions(&tmp, md.permissions()); }
                fs::rename(&tmp, &p)?;
            }
        }
    }
    Ok(())
}

fn configure_software_egl(root: &Path, guest_build_dir: &Path, api: u32) -> io::Result<()> {
    let parked = root.join("system/.wc-parked");
    fs::create_dir_all(&parked)?;
    for rel in ["system/lib/egl", "system/vendor/lib/egl", "vendor/lib/egl"] {
        let egl_dir = root.join(rel);
        if !egl_dir.is_dir() { continue; }
        for entry in fs::read_dir(&egl_dir)? {
            let p = entry?.path();
            let Some(name) = p.file_name().and_then(|n| n.to_str()) else { continue };
            let vendor_gl = name.ends_with(".so") && name != "libGLES_android.so" && !name.ends_with("_wayclassic.so") && (
                name.starts_with("libEGL_") || name.starts_with("libGLESv1_CM_") ||
                name.starts_with("libGLESv2_") || name.starts_with("libGLES_") ||
                name.starts_with("libq3dtools_") || name == "eglsubAndroid.so"
            );
            if vendor_gl {
                let dst = parked.join(format!("{}#{name}", rel.replace('/', "#")));
                if !dst.exists() {
                    if fs::rename(&p, &dst).is_err() { let _ = fs::copy(&p, &dst); let _ = fs::remove_file(&p); }
                } else { let _ = fs::remove_file(&p); }
            }
        }
    }
    let egl_dir = root.join("system/lib/egl");
    if egl_dir.is_dir() {
        let cfg = egl_dir.join("egl.cfg");
        let bak = egl_dir.join("egl.cfg.rom");
        if cfg.is_file() && !bak.exists() { let _ = fs::copy(&cfg, &bak); }
        let has_sw = egl_dir.join("libGLES_android.so").is_file();
        // SurfaceFlinger requires GLES 1.1 through Android 4.2 (API 17); GLES 2.0 starts at API 18 (4.3).
        let has_wc = api >= 18 && guest_build_dir.join("arm/libEGL_wayclassic.so").is_file();
        let body = match (has_sw, has_wc) {
            (true, true) => "0 0 android\n0 1 wayclassic\n",
            (false, true) => "0 0 wayclassic\n",
            _ => "0 0 android\n",
        };
        fs::write(&cfg, body)?;
    }
    Ok(())
}

fn park_vendor_hals(root: &Path) -> io::Result<()> {
    let parked = root.join("system/.wc-parked");
    fs::create_dir_all(&parked)?;
    for rel in ["system/lib/hw", "vendor/lib/hw", "system/lib64/hw", "vendor/lib64/hw"] {
        let dir = root.join(rel);
        if !dir.is_dir() { continue; }
        for entry in fs::read_dir(&dir)? {
            let path = entry?.path();
            let name = match path.file_name().and_then(|n| n.to_str()) { Some(n) => n, None => continue };
            let is_busy_gps = name == "gps.default.so" || name == "flp.default.so";
            let is_vendor_ap = name.starts_with("audio_policy.") && !name.ends_with(".default.so") && dir.join("audio_policy.default.so").is_file();
            if !name.ends_with(".so") || (!is_busy_gps && (name.ends_with(".default.so") || name.ends_with(".wayclassic.so"))) { continue; }
            if is_busy_gps || is_vendor_ap || PARK_HAL_PREFIXES.iter().any(|p| name.starts_with(p)) {
                let dst = parked.join(format!("{}#{}", rel.replace('/', "#"), name));
                if !dst.exists() {
                    if fs::rename(&path, &dst).is_err() {
                        let _ = fs::copy(&path, &dst);
                        let _ = fs::remove_file(&path);
                    }
                } else {
                    let _ = fs::remove_file(&path);
                }
            }
        }
    }
    for rel in ["system/vendor/lib/liblocationservice.so", "vendor/lib/liblocationservice.so"] {
        let p = root.join(rel);
        if p.exists() {
            let dst = parked.join(rel.replace('/', "#"));
            if !dst.exists() { if fs::rename(&p, &dst).is_err() { let _ = fs::copy(&p, &dst); let _ = fs::remove_file(&p); } }
            else { let _ = fs::remove_file(&p); }
        }
    }
    Ok(())
}

pub fn park_profile_apks(root: &Path, apks: &[&str]) -> io::Result<()> {
    let parked = root.join("system/.wc-parked");
    fs::create_dir_all(&parked)?;
    for rel in ["system/app", "system/priv-app"] {
        let dir = root.join(rel);
        if !dir.is_dir() { continue; }
        for name in apks {
            let mut candidates = vec![name.to_string()];
            if let Some(stem) = name.strip_suffix(".apk") {
                candidates.push(format!("{stem}.odex"));
            }
            for cname in candidates {
                let src = dir.join(&cname);
                if src.exists() {
                    let dst = parked.join(format!("{}#{cname}", rel.replace('/', "#")));
                    if !dst.exists() {
                        if fs::rename(&src, &dst).is_err() { let _ = fs::copy(&src, &dst); let _ = fs::remove_file(&src); }
                    } else { let _ = fs::remove_file(&src); }
                }
            }
        }
    }
    Ok(())
}

fn install_guest_shims(root: &Path, guest_build_dir: &Path, api: u32) -> io::Result<()> {
    let mut arm_pairs = vec![
        ("arm/libwc_ashmem.so", "system/lib/libwc_ashmem.so"),
        ("arm/libwc_shim.so", "system/lib/libwc_shim.so"),
        ("arm/libwc_binder32.so", "system/lib/libwc_binder32.so"),
        ("arm/gralloc.wayclassic.so", "system/lib/hw/gralloc.default.so"),
        ("arm/sensors.wayclassic.so", "system/lib/hw/sensors.default.so"),
        ("arm/libEGL_wayclassic.so", "system/lib/egl/libEGL_wayclassic.so"),
        ("arm/libGLESv1_CM_wayclassic.so", "system/lib/egl/libGLESv1_CM_wayclassic.so"),
        ("arm/libGLESv2_wayclassic.so", "system/lib/egl/libGLESv2_wayclassic.so"),
        ("arm/wc_healthd", "system/bin/wc_healthd"),
    ];
    let mut arm64_pairs = vec![
        ("arm64/libwc_ashmem.so", "system/lib64/libwc_ashmem.so"),
        ("arm64/libwc_shim.so", "system/lib64/libwc_shim.so"),
        ("arm64/gralloc.wayclassic.so", "system/lib64/hw/gralloc.default.so"),
        ("arm64/sensors.wayclassic.so", "system/lib64/hw/sensors.default.so"),
        ("arm64/libEGL_wayclassic.so", "system/lib64/egl/libEGL_wayclassic.so"),
        ("arm64/libGLESv1_CM_wayclassic.so", "system/lib64/egl/libGLESv1_CM_wayclassic.so"),
        ("arm64/libGLESv2_wayclassic.so", "system/lib64/egl/libGLESv2_wayclassic.so"),
    ];
    if api >= 17 {
        arm_pairs.push(("arm/hwcomposer.wayclassic.so", "system/lib/hw/hwcomposer.default.so"));
        arm64_pairs.push(("arm64/hwcomposer.wayclassic.so", "system/lib64/hw/hwcomposer.default.so"));
    } else {
        let _ = fs::remove_file(root.join("system/lib/hw/hwcomposer.default.so"));
    }
    if api <= 16 {
        arm_pairs.push(("arm/libwc_power.so", "system/lib/libwc_power.so"));
    }
    if api >= 16 {
        arm_pairs.push(("arm/audio.primary.wayclassic.so", "system/lib/hw/audio.primary.default.so"));
        arm64_pairs.push(("arm64/audio.primary.wayclassic.so", "system/lib64/hw/audio.primary.default.so"));
    }
    let has_64 = root.join("system/lib64").is_dir() || root.join("system/bin/linker64").is_file();
    let iter = arm_pairs.iter().chain(if has_64 { arm64_pairs.iter() } else { [].iter() });
    for (src_rel, dst_rel) in iter {
        let src = guest_build_dir.join(src_rel);
        if !src.is_file() { continue; }
        let dst = root.join(dst_rel);
        if let Some(p) = dst.parent() { fs::create_dir_all(p)?; }
        let src_bytes = fs::read(&src)?;
        if fs::read(&dst).map(|b| b == src_bytes).unwrap_or(false) { continue; }
        let tmp = dst.with_extension("tmp");
        fs::write(&tmp, &src_bytes)?;
        if dst_rel.starts_with("system/bin/") {
            use std::os::unix::fs::PermissionsExt;
            let _ = fs::set_permissions(&tmp, fs::Permissions::from_mode(0o755));
        }
        fs::rename(&tmp, &dst)?;
    }
    Ok(())
}
