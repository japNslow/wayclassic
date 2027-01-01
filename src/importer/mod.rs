pub mod boot_img;
pub mod ftf;
pub mod init_rc;
pub mod odin_tar;
pub mod prop;
pub mod sparse;
pub mod transfer_list;
pub mod updater_script;
pub mod zip_extract;

use crate::store::{save_meta, ImageMeta, ImagePaths};
use init_rc::{save_services, ServiceSpec};
use std::fs;
use std::io;
use std::path::Path;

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
    let tmp_dir = paths.run.join("import_tmp");
    if ext == "zip" {
        zip_extract::extract_firmware_zip(src, &paths.rootfs, &tmp_dir)?;
    } else if ext == "ftf" {
        ftf::extract_sony_ftf(src, &paths.rootfs, &tmp_dir)?;
    } else if ext == "tar" || ext == "md5" {
        odin_tar::extract_odin_tar(src, &paths.rootfs, &tmp_dir)?;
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
        return Err(io::Error::new(io::ErrorKind::InvalidInput, format!("unsupported format .{ext} (use .zip, .ftf, .tar, .tar.md5, or .img)")));
    }
    let _ = fs::remove_dir_all(&tmp_dir);

    let props = prop::load_build_prop(&paths.rootfs);
    let release = props.get("ro.build.version.release").cloned().unwrap_or_else(|| "4.4".into());
    let api = props.get("ro.build.version.sdk").and_then(|s| s.parse().ok()).unwrap_or_else(|| prop::guess_api(&release));
    let has_64 = paths.rootfs.join("system/bin/app_process64").is_file()
        || paths.rootfs.join("system/system/bin/app_process64").is_file()
        || paths.rootfs.join("system/bin/linker64").is_file();
    let abi = props.get("ro.product.cpu.abi").cloned().unwrap_or_else(|| if has_64 { "arm64-v8a".into() } else { "armeabi-v7a".into() });
    let brand = props.get("ro.product.brand").cloned().unwrap_or_else(|| "Generic".into());
    let model = props.get("ro.product.model").cloned().unwrap_or_else(|| id.clone());
    let skin = prop::detect_skin(&props, &paths.rootfs);

    let mut parsed_plan = init_rc::InitPlan::default();
    for rc_rel in ["init.environ.rc", "init.rc", "system/etc/init/hw/init.rc"] {
        if let Ok(txt) = fs::read_to_string(paths.rootfs.join(rc_rel)) {
            let p = init_rc::parse_init_rc(&txt);
            parsed_plan.exports.extend(p.exports);
            parsed_plan.services.extend(p.services);
        }
    }
    let bootclasspath = parsed_plan.exports.get("BOOTCLASSPATH").cloned().unwrap_or_else(|| {
        "/system/framework/core.jar:/system/framework/ext.jar:/system/framework/framework.jar".into()
    });
    let meta = ImageMeta {
        id: id.clone(), name: format!("{brand} {model} ({skin})"), release, api, abi, skin, brand, model,
        width: if api <= 15 { 480 } else { 720 }, height: if api <= 15 { 800 } else { 1280 },
        binder_mode: prop::recommended_binder_mode(api).into(),
        bootclasspath,
        source_file: src.file_name().and_then(|s| s.to_str()).unwrap_or("").into(),
    };
    save_meta(&paths.meta_file, &meta)?;
    let zygote_bin = if has_64 { "/system/bin/app_process64" } else { "/system/bin/app_process" };
    let svcs = if !parsed_plan.services.is_empty() { parsed_plan.services } else {
        vec![
            ServiceSpec { name: "servicemanager".into(), argv: vec!["/system/bin/servicemanager".into()], disabled: false, oneshot: false },
            ServiceSpec { name: "surfaceflinger".into(), argv: vec!["/system/bin/surfaceflinger".into()], disabled: false, oneshot: false },
            ServiceSpec { name: "installd".into(), argv: vec!["/system/bin/installd".into()], disabled: false, oneshot: false },
            ServiceSpec { name: "zygote".into(), argv: vec![zygote_bin.into(), "-Xzygote".into(), "/system/bin".into(), "--zygote".into(), "--start-system-server".into()], disabled: false, oneshot: false },
        ]
    };
    save_services(&paths.services_file, &svcs)?;
    Ok(meta)
}
