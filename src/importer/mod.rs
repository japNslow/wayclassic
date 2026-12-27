pub mod init_rc;
pub mod prop;
pub mod sparse;

use crate::store::{save_meta, ImageMeta, ImagePaths};
use init_rc::{save_services, ServiceSpec};
use std::fs;
use std::io;
use std::path::Path;
use std::process::Command;

fn make_id(src: &Path) -> String {
    let stem = src.file_stem().and_then(|s| s.to_str()).unwrap_or("rom");
    let clean: String = stem.chars().filter(|c| c.is_ascii_alphanumeric()).take(16).collect();
    if clean.is_empty() { "rom".into() } else { clean.to_lowercase() }
}

pub fn import_firmware(src: &Path, custom_id: Option<&str>) -> io::Result<ImageMeta> {
    if !src.is_file() {
        return Err(io::Error::new(io::ErrorKind::NotFound, format!("file not found: {}", src.display())));
    }
    let id = custom_id.map(|s| s.to_string()).unwrap_or_else(|| make_id(src));
    let paths = ImagePaths::for_id(&id);
    paths.ensure_dirs()?;
    println!("Importing {} -> {} ...", src.display(), paths.rootfs.display());

    let ext = src.extension().and_then(|e| e.to_str()).unwrap_or("").to_lowercase();
    if ext == "zip" {
        let st = Command::new("unzip").args(["-oq"]).arg(src).arg("-d").arg(&paths.rootfs).status()?;
        if !st.success() { return Err(io::Error::new(io::ErrorKind::Other, "unzip failed")); }
    } else if ext == "img" {
        let sys_dir = paths.rootfs.join("system");
        if sparse::is_sparse(src)? {
            let raw = paths.run.join("system.raw.img");
            sparse::unsparse(src, &raw)?;
            sparse::extract_ext4(&raw, &sys_dir)?;
            let _ = fs::remove_file(&raw);
        } else {
            sparse::extract_ext4(src, &sys_dir)?;
        }
    } else {
        return Err(io::Error::new(io::ErrorKind::InvalidInput, format!("unsupported format .{ext} (use .zip or .img)")));
    }

    let props = prop::load_build_prop(&paths.rootfs);
    let release = props.get("ro.build.version.release").cloned().unwrap_or_else(|| "4.4".into());
    let api = props.get("ro.build.version.sdk").and_then(|s| s.parse().ok()).unwrap_or_else(|| prop::guess_api(&release));
    let abi = props.get("ro.product.cpu.abi").cloned().unwrap_or_else(|| "armeabi-v7a".into());
    let brand = props.get("ro.product.brand").cloned().unwrap_or_else(|| "Generic".into());
    let model = props.get("ro.product.model").cloned().unwrap_or_else(|| id.clone());
    let skin = prop::detect_skin(&props, &paths.rootfs);
    let meta = ImageMeta {
        id: id.clone(), name: format!("{brand} {model} ({skin})"), release, api, abi, skin, brand, model,
        width: if api <= 15 { 480 } else { 720 }, height: if api <= 15 { 800 } else { 1280 },
        binder_mode: prop::recommended_binder_mode(api).into(),
        bootclasspath: "/system/framework/core.jar:/system/framework/ext.jar:/system/framework/framework.jar".into(),
        source_file: src.file_name().and_then(|s| s.to_str()).unwrap_or("").into(),
    };
    save_meta(&paths.meta_file, &meta)?;
    let default_svcs = vec![
        ServiceSpec { name: "servicemanager".into(), argv: vec!["/system/bin/servicemanager".into()], disabled: false, oneshot: false },
        ServiceSpec { name: "surfaceflinger".into(), argv: vec!["/system/bin/surfaceflinger".into()], disabled: false, oneshot: false },
        ServiceSpec { name: "installd".into(), argv: vec!["/system/bin/installd".into()], disabled: false, oneshot: false },
        ServiceSpec { name: "zygote".into(), argv: vec!["/system/bin/app_process".into(), "-Xzygote".into(), "/system/bin".into(), "--zygote".into(), "--start-system-server".into()], disabled: false, oneshot: false },
    ];
    save_services(&paths.services_file, &default_svcs)?;
    Ok(meta)
}
