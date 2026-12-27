//! Samsung Odin `.tar` / `.tar.md5` firmware extractor (TouchWiz 2.3–7.x).
//! Extracts `boot.img` ramdisk and sparse/raw `system.img(.ext4)` without root.

use super::{boot_img, sparse};
use std::fs;
use std::io;
use std::path::Path;
use std::process::Command;

pub fn list_tar_entries(tar_path: &Path) -> io::Result<Vec<String>> {
    let out = Command::new("tar").args(["-tf"]).arg(tar_path).output()?;
    if !out.status.success() {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "failed to read tar/tar.md5 archive"));
    }
    Ok(String::from_utf8_lossy(&out.stdout)
        .lines().map(|l| l.trim().to_string()).filter(|l| !l.is_empty()).collect())
}

pub fn extract_odin_tar(tar_path: &Path, rootfs: &Path, work_dir: &Path) -> io::Result<()> {
    let entries = list_tar_entries(tar_path)?;
    let tmp = work_dir.join("odin");
    fs::create_dir_all(&tmp)?;
    let sys_entry = entries.iter().find(|e| {
        let b = e.rsplit('/').next().unwrap_or(e).to_lowercase();
        b == "system.img.ext4" || b == "system.img"
    }).cloned();
    let boot_entry = entries.iter().find(|e| {
        let b = e.rsplit('/').next().unwrap_or(e).to_lowercase();
        b == "boot.img" || b == "zimage"
    }).cloned();

    let Some(sys_name) = sys_entry else {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "no system.img(.ext4) found inside Odin tar"));
    };
    println!("  [odin] extracting {sys_name} ...");
    let st = Command::new("tar").args(["-xf"]).arg(tar_path).arg("-C").arg(&tmp).arg(&sys_name).status()?;
    if !st.success() { return Err(io::Error::new(io::ErrorKind::Other, "tar extract system failed")); }
    let img_path = tmp.join(&sys_name);
    let sys_dst = rootfs.join("system");
    if sparse::is_sparse(&img_path)? {
        let raw = tmp.join("system.raw.img");
        println!("  [odin] unsparsing Android sparse ext4 image...");
        sparse::unsparse(&img_path, &raw)?;
        sparse::extract_ext4(&raw, &sys_dst)?;
        let _ = fs::remove_file(&raw);
    } else {
        sparse::extract_ext4(&img_path, &sys_dst)?;
    }
    let _ = fs::remove_file(&img_path);

    if let Some(boot_name) = boot_entry {
        println!("  [odin] extracting {boot_name} ramdisk...");
        if Command::new("tar").args(["-xf"]).arg(tar_path).arg("-C").arg(&tmp).arg(&boot_name).status()?.success() {
            if let Ok(raw) = fs::read(tmp.join(&boot_name)) {
                if let Some(rd) = boot_img::extract_ramdisk(&raw) {
                    let n = boot_img::install_ramdisk_files(rootfs, &rd)?;
                    println!("  [odin] boot.img ramdisk extracted: {n} files (init.rc/default.prop)");
                }
            }
        }
    }
    Ok(())
}
