//! Multi-format Android firmware ZIP extractor (CWM/TWRP, Block-OTA `.new.dat.br`, embedded `.img`).
//! Ported from AEmulator's `Importer.kt` (https://github.com/uxazu/aemulator, GPL-3.0).

use super::{boot_img, sparse, transfer_list, updater_script};
use std::fs;
use std::io;
use std::path::Path;
use std::process::Command;

pub fn list_zip_entries(zip_path: &Path) -> io::Result<Vec<String>> {
    let out = Command::new("unzip").args(["-Z1"]).arg(zip_path).output()?;
    if !out.status.success() {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "failed to list ZIP entries"));
    }
    Ok(String::from_utf8_lossy(&out.stdout).lines().map(|l| l.trim().to_string()).filter(|l| !l.is_empty()).collect())
}

pub fn extract_zip_member(zip_path: &Path, entry: &str, dst_dir: &Path) -> io::Result<()> {
    fs::create_dir_all(dst_dir)?;
    let st = Command::new("unzip").args(["-oq"]).arg(zip_path).arg(entry).arg("-d").arg(dst_dir).status()?;
    if !st.success() { return Err(io::Error::new(io::ErrorKind::Other, format!("unzip failed for {entry}"))); }
    Ok(())
}

pub fn extract_firmware_zip(zip_path: &Path, rootfs: &Path, work_dir: &Path) -> io::Result<()> {
    let entries = list_zip_entries(zip_path)?;
    let has_system_dir = entries.iter().any(|e| e.starts_with("system/") && e.len() > 7);
    let has_ota = entries.iter().any(|e| e.ends_with("system.new.dat.br") || e.ends_with("system.new.dat"));
    let has_sys_img = entries.iter().any(|e| e.eq_ignore_ascii_case("system.img") || e.ends_with("/system.img"));

    if has_system_dir {
        println!("  [zip] CWM/TWRP classic layout detected (system/ directory)");
        let st = Command::new("unzip").args(["-oq"]).arg(zip_path).arg("system/*").arg("-d").arg(rootfs).status()?;
        if !st.success() { return Err(io::Error::new(io::ErrorKind::Other, "unzip system/* failed")); }
    } else if has_ota {
        extract_block_ota_zip(zip_path, &entries, rootfs, work_dir)?;
    } else if has_sys_img {
        extract_embedded_img_zip(zip_path, &entries, rootfs, work_dir)?;
    } else {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "no Android system/, system.new.dat(.br), or system.img in ZIP"));
    }

    if let Some(script_entry) = entries.iter().find(|e| e.ends_with("META-INF/com/google/android/updater-script")) {
        let tmp = work_dir.join("meta");
        if extract_zip_member(zip_path, script_entry, &tmp).is_ok() {
            if let Ok(txt) = fs::read_to_string(tmp.join(script_entry)) {
                let acts = updater_script::parse_updater_script(&txt);
                let n = updater_script::apply_script_actions(rootfs, &acts);
                println!("  [zip] updater-script applied: {n} symlinks, {} perms", acts.exec_paths.len());
            }
        }
    }
    if let Some(boot_entry) = entries.iter().find(|e| e.eq_ignore_ascii_case("boot.img") || e.ends_with("/boot.img")) {
        let tmp = work_dir.join("boot");
        if extract_zip_member(zip_path, boot_entry, &tmp).is_ok() {
            if let Ok(raw) = fs::read(tmp.join(boot_entry)) {
                if let Some(rd) = boot_img::extract_ramdisk(&raw) {
                    let n = boot_img::install_ramdisk_files(rootfs, &rd)?;
                    println!("  [zip] boot.img ramdisk extracted: {n} files (init.rc/default.prop)");
                }
            }
        }
    }
    Ok(())
}

fn extract_block_ota_zip(zip_path: &Path, entries: &[String], rootfs: &Path, work_dir: &Path) -> io::Result<()> {
    println!("  [zip] Block-OTA layout detected (*.new.dat / *.new.dat.br + transfer.list)");
    let ota_tmp = work_dir.join("ota");
    fs::create_dir_all(&ota_tmp)?;
    for part in ["system", "vendor", "product", "system_ext", "odm"] {
        let dat_e = entries.iter().find(|e| e.ends_with(&format!("{part}.new.dat.br")) || e.ends_with(&format!("{part}.new.dat")));
        let list_e = entries.iter().find(|e| e.ends_with(&format!("{part}.transfer.list")));
        let (Some(dat_name), Some(list_name)) = (dat_e, list_e) else { continue };
        println!("  [ota] extracting partition '{part}' ({dat_name}) ...");
        extract_zip_member(zip_path, list_name, &ota_tmp)?;
        extract_zip_member(zip_path, dat_name, &ota_tmp)?;
        let list_txt = fs::read_to_string(ota_tmp.join(list_name))?;
        let raw_img = ota_tmp.join(format!("{part}.raw.img"));
        transfer_list::build_from_file(&list_txt, &ota_tmp.join(dat_name), &raw_img)?;
        let dst = if part == "system" || part == "vendor" || part == "odm" { rootfs.join(part) } else { rootfs.join("system").join(part) };
        sparse::extract_ext4(&raw_img, &dst)?;
        let _ = fs::remove_file(&raw_img);
        let _ = fs::remove_file(ota_tmp.join(dat_name));
    }
    Ok(())
}

fn extract_embedded_img_zip(zip_path: &Path, entries: &[String], rootfs: &Path, work_dir: &Path) -> io::Result<()> {
    println!("  [zip] Embedded partition image layout detected");
    let img_tmp = work_dir.join("img");
    fs::create_dir_all(&img_tmp)?;
    for part in ["system", "vendor"] {
        let target = format!("{part}.img");
        let Some(entry) = entries.iter().find(|e| e.eq_ignore_ascii_case(&target) || e.ends_with(&format!("/{target}"))) else { continue };
        extract_zip_member(zip_path, entry, &img_tmp)?;
        let img_path = img_tmp.join(entry);
        let dst = rootfs.join(part);
        if sparse::is_sparse(&img_path)? {
            let raw = img_tmp.join(format!("{part}.raw.img"));
            sparse::unsparse(&img_path, &raw)?;
            sparse::extract_ext4(&raw, &dst)?;
            let _ = fs::remove_file(&raw);
        } else {
            sparse::extract_ext4(&img_path, &dst)?;
        }
        let _ = fs::remove_file(&img_path);
    }
    Ok(())
}
