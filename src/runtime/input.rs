use std::fs::{self, OpenOptions};
use std::io::{self, Read, Write};
use std::os::unix::net::UnixListener;
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::thread::{self, JoinHandle};
use std::time::{Duration, SystemTime, UNIX_EPOCH};

pub const INPUT_TOUCH: u32 = 1;
pub const INPUT_KEY: u32 = 2;

pub struct InputServerHandle {
    stop: Arc<AtomicBool>,
    join: Option<JoinHandle<()>>,
}

impl InputServerHandle {
    pub fn stop(mut self) {
        self.stop.store(true, Ordering::Relaxed);
        if let Some(j) = self.join.take() { let _ = j.join(); }
    }
}

/// Encode one Linux `struct input_event` (16 bytes for ARM32, 24 bytes for ARM64).
pub fn encode_evdev(wide64: bool, ev_type: u16, code: u16, value: i32) -> Vec<u8> {
    let now = SystemTime::now().duration_since(UNIX_EPOCH).unwrap_or_default();
    let (sec, usec) = (now.as_secs(), now.subsec_micros() as u64);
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

pub fn start_input_server(sock_path: &Path, evdev_path: &Path, wide64: bool) -> io::Result<InputServerHandle> {
    if sock_path.exists() { let _ = fs::remove_file(sock_path); }
    if let Some(p) = sock_path.parent() { fs::create_dir_all(p)?; }
    if let Some(p) = evdev_path.parent() { fs::create_dir_all(p)?; }
    let listener = UnixListener::bind(sock_path)?;
    listener.set_nonblocking(true)?;
    let stop = Arc::new(AtomicBool::new(false));
    let stop_bg = stop.clone();
    let ev_out = evdev_path.to_path_buf();

    let join = thread::spawn(move || {
        while !stop_bg.load(Ordering::Relaxed) {
            match listener.accept() {
                Ok((mut stream, _)) => {
                    let mut pkt = [0u8; 20]; // [kind, x, y, code, value]
                    while stream.read_exact(&mut pkt).is_ok() {
                        let kind = u32::from_le_bytes(pkt[0..4].try_into().unwrap());
                        let x = i32::from_le_bytes(pkt[4..8].try_into().unwrap());
                        let y = i32::from_le_bytes(pkt[8..12].try_into().unwrap());
                        let code = u32::from_le_bytes(pkt[12..16].try_into().unwrap()) as u16;
                        let val = i32::from_le_bytes(pkt[16..20].try_into().unwrap());
                        if let Ok(mut f) = OpenOptions::new().create(true).append(true).open(&ev_out) {
                            if kind == INPUT_TOUCH {
                                let _ = f.write_all(&encode_evdev(wide64, 3, 53, x));      // EV_ABS ABS_MT_POSITION_X
                                let _ = f.write_all(&encode_evdev(wide64, 3, 54, y));      // EV_ABS ABS_MT_POSITION_Y
                                let _ = f.write_all(&encode_evdev(wide64, 1, 330, val));   // EV_KEY BTN_TOUCH
                                let _ = f.write_all(&encode_evdev(wide64, 0, 0, 0));       // EV_SYN SYN_REPORT
                            } else if kind == INPUT_KEY {
                                let _ = f.write_all(&encode_evdev(wide64, 1, code, val));  // EV_KEY
                                let _ = f.write_all(&encode_evdev(wide64, 0, 0, 0));       // EV_SYN
                            }
                        }
                    }
                }
                Err(ref e) if e.kind() == io::ErrorKind::WouldBlock => thread::sleep(Duration::from_millis(20)),
                Err(_) => break,
            }
        }
    });
    Ok(InputServerHandle { stop, join: Some(join) })
}
