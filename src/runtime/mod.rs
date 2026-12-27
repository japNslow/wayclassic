pub mod app_runner;
pub mod binder32;
pub mod binderfs;
pub mod elf;
pub mod fixer;
pub mod input;
pub mod overlay;
pub mod prop_area;
pub mod runner;

use crate::importer::init_rc::load_services;
use crate::importer::prop;
use crate::protocol::init_fb_file;
use crate::store::{load_meta, ImagePaths};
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
    let mut props = prop::load_build_prop(&root);
    props.entry("ro.kernel.qemu".into()).or_insert_with(|| "1".into());
    props.entry("ro.debuggable".into()).or_insert_with(|| "1".into());
    let prop_count = prop_area::write_prop_area(&root.join("dev/__properties__"), meta.api, &props)?;
    println!("  [+] prepared /dev/__properties__ ({prop_count} entries, api={})", meta.api);

    let binder_dir = root.join("dev/binderfs");
    let mut b32_handle = None;
    let b32_sock = paths.run.join("binder32.sock");
    if meta.binder_mode == "binderfs" {
        let nodes: &[&str] = if meta.api >= 26 { &["binder", "hwbinder", "vndbinder"] } else { &["binder"] };
        if let Err(e) = binderfs::setup_binderfs(&binder_dir, nodes) { eprintln!("wayclassic: binderfs note: {e}"); }
    } else {
        b32_handle = binder32::start_binder32(&b32_sock).ok();
        println!("  [+] started binder32 (Binder v7) at {}", b32_sock.display());
    }

    let fb_path = paths.run.join("fb0");
    let input_sock = paths.run.join("input.sock");
    let _fb = init_fb_file(&fb_path, meta.width, meta.height)?;
    let input_srv = input::start_input_server(&input_sock, &root.join("dev/input/event0"), meta.abi == "arm64-v8a").ok();
    let display_bin = find_asset("build/wayclassic-display");
    let mut display_child = if display_bin.is_file() {
        Some(runner::spawn_display(&display_bin, &fb_path, &input_sock, &format!("wayclassic 0.2 — {}", meta.name))?)
    } else {
        eprintln!("wayclassic: display binary missing (run `make display`)"); None
    };

    let mut children: Vec<(String, Child)> = Vec::new();
    let b32_arg = if b32_handle.is_some() { Some(b32_sock.as_path()) } else { None };
    if !dry_run {
        for svc in load_services(&paths.services_file).unwrap_or_default() {
            if svc.disabled { continue; }
            match runner::spawn_guest_service(&root, &paths.run, &meta, &fb_path, b32_arg, &svc) {
                Ok(ch) => { println!("  [+] started {} (pid {})", svc.name, ch.id()); children.push((svc.name, ch)); }
                Err(e) => eprintln!("  [!] skip {}: {}", svc.name, e),
            }
        }
    }
    if let Some(ref mut disp) = display_child { let _ = disp.wait(); }
    for (name, mut ch) in children { let _ = ch.kill(); let _ = ch.wait(); println!("  [-] stopped {name}"); }
    if let Some(h) = input_srv { h.stop(); }
    if let Some(h) = b32_handle { h.stop(); }
    binderfs::teardown_binderfs(&binder_dir);
    overlay::unmount_overlay(&paths);
    Ok(())
}

pub fn install_apk(id: &str, apk: &Path) -> io::Result<()> {
    let code = app_runner::run_app(id, apk, None)?;
    println!("pm install exited with code {code}");
    Ok(())
}
