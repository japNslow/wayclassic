//! Host-side virtual mobile DNS resolver & live NXDOMAIN filter (`/dev/wc_run/net.sock`).
//! Never modifies host networking, `/etc/resolv.conf`, or firewall rules.

use std::collections::{BTreeMap, BTreeSet, VecDeque};
use std::fs;
use std::io::{self, BufRead, BufReader, Write};
use std::net::{IpAddr, ToSocketAddrs};
use std::os::unix::fs::PermissionsExt;
use std::os::unix::net::{UnixListener, UnixStream};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::thread::{self, JoinHandle};
use std::time::Duration;

const MAX_RECENT: usize = 16;

struct NetState {
    blocked: BTreeSet<String>,
    mapped: BTreeMap<String, String>,
    recent: VecDeque<(String, bool)>,
    blocklist_file: PathBuf,
    map_file: PathBuf,
}

pub struct DnsHandle {
    stop: Arc<AtomicBool>,
    join: Option<JoinHandle<()>>,
}

impl DnsHandle {
    pub fn stop(mut self) {
        self.stop.store(true, Ordering::Relaxed);
        if let Some(j) = self.join.take() { let _ = j.join(); }
    }
}

pub fn normalize_domain(raw: &str) -> Option<String> {
    let mut s = raw.trim().to_ascii_lowercase();
    for pfx in ["https://", "http://"] {
        if let Some(rest) = s.strip_prefix(pfx) { s = rest.to_string(); }
    }
    if let Some(i) = s.find('/') { s.truncate(i); }
    if let Some(i) = s.find(':') { s.truncate(i); }
    while let Some(rest) = s.strip_prefix("*.") { s = rest.to_string(); }
    let s = s.trim_matches('.').to_string();
    if s.is_empty() || s.len() > 253 || s.chars().any(|c| !(c.is_ascii_alphanumeric() || c == '.' || c == '-' || c == '_')) {
        return None;
    }
    Some(s)
}

pub fn is_domain_blocked(host: &str, blocked: &BTreeSet<String>) -> bool {
    let Some(h) = normalize_domain(host) else { return false; };
    blocked.iter().any(|d| h == *d || (h.len() > d.len() && h.ends_with(d) && h.as_bytes()[h.len() - d.len() - 1] == b'.'))
}

impl NetState {
    fn load(path: PathBuf) -> Self {
        let mut blocked = BTreeSet::new();
        if let Ok(text) = fs::read_to_string(&path) {
            for line in text.lines() {
                if let Some(d) = normalize_domain(line) { blocked.insert(d); }
            }
        }
        let map_file = path.with_file_name("dnsmap.txt");
        let mut mapped = BTreeMap::new();
        if let Ok(text) = fs::read_to_string(&map_file) {
            for line in text.lines() {
                let mut it = line.split_whitespace();
                if let (Some(d), Some(ip)) = (it.next().and_then(normalize_domain), it.next()) {
                    mapped.insert(d, ip.to_string());
                }
            }
        }
        Self { blocked, mapped, recent: VecDeque::new(), blocklist_file: path, map_file }
    }

    fn save(&self) {
        if let Some(p) = self.blocklist_file.parent() { let _ = fs::create_dir_all(p); }
        let body: String = self.blocked.iter().map(|d| format!("{d}\n")).collect();
        let _ = fs::write(&self.blocklist_file, body);
        let mbody: String = self.mapped.iter().map(|(d, ip)| format!("{d} {ip}\n")).collect();
        let _ = fs::write(&self.map_file, mbody);
    }

    fn note_recent(&mut self, host: String, blocked: bool) {
        self.recent.retain(|(h, _)| h != &host);
        self.recent.push_front((host, blocked));
        while self.recent.len() > MAX_RECENT { self.recent.pop_back(); }
    }
}

fn resolve_host(host: &str, af: i32) -> Vec<IpAddr> {
    let mut out = Vec::new();
    if let Ok(iter) = (host, 0u16).to_socket_addrs() {
        for sa in iter {
            let ip = sa.ip();
            if (af == 2 && !ip.is_ipv4()) || (af == 10 && !ip.is_ipv6()) { continue; }
            if !out.contains(&ip) { out.push(ip); }
            if out.len() >= 8 { break; }
        }
    }
    out
}

fn handle_cmd(line: &str, state: &Arc<Mutex<NetState>>, data_flag: &Arc<AtomicBool>) -> String {
    let mut parts = line.split_whitespace();
    match parts.next().unwrap_or("") {
        "RESOLVE" => {
            let raw_host = parts.next().unwrap_or("");
            let af: i32 = parts.next().and_then(|s| s.parse().ok()).unwrap_or(0);
            if !data_flag.load(Ordering::Relaxed) { return "OFFLINE\n".into(); }
            let Some(host) = normalize_domain(raw_host) else { return "NXDOMAIN\n".into(); };
            let (blocked, mapped_ip) = {
                let g = state.lock().unwrap();
                let blk = is_domain_blocked(&host, &g.blocked);
                let mip = g.mapped.iter()
                    .find(|(d, _)| host == **d || (host.len() > d.len() && host.ends_with(d.as_str()) && host.as_bytes()[host.len() - d.len() - 1] == b'.'))
                    .map(|(_, ip)| ip.clone());
                (blk, mip)
            };
            state.lock().unwrap().note_recent(host.clone(), blocked);
            if blocked { return "NXDOMAIN\n".into(); }
            if let Some(ip) = mapped_ip { return format!("OK {ip}\n"); }
            let ips = resolve_host(&host, af);
            if ips.is_empty() { return "NXDOMAIN\n".into(); }
            let list: Vec<String> = ips.into_iter().map(|ip| ip.to_string()).collect();
            format!("OK {}\n", list.join(" "))
        }
        "STATUS" => {
            let g = state.lock().unwrap();
            let d = if data_flag.load(Ordering::Relaxed) { 1 } else { 0 };
            let b: Vec<&str> = g.blocked.iter().map(String::as_str).collect();
            let r: Vec<String> = g.recent.iter().map(|(h, blk)| format!("{h}:{}", if *blk { 1 } else { 0 })).collect();
            format!("DATA={d}\nBLOCKED={}\nRECENT={}\n", b.join(","), r.join(","))
        }
        "DATA" => {
            let on = parts.next().unwrap_or("1") != "0";
            data_flag.store(on, Ordering::Relaxed);
            format!("OK DATA={}\n", if on { 1 } else { 0 })
        }
        "BLOCK" => {
            if let Some(d) = parts.next().and_then(normalize_domain) {
                let mut g = state.lock().unwrap();
                g.blocked.insert(d.clone());
                g.save();
                format!("OK BLOCKED {d}\n")
            } else { "ERR invalid domain\n".into() }
        }
        "UNBLOCK" => {
            if let Some(d) = parts.next().and_then(normalize_domain) {
                let mut g = state.lock().unwrap();
                g.blocked.remove(&d);
                g.save();
                format!("OK UNBLOCKED {d}\n")
            } else { "ERR invalid domain\n".into() }
        }
        "MAP" => {
            if let (Some(d), Some(ip)) = (parts.next().and_then(normalize_domain), parts.next()) {
                let mut g = state.lock().unwrap();
                g.mapped.insert(d.clone(), ip.to_string());
                g.save();
                format!("OK MAPPED {d} -> {ip}\n")
            } else { "ERR usage: MAP <domain> <ip>\n".into() }
        }
        "UNMAP" => {
            if let Some(d) = parts.next().and_then(normalize_domain) {
                let mut g = state.lock().unwrap();
                g.mapped.remove(&d);
                g.save();
                format!("OK UNMAPPED {d}\n")
            } else { "ERR invalid domain\n".into() }
        }
        "CLEAR" => {
            let mut g = state.lock().unwrap();
            g.blocked.clear();
            g.save();
            "OK CLEARED\n".into()
        }
        _ => "ERR unknown command\n".into(),
    }
}

pub fn start_net_proxy(net_sock: &Path, blocklist_file: &Path, data_flag: Arc<AtomicBool>) -> io::Result<DnsHandle> {
    if net_sock.exists() { let _ = fs::remove_file(net_sock); }
    if let Some(p) = net_sock.parent() { fs::create_dir_all(p)?; }
    let listener = UnixListener::bind(net_sock)?;
    let _ = fs::set_permissions(net_sock, fs::Permissions::from_mode(0o666));
    listener.set_nonblocking(true)?;
    let state = Arc::new(Mutex::new(NetState::load(blocklist_file.to_path_buf())));
    let stop = Arc::new(AtomicBool::new(false));
    let st = stop.clone();
    let join = thread::spawn(move || {
        while !st.load(Ordering::Relaxed) {
            match listener.accept() {
                Ok((stream, _)) => {
                    let (sc, dc) = (state.clone(), data_flag.clone());
                    thread::spawn(move || {
                        let _ = stream.set_read_timeout(Some(Duration::from_secs(2)));
                        let _ = stream.set_write_timeout(Some(Duration::from_secs(2)));
                        let mut line = String::new();
                        let mut reader = BufReader::new(&stream);
                        if reader.read_line(&mut line).is_ok() && !line.trim().is_empty() {
                            let rep = handle_cmd(line.trim(), &sc, &dc);
                            let mut w = &stream;
                            let _ = w.write_all(rep.as_bytes());
                        }
                    });
                }
                Err(ref e) if e.kind() == io::ErrorKind::WouldBlock => thread::sleep(Duration::from_millis(20)),
                Err(_) => break,
            }
        }
    });
    Ok(DnsHandle { stop, join: Some(join) })
}

pub fn send_net_cmd(net_sock: &Path, cmd: &str) -> io::Result<String> {
    let mut s = UnixStream::connect(net_sock)?;
    s.set_read_timeout(Some(Duration::from_secs(3)))?;
    s.write_all(format!("{cmd}\n").as_bytes())?;
    let _ = s.shutdown(std::net::Shutdown::Write);
    let mut out = String::new();
    std::io::Read::read_to_string(&mut s, &mut out)?;
    Ok(out)
}
