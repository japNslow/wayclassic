//! Android `/dev/socket/property_service` server (protocol v1 for Android 2.3–7.x).
//! Ported from AEmulator's `PropService.kt` (https://github.com/uxazu/aemulator, GPL-3.0).

use super::prop_area;
use std::collections::BTreeMap;
use std::fs;
use std::io::{self, Read};
use std::os::unix::net::UnixListener;
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::mpsc::Sender;
use std::sync::{Arc, Mutex};
use std::thread::{self, JoinHandle};
use std::time::Duration;

#[derive(Debug, Clone)]
pub enum PropEvent {
    CtlStart(String),
    CtlStop(String),
    BootCompleted,
    ShutdownRequested(String),
    PowerOff(String),
}

pub struct PropServiceHandle {
    stop: Arc<AtomicBool>,
    join: Option<JoinHandle<()>>,
}

impl PropServiceHandle {
    pub fn stop(mut self) {
        self.stop.store(true, Ordering::Relaxed);
        if let Some(j) = self.join.take() { let _ = j.join(); }
    }
}

fn cstr(slice: &[u8]) -> String {
    let end = slice.iter().position(|&b| b == 0).unwrap_or(slice.len());
    String::from_utf8_lossy(&slice[..end]).to_string()
}

pub fn start_prop_service(
    root: &Path, api: u32, initial_props: BTreeMap<String, String>, tx: Sender<PropEvent>,
) -> io::Result<PropServiceHandle> {
    let sock_path = root.join("dev/socket/property_service");
    if sock_path.exists() { let _ = fs::remove_file(&sock_path); }
    if let Some(p) = sock_path.parent() { fs::create_dir_all(p)?; }
    let prop_file = root.join("dev/__properties__");
    prop_area::write_prop_area(&prop_file, api, &initial_props)?;

    let listener = UnixListener::bind(&sock_path)?;
    listener.set_nonblocking(true)?;
    let stop = Arc::new(AtomicBool::new(false));
    let stop_bg = stop.clone();
    let state = Arc::new(Mutex::new(initial_props));
    let root_dir = root.to_path_buf();

    let join = thread::spawn(move || {
        while !stop_bg.load(Ordering::Relaxed) {
            match listener.accept() {
                Ok((mut conn, _)) => {
                    let mut pkt = [0u8; 128];
                    if conn.read_exact(&mut pkt).is_ok() {
                        let cmd = u32::from_le_bytes(pkt[0..4].try_into().unwrap());
                        let name = cstr(&pkt[4..36]);
                        let val = cstr(&pkt[36..128]);
                        if cmd == 1 && !name.is_empty() {
                            if name == "ctl.start" || name == "ctl.restart" {
                                let _ = tx.send(PropEvent::CtlStart(val));
                            } else if name == "ctl.stop" {
                                let _ = tx.send(PropEvent::CtlStop(val));
                            } else {
                                let mut map = state.lock().unwrap();
                                if !(name.starts_with("ro.") && map.contains_key(&name)) {
                                    map.insert(name.clone(), val.clone());
                                    let _ = prop_area::write_prop_area(&prop_file, api, &map);
                                    if name.starts_with("persist.") {
                                        let pd = root_dir.join("data/property");
                                        let _ = fs::create_dir_all(&pd);
                                        let _ = fs::write(pd.join(&name), &val);
                                    }
                                    if (name == "sys.boot_completed" || name == "dev.bootcomplete") && val == "1" {
                                        let _ = tx.send(PropEvent::BootCompleted);
                                    } else if name == "sys.shutdown.requested" && !val.is_empty() {
                                        let _ = tx.send(PropEvent::ShutdownRequested(val));
                                    } else if name == "sys.powerctl" && (val.starts_with("shutdown") || val.starts_with("reboot")) {
                                        let _ = tx.send(PropEvent::PowerOff(val));
                                    }
                                }
                            }
                        }
                    }
                }
                Err(ref e) if e.kind() == io::ErrorKind::WouldBlock => thread::sleep(Duration::from_millis(20)),
                Err(_) => break,
            }
        }
    });
    Ok(PropServiceHandle { stop, join: Some(join) })
}
