use std::fs;
use std::io;
use std::path::Path;

const BASE_DIRS: &[&str] = &[
    "data/app", "data/dalvik-cache", "data/data", "data/local/tmp", "data/misc", "data/system",
    "dev/graphics", "dev/input", "dev/log", "dev/socket", "cache", "mnt/sdcard", "proc", "sys",
];

const PARK_HAL_PREFIXES: &[&str] = &[
    "gralloc.", "hwcomposer.", "overlay.", "copybit.", "sensors.", "camera.", "gps.", "nfc.", "lights.",
];

pub fn prepare_tree(root: &Path, guest_build_dir: &Path) -> io::Result<()> {
    for d in BASE_DIRS {
        fs::create_dir_all(root.join(d))?;
    }
    for log_name in ["main", "events", "radio", "system"] {
        let f = root.join("dev/log").join(log_name);
        if !f.exists() { let _ = fs::write(&f, b""); }
    }
    park_vendor_hals(root)?;
    configure_software_egl(root)?;
    install_guest_shims(root, guest_build_dir)?;
    Ok(())
}

fn configure_software_egl(root: &Path) -> io::Result<()> {
    let egl_dir = root.join("system/lib/egl");
    if !egl_dir.is_dir() { return Ok(()); }
    let parked = root.join("system/.wc-parked");
    fs::create_dir_all(&parked)?;
    for entry in fs::read_dir(&egl_dir)? {
        let p = entry?.path();
        let Some(name) = p.file_name().and_then(|n| n.to_str()) else { continue };
        let vendor_gl = name.ends_with(".so") && name != "libGLES_android.so" && (
            name.starts_with("libEGL_") || name.starts_with("libGLESv1_CM_") ||
            name.starts_with("libGLESv2_") || name.starts_with("libGLES_")
        );
        if vendor_gl {
            let dst = parked.join(format!("system#lib#egl#{name}"));
            if !dst.exists() { let _ = fs::rename(&p, dst); }
        }
    }
    let cfg = egl_dir.join("egl.cfg");
    let bak = egl_dir.join("egl.cfg.rom");
    if cfg.is_file() && !bak.exists() { let _ = fs::copy(&cfg, &bak); }
    fs::write(&cfg, "0 0 android\n")?;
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
            if !name.ends_with(".so") || name.ends_with(".default.so") || name.ends_with(".wayclassic.so") { continue; }
            if PARK_HAL_PREFIXES.iter().any(|p| name.starts_with(p)) {
                let dst = parked.join(format!("{}#{}", rel.replace('/', "#"), name));
                if !dst.exists() { let _ = fs::rename(&path, dst); }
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
    ];
    let arm64_pairs = [
        ("arm64/libwc_ashmem.so", "system/lib64/libwc_ashmem.so"),
        ("arm64/libwc_shim.so", "system/lib64/libwc_shim.so"),
        ("arm64/gralloc.wayclassic.so", "system/lib64/hw/gralloc.default.so"),
    ];
    let has_64 = root.join("system/lib64").is_dir() || root.join("system/bin/linker64").is_file();
    let iter = arm_pairs.iter().chain(if has_64 { arm64_pairs.iter() } else { [].iter() });
    for (src_rel, dst_rel) in iter {
        let src = guest_build_dir.join(src_rel);
        if !src.is_file() { continue; }
        let dst = root.join(dst_rel);
        if let Some(p) = dst.parent() { fs::create_dir_all(p)?; }
        fs::copy(&src, &dst)?;
    }
    Ok(())
}
