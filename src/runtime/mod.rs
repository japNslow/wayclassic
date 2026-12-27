pub mod binderfs;
pub mod fixer;
pub mod overlay;
pub mod runner;

use crate::importer::init_rc::load_services;
use crate::protocol::init_fb_file;
use crate::store::{load_meta, ImagePaths};
use std::fs;
use std::io;
use std::path::{Path, PathBuf};
use std::process::Child;

fn find_asset(rel: &str) -> PathBuf {
    let local = PathBuf::from(rel);
    if local.exists() { return local; }
    if let Ok(exe) = std::env::current_exe() {
        if let Some(dir) = exe.parent() {
            let p = dir.join(rel);
            if p.exists() { return p; }
        }
    }
    local
}

pub fn run_vm(id: &str, dry_run: bool) -> io::Result<()> {
    let paths = ImagePaths::for_id(id);
    let meta = load_meta(&paths.meta_file)?;
    println!("Starting wayclassic container '{}' — {} (Android {} / API {}, {}, binder={})",
        meta.id, meta.name, meta.release, meta.api, meta.abi, meta.binder_mode);

    let root = overlay::mount_overlay(&paths)?;
    fixer::prepare_tree(&root, &find_asset("build/guest"))?;
    let binder_dir = root.join("dev/binderfs");
    if meta.binder_mode == "binderfs" {
        let nodes: &[&str] = if meta.api >= 26 { &["binder", "hwbinder", "vndbinder"] } else { &["binder"] };
        if let Err(e) = binderfs::setup_binderfs(&binder_dir, nodes) {
            eprintln!("wayclassic: binderfs note: {e}");
        }
    }

    let fb_path = paths.run.join("fb0");
    let input_sock = paths.run.join("input.sock");
    let _fb = init_fb_file(&fb_path, meta.width, meta.height)?;
    let display_bin = find_asset("build/wayclassic-display");
    let mut display_child = if display_bin.is_file() {
        Some(runner::spawn_display(&display_bin, &fb_path, &input_sock, &format!("wayclassic — {}", meta.name))?)
    } else {
        eprintln!("wayclassic: display binary missing (run `make display`)");
        None
    };

    let mut children: Vec<(String, Child)> = Vec::new();
    if !dry_run {
        for svc in load_services(&paths.services_file).unwrap_or_default() {
            if svc.disabled { continue; }
            match runner::spawn_guest_service(&root, &paths.run, &meta, &fb_path, &svc) {
                Ok(ch) => { println!("  [+] started {} (pid {})", svc.name, ch.id()); children.push((svc.name, ch)); }
                Err(e) => eprintln!("  [!] skip {}: {}", svc.name, e),
            }
        }
    }
    if let Some(ref mut disp) = display_child { let _ = disp.wait(); }
    for (name, mut ch) in children { let _ = ch.kill(); let _ = ch.wait(); println!("  [-] stopped {name}"); }
    binderfs::teardown_binderfs(&binder_dir);
    overlay::unmount_overlay(&paths);
    Ok(())
}

pub fn install_apk(id: &str, apk: &Path) -> io::Result<()> {
    let paths = ImagePaths::for_id(id);
    let meta = load_meta(&paths.meta_file)?;
    let dst = paths.upper.join("data/local/tmp/install.apk");
    if let Some(p) = dst.parent() { fs::create_dir_all(p)?; }
    fs::copy(apk, &dst)?;
    let code = runner::run_guest_cmd(&paths.rootfs, &meta, &["/system/bin/pm".into(), "install".into(), "-r".into(), "/data/local/tmp/install.apk".into()])?;
    println!("pm install exited with code {code}");
    Ok(())
}
