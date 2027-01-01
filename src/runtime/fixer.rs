use std::fs;
use std::io;
use std::path::Path;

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

pub fn prepare_tree(root: &Path, guest_build_dir: &Path) -> io::Result<()> {
    for d in BASE_DIRS {
        fs::create_dir_all(root.join(d))?;
    }
    for log_name in ["main", "events", "radio", "system"] {
        let f = root.join("dev/log").join(log_name);
        if !f.exists() { let _ = fs::write(&f, b""); }
    }
    let vendor_link = root.join("vendor");
    if !vendor_link.exists() && root.join("system/vendor").is_dir() {
        let _ = std::os::unix::fs::symlink("system/vendor", &vendor_link);
    }
    park_vendor_hals(root)?;
    configure_software_egl(root, guest_build_dir)?;
    install_guest_shims(root, guest_build_dir)?;
    let idc_dir = root.join("system/usr/idc");
    let _ = fs::create_dir_all(&idc_dir);
    let _ = fs::write(idc_dir.join("wayclassic_touch.idc"), "touch.deviceType = touchScreen\ntouch.orientationAware = 1\n");
    Ok(())
}

fn configure_software_egl(root: &Path, guest_build_dir: &Path) -> io::Result<()> {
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
        let has_wc = guest_build_dir.join("arm/libEGL_wayclassic.so").is_file();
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
            if !name.ends_with(".so") || (!is_busy_gps && (name.ends_with(".default.so") || name.ends_with(".wayclassic.so"))) { continue; }
            if is_busy_gps || PARK_HAL_PREFIXES.iter().any(|p| name.starts_with(p)) {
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
            let src = dir.join(name);
            if src.exists() {
                let dst = parked.join(format!("{}#{name}", rel.replace('/', "#")));
                if !dst.exists() {
                    if fs::rename(&src, &dst).is_err() { let _ = fs::copy(&src, &dst); let _ = fs::remove_file(&src); }
                } else { let _ = fs::remove_file(&src); }
            }
        }
    }
    Ok(())
}

fn install_guest_shims(root: &Path, guest_build_dir: &Path) -> io::Result<()> {
    let arm_pairs = [
        ("arm/libwc_ashmem.so", "system/lib/libwc_ashmem.so"),
        ("arm/libwc_shim.so", "system/lib/libwc_shim.so"),
        ("arm/libwc_binder32.so", "system/lib/libwc_binder32.so"),
        ("arm/gralloc.wayclassic.so", "system/lib/hw/gralloc.default.so"),
        ("arm/hwcomposer.wayclassic.so", "system/lib/hw/hwcomposer.default.so"),
        ("arm/libEGL_wayclassic.so", "system/lib/egl/libEGL_wayclassic.so"),
        ("arm/libGLESv1_CM_wayclassic.so", "system/lib/egl/libGLESv1_CM_wayclassic.so"),
        ("arm/libGLESv2_wayclassic.so", "system/lib/egl/libGLESv2_wayclassic.so"),
        ("arm/wc_healthd", "system/bin/wc_healthd"),
    ];
    let arm64_pairs = [
        ("arm64/libwc_ashmem.so", "system/lib64/libwc_ashmem.so"),
        ("arm64/libwc_shim.so", "system/lib64/libwc_shim.so"),
        ("arm64/gralloc.wayclassic.so", "system/lib64/hw/gralloc.default.so"),
        ("arm64/hwcomposer.wayclassic.so", "system/lib64/hw/hwcomposer.default.so"),
        ("arm64/libEGL_wayclassic.so", "system/lib64/egl/libEGL_wayclassic.so"),
        ("arm64/libGLESv1_CM_wayclassic.so", "system/lib64/egl/libGLESv1_CM_wayclassic.so"),
        ("arm64/libGLESv2_wayclassic.so", "system/lib64/egl/libGLESv2_wayclassic.so"),
    ];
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
