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
    park_vendor_hals(root)?;
    install_guest_shims(root, guest_build_dir)?;
    Ok(())
}

fn park_vendor_hals(root: &Path) -> io::Result<()> {
    let parked = root.join("system/.wc-parked");
    fs::create_dir_all(&parked)?;
    for rel in ["system/lib/hw", "vendor/lib/hw"] {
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
    let pairs = [
        ("libwc_ashmem.so", "system/lib/libwc_ashmem.so"),
        ("libwc_shim.so", "system/lib/libwc_shim.so"),
        ("gralloc.wayclassic.so", "system/lib/hw/gralloc.default.so"),
    ];
    for (src_name, dst_rel) in pairs {
        let src = guest_build_dir.join(src_name);
        if !src.is_file() { continue; }
        let dst = root.join(dst_rel);
        if let Some(p) = dst.parent() { fs::create_dir_all(p)?; }
        fs::copy(&src, &dst)?;
    }
    Ok(())
}
