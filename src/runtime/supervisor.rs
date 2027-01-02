use super::prop_service::PropEvent;
use super::runner;
use crate::importer::init_rc::ServiceSpec;
use crate::store::ImageMeta;
use std::collections::BTreeMap;
use std::path::{Path, PathBuf};
use std::process::Child;
use std::sync::mpsc::Receiver;
use std::sync::{Arc, Mutex};
use std::thread::{self, JoinHandle};

const CORE_ALLOWLIST: &[&str] = &[
    "servicemanager", "surfaceflinger", "zygote", "media", "drm", "installd", "keystore", "bootanim", "samsungani", "shutdownanim",
];

pub fn apply_touchwiz_props(props: &mut BTreeMap<String, String>) {
    super::profiles::apply_profile_props(super::profiles::RomFamily::TouchWiz, 19, props);
}

pub fn ordered_core_services(svcs: &[ServiceSpec]) -> Vec<ServiceSpec> {
    let mut out = Vec::new();
    for want in CORE_ALLOWLIST {
        if *want == "bootanim" || *want == "samsungani" || *want == "shutdownanim" { continue; }
        if let Some(s) = svcs.iter().find(|s| s.name == *want && !s.disabled) {
            out.push(s.clone());
            if *want == "servicemanager" {
                out.push(ServiceSpec { name: "wc_healthd".into(), argv: vec!["/system/bin/wc_healthd".into()], disabled: false, oneshot: false });
            }
        }
    }
    out
}

pub fn resolve_ctl_service(name: &str, svcs: &[ServiceSpec], root: &Path) -> Option<ServiceSpec> {
    if let Some(s) = svcs.iter().find(|s| s.name == name) { return Some(s.clone()); }
    for (alias, bin) in [
        ("bootanim", "/system/bin/bootanimation"),
        ("samsungani", "/system/bin/samsungani"),
        ("shutdownanim", "/system/bin/bootanimation"),
    ] {
        if name == alias && root.join(bin.trim_start_matches('/')).is_file() {
            return Some(ServiceSpec { name: name.into(), argv: vec![bin.into()], disabled: false, oneshot: false });
        }
    }
    None
}

pub fn spawn_prop_event_loop(
    rx: Receiver<PropEvent>, svcs: Vec<ServiceSpec>, root: PathBuf, run_dir: PathBuf,
    meta: ImageMeta, fb_path: PathBuf, b32_sock: Option<PathBuf>, children: Arc<Mutex<Vec<(String, Child)>>>,
) -> JoinHandle<()> {
    thread::spawn(move || {
        let mut shutting_down = false;
        let finish_poweroff = |rd: &Path, reason: &str, is_reboot: bool| {
            println!("  [*] Android {} ({reason}) — {} container...",
                if is_reboot { "reboot" } else { "shutdown" },
                if is_reboot { "restarting" } else { "powering off" });
            if is_reboot { let _ = std::fs::write(rd.join("reboot"), format!("{reason}\n")); }
            let _ = std::fs::write(rd.join("poweroff"), format!("{reason}\n"));
            if let Ok(sock) = std::os::unix::net::UnixDatagram::unbound() {
                let _ = sock.send_to(b"quit", rd.join("fb0.rot"));
            }
        };
        while let Ok(ev) = rx.recv() {
            match ev {
                PropEvent::CtlStart(name) => {
                    if name == "sdumpstate" { continue; }
                    if shutting_down && (name == "bootanim" || name == "powersnd") { continue; }
                    let already_running = children.lock().unwrap().iter_mut()
                        .any(|(n, ch)| n == &name && matches!(ch.try_wait(), Ok(None)));
                    if already_running { continue; }
                    if let Some(spec) = resolve_ctl_service(&name, &svcs, &root) {
                        match runner::spawn_guest_service(&root, &run_dir, &meta, &fb_path, b32_sock.as_deref(), &spec) {
                            Ok(mut ch) => {
                                println!("  [+] ctl.start {name} (pid {})", ch.id());
                                if name == "shutdown" {
                                    shutting_down = true;
                                    let rd = run_dir.clone();
                                    thread::spawn(move || {
                                        for _ in 0..40 {
                                            if matches!(ch.try_wait(), Ok(Some(_))) { break; }
                                            thread::sleep(std::time::Duration::from_millis(100));
                                        }
                                        let _ = ch.kill(); let _ = ch.wait();
                                        if !rd.join("poweroff").exists() {
                                            println!("  [*] HTC shutdown completed — powering off container...");
                                            let _ = std::fs::write(rd.join("poweroff"), "ctl.start:shutdown\n");
                                            if let Ok(sock) = std::os::unix::net::UnixDatagram::unbound() {
                                                let _ = sock.send_to(b"quit", rd.join("fb0.rot"));
                                            }
                                        }
                                    });
                                } else {
                                    children.lock().unwrap().push((name, ch));
                                }
                            }
                            Err(e) => eprintln!("  [!] ctl.start {name} failed: {e}"),
                        }
                    }
                }
                PropEvent::CtlStop(name) => {
                    let mut list = children.lock().unwrap();
                    list.retain_mut(|(n, ch)| {
                        if n == &name { let _ = ch.kill(); let _ = ch.wait(); println!("  [-] ctl.stop {name}"); false } else { true }
                    });
                }
                PropEvent::BootCompleted => {
                    println!("  [*] sys.boot_completed=1 — Android boot complete!");
                    let mut list = children.lock().unwrap();
                    list.retain_mut(|(n, ch)| {
                        if n == "bootanim" { let _ = ch.kill(); let _ = ch.wait(); println!("  [-] stopped bootanim (boot complete)"); false } else { true }
                    });
                    drop(list);
                    if meta.api <= 10 {
                        let ime_spec = ServiceSpec {
                            name: "wc_ime_init".into(),
                            argv: vec![
                                "/system/bin/service".into(), "call".into(), "input_method".into(), "11".into(),
                                "i32".into(), "0".into(), "i32".into(), "0".into(),
                                "i32".into(), "0".into(), "i32".into(), "0".into(),
                                "s16".into(), "com.android.inputmethod.latin/.LatinIME".into(),
                            ],
                            disabled: false, oneshot: true,
                        };
                        let _ = runner::spawn_guest_service(&root, &run_dir, &meta, &fb_path, b32_sock.as_deref(), &ime_spec);
                    }
                }
                PropEvent::ShutdownRequested(val) => {
                    if !shutting_down {
                        shutting_down = true;
                        let is_reboot = val.starts_with('1') || val.starts_with("reboot");
                        println!("  [*] sys.shutdown.requested={val} ({}) — playing farewell animation...",
                            if is_reboot { "reboot" } else { "shutdown" });
                        let rd = run_dir.clone();
                        thread::spawn(move || {
                            thread::sleep(std::time::Duration::from_secs(6));
                            if !rd.join("poweroff").exists() {
                                println!("  [*] Farewell animation finished — {} container...",
                                    if is_reboot { "restarting" } else { "powering off" });
                                if is_reboot { let _ = std::fs::write(rd.join("reboot"), format!("reboot-timeout:{val}\n")); }
                                let _ = std::fs::write(rd.join("poweroff"), format!("shutdown-timeout:{val}\n"));
                                if let Ok(sock) = std::os::unix::net::UnixDatagram::unbound() {
                                    let _ = sock.send_to(b"quit", rd.join("fb0.rot"));
                                }
                            }
                        });
                    }
                }
                PropEvent::PowerOff(reason) => {
                    let is_reboot = reason.starts_with("reboot");
                    finish_poweroff(&run_dir, &reason, is_reboot);
                    break;
                }
            }
        }
    })
}
