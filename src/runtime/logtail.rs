//! Live terminal tailer for `--verbose` / `--strace` debugging (Android `/dev/log/*` + service logs).

use std::collections::HashMap;
use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::thread::{self, JoinHandle};
use std::time::Duration;

pub struct LogTailHandle {
    stop: Arc<AtomicBool>,
    join: Option<JoinHandle<()>>,
}

impl LogTailHandle {
    pub fn stop(mut self) {
        self.stop.store(true, Ordering::Relaxed);
        if let Some(j) = self.join.take() { let _ = j.join(); }
    }
}

fn color_for(stream: &str, tag: &str, msg: &str) -> &'static str {
    if msg.contains("FATAL") || msg.contains("Exception") || msg.contains("SIGSEGV") || msg.contains("WC_CRASH") { "\x1b[31m" }
    else if tag.contains("ActivityManager") || msg.contains("Start proc") || msg.contains("Displayed ") { "\x1b[32m" }
    else if stream == "radio" || tag.contains("RIL") || tag.contains("Audio") || tag.contains("SurfaceFlinger") { "\x1b[36m" }
    else { "\x1b[90m" }
}

fn dump_android_log(stream: &str, bytes: &[u8]) {
    let mut parts = bytes.split(|&b| b == 0).filter(|s| s.len() > 1);
    while let Some(raw_tag) = parts.next() {
        let Some(raw_msg) = parts.next() else { break; };
        let tag_slice = if raw_tag[0] < 32 { &raw_tag[1..] } else { raw_tag };
        let tag = String::from_utf8_lossy(tag_slice).trim().to_string();
        let msg = String::from_utf8_lossy(raw_msg).trim().to_string();
        if tag.is_empty() || msg.is_empty() || msg.contains("Bad cgroup data") { continue; }
        let c = color_for(stream, &tag, &msg);
        println!("{c}[{stream}:{tag}]\x1b[0m {msg}");
    }
}

pub fn start_log_tail(root: &Path, run_dir: &Path, tail_svc_logs: bool) -> LogTailHandle {
    let stop = Arc::new(AtomicBool::new(false));
    let st = stop.clone();
    let log_dir = root.join("dev/log");
    let run = run_dir.to_path_buf();
    // Guest log files persist in the overlay. Do not replay old crashes
    // (including shutdown-time Binder errors) as part of this boot.
    let mut offsets: HashMap<PathBuf, u64> = HashMap::new();
    for name in ["main", "system", "radio"] {
        let path = log_dir.join(name);
        if let Ok(meta) = path.metadata() { offsets.insert(path, meta.len()); }
    }
    let join = thread::spawn(move || {
        while !st.load(Ordering::Relaxed) {
            for name in ["main", "system", "radio"] {
                let p = log_dir.join(name);
                if let Ok(mut f) = File::open(&p) {
                    let pos = *offsets.get(&p).unwrap_or(&0);
                    let len = f.metadata().map(|m| m.len()).unwrap_or(0);
                    let start = if len < pos { 0 } else { pos };
                    if len > start && f.seek(SeekFrom::Start(start)).is_ok() {
                        let mut buf = vec![0u8; (len - start).min(65536) as usize];
                        if let Ok(n) = f.read(&mut buf) {
                            offsets.insert(p, start + n as u64);
                            dump_android_log(name, &buf[..n]);
                        }
                    }
                }
            }
            if tail_svc_logs {
                if let Ok(rd) = fs::read_dir(&run) {
                    for ent in rd.flatten() {
                        let p = ent.path();
                        if p.extension().and_then(|e| e.to_str()) != Some("log") { continue; }
                        let svc = p.file_stem().and_then(|s| s.to_str()).unwrap_or("svc").to_string();
                        if let Ok(mut f) = File::open(&p) {
                            let pos = *offsets.get(&p).unwrap_or(&0);
                            let len = f.metadata().map(|m| m.len()).unwrap_or(0);
                            if len > pos && f.seek(SeekFrom::Start(pos)).is_ok() {
                                let mut buf = vec![0u8; (len - pos).min(32768) as usize];
                                if let Ok(n) = f.read(&mut buf) {
                                    offsets.insert(p, pos + n as u64);
                                    for line in String::from_utf8_lossy(&buf[..n]).lines() {
                                        if !line.trim().is_empty() { println!("\x1b[33m[{svc}]\x1b[0m {line}"); }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            thread::sleep(Duration::from_millis(120));
        }
    });
    LogTailHandle { stop, join: Some(join) }
}
