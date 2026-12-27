use crate::store::ImagePaths;
use std::fs;
use std::io;
use std::path::{Path, PathBuf};
use std::process::Command;

pub fn mount_overlay(paths: &ImagePaths) -> io::Result<PathBuf> {
    paths.ensure_dirs()?;
    let opts = format!(
        "lowerdir={},upperdir={},workdir={}",
        paths.rootfs.display(),
        paths.upper.display(),
        paths.work.display()
    );
    let st = Command::new("mount")
        .args(["-t", "overlay", "overlay", "-o", &opts])
        .arg(&paths.merged)
        .status()?;
    if st.success() {
        Ok(paths.merged.clone())
    } else {
        eprintln!("wayclassic: overlayfs mount needs privileges; running directly against rootfs");
        Ok(paths.rootfs.clone())
    }
}

pub fn unmount_overlay(paths: &ImagePaths) {
    let _ = Command::new("umount").arg("-l").arg(&paths.merged).status();
}

fn copy_dir_all(src: &Path, dst: &Path) -> io::Result<()> {
    fs::create_dir_all(dst)?;
    for entry in fs::read_dir(src)? {
        let e = entry?;
        let ty = e.file_type()?;
        let to = dst.join(e.file_name());
        if ty.is_dir() { copy_dir_all(&e.path(), &to)?; } else if ty.is_file() { fs::copy(e.path(), to)?; }
    }
    Ok(())
}

pub fn create_snapshot(paths: &ImagePaths, name: &str) -> io::Result<PathBuf> {
    let snap = paths.snapshots.join(name);
    if snap.exists() { fs::remove_dir_all(&snap)?; }
    copy_dir_all(&paths.upper, &snap)?;
    Ok(snap)
}

pub fn restore_snapshot(paths: &ImagePaths, name: &str) -> io::Result<()> {
    let snap = paths.snapshots.join(name);
    if !snap.is_dir() {
        return Err(io::Error::new(io::ErrorKind::NotFound, format!("snapshot '{name}' not found")));
    }
    if paths.upper.exists() { fs::remove_dir_all(&paths.upper)?; }
    copy_dir_all(&snap, &paths.upper)
}
