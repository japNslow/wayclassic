pub mod app_runner;
pub mod binder32;
pub mod binderfs;
pub mod daemons;
pub mod dnsproxy;
pub mod elf;
pub mod fixer;
pub mod input;
pub mod logtail;
pub mod namespace;
pub mod overlay;
pub mod profiles;
pub mod prop_area;
pub mod prop_service;
pub mod ril_pdu;
pub mod ril_sim;
pub mod rild;
pub mod runner;
pub mod supervisor;

use crate::importer::init_rc::load_services;
use crate::importer::prop;
use crate::protocol::init_fb_file_with_splash;
use crate::store::{load_meta, ImagePaths};
use std::io;
use std::path::{Path, PathBuf};
use std::process::{Child, Command};
use std::sync::{mpsc, Arc, Mutex};
use std::thread;
use std::time::Duration;

fn find_asset(rel: &str) -> PathBuf {
    let local = PathBuf::from(rel);
    if local.exists() { return local; }
    if let Ok(exe) = std::env::current_exe() {
        for anc in exe.ancestors().skip(1).take(4) {
            let p = anc.join(rel);
            if p.exists() { return p; }
        }
    }
    local
}

#[derive(Debug, Default, Clone, Copy)]
pub struct RunOpts {
    pub dry_run: bool,
    pub panel: bool,
    pub verbose: bool,
    pub strace: bool,
}

pub fn run_vm(id: &str, opts: RunOpts) -> io::Result<()> {
    if !namespace::in_pidns() && namespace::pidns_supported() {
        if let Ok(exe) = std::env::current_exe() {
            let reboot_marker = ImagePaths::for_id(id).run.join("reboot");
            loop {
                let _ = std::fs::remove_file(&reboot_marker);
                let mut ucmd = Command::new("unshare");
                ucmd.args(["-Urmpf", "--mount-proc", "--"]).arg(&exe).arg("run").arg(id);
                if opts.dry_run { ucmd.arg("--dry-run"); }
                if opts.panel { ucmd.arg("--panel"); }
                if opts.verbose { ucmd.arg("--verbose"); ucmd.env("WC_DEBUG", "1"); }
                if opts.strace { ucmd.arg("--strace"); ucmd.env("WC_STRACE", "1"); }
                let st = ucmd.env("WAYCLASSIC_IN_PIDNS", "1").status()?;
                if reboot_marker.exists() {
                    let _ = std::fs::remove_file(&reboot_marker);
                    println!("  [*] Rebooting wayclassic container '{id}'...");
                    thread::sleep(Duration::from_millis(300));
                    continue;
                }
                if !st.success() {
                    return Err(io::Error::new(io::ErrorKind::Other, format!("container exited with {st}")));
                }
                return Ok(());
            }
        }
    }
    let paths = ImagePaths::for_id(id);
    let meta = load_meta(&paths.meta_file)?;
    println!("Starting wayclassic container '{}' — {} (Android {} / API {}, {}, binder={})",
        meta.id, meta.name, meta.release, meta.api, meta.abi, meta.binder_mode);

    let root = overlay::mount_overlay(&paths)?;
    let mut props = prop::load_build_prop(&root);
    let family = profiles::detect_family(&meta, &props);
    fixer::prepare_tree(&root, &find_asset("build/guest"), meta.api)?;
    let _ = fixer::park_profile_apks(&root, profiles::profile_park_apks(family));
    if namespace::in_pidns() {
        let qbin = if meta.abi == "arm64-v8a" { "qemu-aarch64" } else { "qemu-arm" };
        namespace::setup_container_mounts(&root, &paths.run, qbin);
    }
    profiles::apply_profile_props(family, meta.api, &mut props);
    let (prop_tx, prop_rx) = mpsc::channel();
    let prop_srv = prop_service::start_prop_service(&root, meta.api, props, prop_tx)?;
    let data_enabled = Arc::new(std::sync::atomic::AtomicBool::new(true));
    let daemon_stubs = daemons::start_daemon_stubs_with_data(&root, data_enabled.clone());
    let ril_srv = rild::start_rild_with_data(
        &root, &paths.run.join("modem.sock"), family == profiles::RomFamily::TouchWiz, meta.api, data_enabled.clone(),
    ).ok();
    let net_sock = paths.run.join("net.sock");
    let net_srv = dnsproxy::start_net_proxy(&net_sock, &paths.base.join("nxdomain.txt"), data_enabled).ok();
    println!("  [+] started /dev/socket/{{property_service,netd,vold,rild}} + virtual mobile DNS ({})", net_sock.display());

    let binder_dir = root.join("dev/binderfs");
    let mut b32_handle = None;
    let mut binderd_child: Option<Child> = None;
    let b32_sock = paths.run.join("binder32.sock");
    if meta.binder_mode == "binderfs" {
        let nodes: &[&str] = if meta.api >= 26 { &["binder", "hwbinder", "vndbinder"] } else { &["binder"] };
        if let Err(e) = binderfs::setup_binderfs(&binder_dir, nodes) { eprintln!("wayclassic: binderfs note: {e}"); }
    } else {
        let binderd_bin = find_asset("build/wayclassic-binderd");
        if binderd_bin.is_file() {
            let _ = std::fs::remove_file(&b32_sock);
            binderd_child = Command::new(&binderd_bin).arg(&b32_sock).spawn().ok();
            for _ in 0..20 { if b32_sock.exists() { break; } thread::sleep(Duration::from_millis(25)); }
            println!("  [+] started wayclassic-binderd (Binder v7) at {}", b32_sock.display());
        } else {
            b32_handle = binder32::start_binder32(&b32_sock).ok();
            println!("  [+] started fallback binder32 at {}", b32_sock.display());
        }
    }

    let audio_sock = paths.run.join("audio.sock");
    let audio_bin = find_asset("build/wayclassic-audio");
    let audio_child: Option<Child> = if audio_bin.is_file() {
        let _ = std::fs::remove_file(&audio_sock);
        let ch = runner::spawn_audio_server(&audio_bin, &audio_sock).ok();
        for _ in 0..20 { if audio_sock.exists() { break; } thread::sleep(Duration::from_millis(25)); }
        println!("  [+] started wayclassic-audio (SDL2/PipeWire) at {}", audio_sock.display());
        ch
    } else { None };

    let fb_path = paths.run.join("fb0");
    let _ = std::fs::remove_file(paths.run.join("poweroff"));
    let _fb = init_fb_file_with_splash(&fb_path, meta.width, meta.height, Some(&root))?;

    let gl_sock = paths.run.join("gl.sock");
    let gl_bin = find_asset("build/wayclassic-gl");
    let gl_child: Option<Child> = if gl_bin.is_file() {
        let _ = std::fs::remove_file(&gl_sock);
        let ch = runner::spawn_gl_server(&gl_bin, &gl_sock, &fb_path).ok();
        for _ in 0..20 { if gl_sock.exists() { break; } thread::sleep(Duration::from_millis(25)); }
        println!("  [+] started wayclassic-gl (Intel Iris Xe GLES 2.0 + host HWC) at {}", gl_sock.display());
        ch
    } else { None };

    let input_sock = paths.run.join("input.sock");
    let evdev_sock = paths.run.join("event0.sock");
    let input_srv = input::start_input_server(&input_sock, &evdev_sock, &root.join("dev/input/event0"), meta.abi == "arm64-v8a", meta.api <= 13).ok();
    let display_bin = find_asset("build/wayclassic-display");
    let mut display_child = if display_bin.is_file() {
        Some(runner::spawn_display(&display_bin, &fb_path, &input_sock, &format!("wayclassic 0.2.1 — {}", meta.name))?)
    } else {
        eprintln!("wayclassic: display binary missing (run `make display`)"); None
    };
    let recorder = find_asset("display/wayclassic_record.py");
    let rec_child = if display_child.is_some() && recorder.is_file() {
        let _ = std::fs::remove_file(paths.run.join("fb0.active"));
        match Command::new("python3").arg(recorder).arg(&paths.run)
            .arg(paths.shared.join("Movies/ScreenRecorder")).arg(meta.api.to_string())
            .stdin(std::process::Stdio::piped()).spawn() {
            Ok(child) => Some(child),
            Err(e) => { eprintln!("wayclassic: recording unavailable: {e}"); None }
        }
    } else { None };
    let modem_sock = paths.run.join("modem.sock");
    let panel_script = find_asset("display/wayclassic_panel.py");
    let panel_child: Option<Child> = if opts.panel && display_child.is_some() && panel_script.is_file() {
        match runner::spawn_panel(&panel_script, &input_sock, &modem_sock, &meta.name) {
            Ok(ch) => { println!("  [+] started wayclassic GUI panel (--panel)"); Some(ch) }
            Err(e) => { eprintln!("  [!] GUI panel unavailable: {e}"); None }
        }
    } else { None };
    let log_tail = if opts.verbose || opts.strace {
        println!("  [+] verbose live stream enabled (logcat + service logs{})", if opts.strace { " + qemu -strace" } else { "" });
        Some(logtail::start_log_tail(&root, &paths.run, true))
    } else { None };

    let all_svcs = load_services(&paths.services_file).unwrap_or_default();
    let children: Arc<Mutex<Vec<(String, Child)>>> = Arc::new(Mutex::new(Vec::new()));
    let b32_opt = if binderd_child.is_some() || b32_handle.is_some() { Some(b32_sock.clone()) } else { None };
    let _ev_loop = supervisor::spawn_prop_event_loop(
        prop_rx, all_svcs.clone(), root.clone(), paths.run.clone(), meta.clone(), fb_path.clone(), b32_opt.clone(), children.clone(),
    );
    if !opts.dry_run {
        for svc in supervisor::ordered_core_services(&all_svcs) {
            match runner::spawn_guest_service(&root, &paths.run, &meta, &fb_path, b32_opt.as_deref(), &svc) {
                Ok(ch) => { println!("  [+] started {} (pid {})", svc.name, ch.id()); children.lock().unwrap().push((svc.name.clone(), ch)); }
                Err(e) => eprintln!("  [!] skip {}: {}", svc.name, e),
            }
            let wait_ms = match svc.name.as_str() { "servicemanager" => 350, "surfaceflinger" => 500, _ => 100 };
            thread::sleep(Duration::from_millis(wait_ms));
        }
    }
    if let Some(ref mut disp) = display_child { let _ = disp.wait(); }
    // wait() closes the control pipe. Let FFmpeg finish the MP4 before PID namespace teardown.
    if let Some(mut rec) = rec_child { let _ = rec.wait(); }
    if let Some(lt) = log_tail { lt.stop(); }
    if let Some(mut pnl) = panel_child { let _ = pnl.kill(); let _ = pnl.wait(); }
    for (name, mut ch) in std::mem::take(&mut *children.lock().unwrap()) {
        let _ = ch.kill(); let _ = ch.wait(); println!("  [-] stopped {name}");
    }
    prop_srv.stop();
    daemon_stubs.stop();
    if let Some(n) = net_srv { n.stop(); }
    if let Some(r) = ril_srv { r.stop(); }
    if let Some(mut bd) = binderd_child { let _ = bd.kill(); let _ = bd.wait(); }
    if let Some(mut gl) = gl_child { let _ = gl.kill(); let _ = gl.wait(); }
    if let Some(mut au) = audio_child { let _ = au.kill(); let _ = au.wait(); }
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
