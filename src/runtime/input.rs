use std::fs;
use std::io::{self, Read, Write};
use std::os::unix::net::{UnixListener, UnixStream};
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::thread::{self, JoinHandle};
use std::time::Duration;

extern "C" {
    fn clock_gettime(clk_id: i32, tp: *mut [i64; 2]) -> i32;
}

fn monotonic_sec_usec() -> (u64, u64) {
    let mut ts = [0i64; 2];
    unsafe { clock_gettime(1, &mut ts); } // CLOCK_MONOTONIC = 1
    (ts[0].max(0) as u64, (ts[1].max(0) / 1000) as u64)
}

pub const INPUT_TOUCH: u32 = 1;
pub const INPUT_KEY: u32 = 2;

pub struct InputServerHandle {
    stop: Arc<AtomicBool>,
    joins: Vec<JoinHandle<()>>,
}

impl InputServerHandle {
    pub fn stop(self) {
        self.stop.store(true, Ordering::Relaxed);
        for j in self.joins { let _ = j.join(); }
    }
}

/// Encode one Linux `struct input_event` (16 bytes for ARM32, 24 bytes for ARM64).
pub fn encode_evdev(wide64: bool, ev_type: u16, code: u16, value: i32) -> Vec<u8> {
    let (sec, usec) = monotonic_sec_usec();
    let mut buf = Vec::with_capacity(if wide64 { 24 } else { 16 });
    if wide64 {
        buf.extend_from_slice(&sec.to_le_bytes());
        buf.extend_from_slice(&usec.to_le_bytes());
    } else {
        buf.extend_from_slice(&(sec as u32).to_le_bytes());
        buf.extend_from_slice(&(usec as u32).to_le_bytes());
    }
    buf.extend_from_slice(&ev_type.to_le_bytes());
    buf.extend_from_slice(&code.to_le_bytes());
    buf.extend_from_slice(&value.to_le_bytes());
    buf
}

fn push_ev(out: &mut Vec<u8>, wide64: bool, ev_type: u16, code: u16, value: i32) {
    out.extend_from_slice(&encode_evdev(wide64, ev_type, code, value));
}

pub fn start_input_server(sock_path: &Path, evdev_sock: &Path, evdev_node: &Path, wide64: bool, mt_type_a: bool) -> io::Result<InputServerHandle> {
    for p in [sock_path, evdev_sock] {
        if p.exists() { let _ = fs::remove_file(p); }
        if let Some(d) = p.parent() { fs::create_dir_all(d)?; }
    }
    if let Some(d) = evdev_node.parent() { fs::create_dir_all(d)?; }
    let _ = fs::write(evdev_node, b"");
    let listener = UnixListener::bind(sock_path)?;
    listener.set_nonblocking(true)?;
    let ev_listener = UnixListener::bind(evdev_sock)?;
    ev_listener.set_nonblocking(true)?;
    let stop = Arc::new(AtomicBool::new(false));
    let clients: Arc<Mutex<Vec<UnixStream>>> = Arc::new(Mutex::new(Vec::new()));

    let (stop_ev, cli_ev) = (stop.clone(), clients.clone());
    let j_ev = thread::spawn(move || {
        while !stop_ev.load(Ordering::Relaxed) {
            match ev_listener.accept() {
                Ok((s, _)) => { let _ = s.set_nonblocking(true); cli_ev.lock().unwrap().push(s); }
                Err(ref e) if e.kind() == io::ErrorKind::WouldBlock => thread::sleep(Duration::from_millis(25)),
                Err(_) => break,
            }
        }
    });
    let stop_bg = stop.clone();
    let j_in = thread::spawn(move || {
        while !stop_bg.load(Ordering::Relaxed) {
            match listener.accept() {
                Ok((mut stream, _)) => {
                    let cli = clients.clone();
                    thread::spawn(move || {
                        let mut down = false;
                        let mut pkt = [0u8; 20];
                        while stream.read_exact(&mut pkt).is_ok() {
                            let kind = u32::from_le_bytes(pkt[0..4].try_into().unwrap());
                            let x = i32::from_le_bytes(pkt[4..8].try_into().unwrap());
                            let y = i32::from_le_bytes(pkt[8..12].try_into().unwrap());
                            let code = u32::from_le_bytes(pkt[12..16].try_into().unwrap()) as u16;
                            let val = i32::from_le_bytes(pkt[16..20].try_into().unwrap());
                            let mut batch = Vec::with_capacity(112);
                            if kind == INPUT_TOUCH && val != 0 {
                                if mt_type_a {
                                    push_ev(&mut batch, wide64, 3, 0x35, x);
                                    push_ev(&mut batch, wide64, 3, 0x36, y);
                                    push_ev(&mut batch, wide64, 3, 0x30, 20);
                                    push_ev(&mut batch, wide64, 0, 2, 0); // SYN_MT_REPORT
                                    push_ev(&mut batch, wide64, 0, 0, 0); // SYN_REPORT
                                    down = true;
                                } else {
                                    if !down {
                                        push_ev(&mut batch, wide64, 3, 0x2f, 0);
                                        push_ev(&mut batch, wide64, 3, 0x39, 1);
                                        push_ev(&mut batch, wide64, 3, 0x30, 5);
                                        push_ev(&mut batch, wide64, 1, 330, 1);
                                        down = true;
                                    }
                                    push_ev(&mut batch, wide64, 3, 0x35, x);
                                    push_ev(&mut batch, wide64, 3, 0x36, y);
                                    push_ev(&mut batch, wide64, 0, 0, 0);
                                }
                            } else if kind == INPUT_TOUCH {
                                if mt_type_a {
                                    push_ev(&mut batch, wide64, 0, 2, 0); // SYN_MT_REPORT (no contacts = up)
                                    push_ev(&mut batch, wide64, 0, 0, 0); // SYN_REPORT
                                } else {
                                    push_ev(&mut batch, wide64, 3, 0x2f, 0);
                                    push_ev(&mut batch, wide64, 3, 0x39, -1);
                                    push_ev(&mut batch, wide64, 1, 330, 0);
                                    push_ev(&mut batch, wide64, 0, 0, 0);
                                }
                                down = false;
                            } else if kind == INPUT_KEY {
                                push_ev(&mut batch, wide64, 1, code, val);
                                push_ev(&mut batch, wide64, 0, 0, 0);
                            }
                            if !batch.is_empty() {
                                cli.lock().unwrap().retain_mut(|c| c.write_all(&batch).is_ok());
                            }
                        }
                    });
                }
                Err(ref e) if e.kind() == io::ErrorKind::WouldBlock => thread::sleep(Duration::from_millis(20)),
                Err(_) => break,
            }
        }
    });
    Ok(InputServerHandle { stop, joins: vec![j_ev, j_in] })
}
