//! Lightweight userspace Binder v7 (32-bit IPC) broker over Unix socket for Android 2.3–4.4.
//! Android 5.0+ (API 21+) uses real Linux kernel `binderfs` (protocol v8) directly.

use std::collections::HashMap;
use std::fs;
use std::io::{self, Read, Write};
use std::os::unix::net::{UnixListener, UnixStream};
use std::path::Path;
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering};
use std::sync::{Arc, Mutex};
use std::thread::{self, JoinHandle};
use std::time::Duration;

pub const B32_HELLO: u32 = 1;
pub const B32_SET_CTX_MGR: u32 = 2;
pub const B32_TRANSACT: u32 = 3;
pub const B32_REPLY: u32 = 4;

pub struct Binder32Handle {
    stop: Arc<AtomicBool>,
    join: Option<JoinHandle<()>>,
}

impl Binder32Handle {
    pub fn stop(mut self) {
        self.stop.store(true, Ordering::Relaxed);
        if let Some(j) = self.join.take() { let _ = j.join(); }
    }
}

pub fn start_binder32(sock_path: &Path) -> io::Result<Binder32Handle> {
    if sock_path.exists() { let _ = fs::remove_file(sock_path); }
    if let Some(p) = sock_path.parent() { fs::create_dir_all(p)?; }
    let listener = UnixListener::bind(sock_path)?;
    listener.set_nonblocking(true)?;
    let stop = Arc::new(AtomicBool::new(false));
    let stop_bg = stop.clone();
    let clients: Arc<Mutex<HashMap<u32, UnixStream>>> = Arc::new(Mutex::new(HashMap::new()));
    let ctx_mgr = Arc::new(AtomicU32::new(0));
    let next_id = Arc::new(AtomicU32::new(1));

    let join = thread::spawn(move || {
        while !stop_bg.load(Ordering::Relaxed) {
            match listener.accept() {
                Ok((stream, _)) => {
                    let cid = next_id.fetch_add(1, Ordering::Relaxed);
                    if let Ok(dup) = stream.try_clone() { clients.lock().unwrap().insert(cid, dup); }
                    let (cl, mgr) = (clients.clone(), ctx_mgr.clone());
                    thread::spawn(move || serve_client(cid, stream, cl, mgr));
                }
                Err(ref e) if e.kind() == io::ErrorKind::WouldBlock => thread::sleep(Duration::from_millis(20)),
                Err(_) => break,
            }
        }
    });
    Ok(Binder32Handle { stop, join: Some(join) })
}

fn serve_client(cid: u32, mut stream: UnixStream, clients: Arc<Mutex<HashMap<u32, UnixStream>>>, ctx_mgr: Arc<AtomicU32>) {
    let mut hdr = [0u8; 16]; // [op:u32, target:u32, code:u32, len:u32]
    while stream.read_exact(&mut hdr).is_ok() {
        let op = u32::from_le_bytes(hdr[0..4].try_into().unwrap());
        let target = u32::from_le_bytes(hdr[4..8].try_into().unwrap());
        let code = u32::from_le_bytes(hdr[8..12].try_into().unwrap());
        let len = u32::from_le_bytes(hdr[12..16].try_into().unwrap()).min(262_144) as usize;
        let mut payload = vec![0u8; len];
        if len > 0 && stream.read_exact(&mut payload).is_err() { break; }
        match op {
            B32_HELLO => { let _ = stream.write_all(&cid.to_le_bytes()); }
            B32_SET_CTX_MGR => { ctx_mgr.store(cid, Ordering::Relaxed); let _ = stream.write_all(&0u32.to_le_bytes()); }
            B32_TRANSACT | B32_REPLY => {
                let dest_id = if target == 0 { ctx_mgr.load(Ordering::Relaxed) } else { target };
                if let Some(mut dst) = clients.lock().unwrap().get(&dest_id).and_then(|s| s.try_clone().ok()) {
                    let mut fwd = [0u8; 16];
                    fwd[0..4].copy_from_slice(&op.to_le_bytes());
                    fwd[4..8].copy_from_slice(&cid.to_le_bytes());
                    fwd[8..12].copy_from_slice(&code.to_le_bytes());
                    fwd[12..16].copy_from_slice(&(len as u32).to_le_bytes());
                    let _ = dst.write_all(&fwd);
                    if !payload.is_empty() { let _ = dst.write_all(&payload); }
                }
            }
            _ => {}
        }
    }
    clients.lock().unwrap().remove(&cid);
}
