//! Minimal Android `NativeDaemonConnector` socket responders for `/dev/socket/netd` and `/dev/socket/vold`.
//! Prevents `NetworkManagementService` and `MountService` from stalling `SystemServer` boot.

use std::fs;
use std::io::{self, Read, Write};
use std::os::unix::net::UnixListener;
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::thread::{self, JoinHandle};
use std::time::Duration;

pub struct DaemonStubs {
    stop: Arc<AtomicBool>,
    joins: Vec<JoinHandle<()>>,
}

impl DaemonStubs {
    pub fn stop(self) {
        self.stop.store(true, Ordering::Relaxed);
        for j in self.joins { let _ = j.join(); }
    }
}

fn reply_for(line: &str, data_on: bool) -> String {
    let mut parts = line.split_whitespace();
    let seq = parts.next().unwrap_or("0");
    let cmd = parts.next().unwrap_or("");
    let sub = parts.next().unwrap_or("");
    if cmd == "interface" && sub == "list" {
        return format!("110 {seq} lo\0110 {seq} rmnet0\0200 {seq} Interface list completed\0");
    }
    if cmd == "interface" && sub == "getcfg" {
        let iface = parts.next().unwrap_or("");
        if iface == "rmnet0" && data_on {
            return format!("213 {seq} 02:00:00:00:00:00 10.0.2.15 24 up broadcast running multicast\0");
        }
        return format!("213 {seq} 02:00:00:00:00:00 0.0.0.0 0 down\0");
    }
    if cmd == "volume" && sub == "list" {
        return format!("110 {seq} 0 sdcard /mnt/sdcard 4\0200 {seq} Volumes listed.\0");
    }
    format!("200 {seq} 0\0")
}

fn spawn_one(sock_path: std::path::PathBuf, stop: Arc<AtomicBool>, data_flag: Arc<AtomicBool>) -> io::Result<JoinHandle<()>> {
    if sock_path.exists() { let _ = fs::remove_file(&sock_path); }
    if let Some(p) = sock_path.parent() { fs::create_dir_all(p)?; }
    let listener = UnixListener::bind(&sock_path)?;
    listener.set_nonblocking(true)?;
    Ok(thread::spawn(move || {
        while !stop.load(Ordering::Relaxed) {
            match listener.accept() {
                Ok((mut conn, _)) => {
                    let _ = conn.set_read_timeout(Some(Duration::from_millis(200)));
                    let mut acc = Vec::new();
                    let mut buf = [0u8; 512];
                    while !stop.load(Ordering::Relaxed) {
                        match conn.read(&mut buf) {
                            Ok(0) => break,
                            Ok(n) => {
                                acc.extend_from_slice(&buf[..n]);
                                while let Some(pos) = acc.iter().position(|&b| b == 0 || b == b'\n') {
                                    let msg = String::from_utf8_lossy(&acc[..pos]).trim().to_string();
                                    acc.drain(..=pos);
                                    if !msg.is_empty() && conn.write_all(reply_for(&msg, data_flag.load(Ordering::Relaxed)).as_bytes()).is_err() { break; }
                                }
                            }
                            Err(ref e) if e.kind() == io::ErrorKind::WouldBlock || e.kind() == io::ErrorKind::TimedOut => continue,
                            Err(_) => break,
                        }
                    }
                }
                Err(ref e) if e.kind() == io::ErrorKind::WouldBlock => thread::sleep(Duration::from_millis(25)),
                Err(_) => break,
            }
        }
    }))
}

pub fn start_daemon_stubs(root: &Path) -> DaemonStubs {
    start_daemon_stubs_with_data(root, Arc::new(AtomicBool::new(true)))
}

pub fn start_daemon_stubs_with_data(root: &Path, data_flag: Arc<AtomicBool>) -> DaemonStubs {
    let stop = Arc::new(AtomicBool::new(false));
    let mut joins = Vec::new();
    for name in ["netd", "vold", "mdns", "dir_enc_report", "epm"] {
        if let Ok(j) = spawn_one(root.join("dev/socket").join(name), stop.clone(), data_flag.clone()) { joins.push(j); }
    }
    DaemonStubs { stop, joins }
}
