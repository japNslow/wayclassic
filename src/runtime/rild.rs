//! Virtual Android RIL daemon (`/dev/socket/rild`) for SIM, signal bars, voice calls, and SMS.

use super::ril_pdu::{decode_submit_pdu, encode_deliver_pdu, put_i32, put_str, read_i32, read_str};
use super::ril_sim;
use std::fs;
use std::io::{self, Read, Write};
use std::os::unix::fs::PermissionsExt;
use std::os::unix::net::{UnixListener, UnixStream};
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::thread::{self, JoinHandle};
use std::time::Duration;

#[derive(Clone)]
struct Call { index: i32, state: i32, is_mt: i32, number: String }

struct Modem {
    api: u32,
    radio_on: bool,
    data_enabled: Arc<AtomicBool>,
    data_active: bool,
    samsung_call_details: bool,
    legacy: bool,
    sms_ref: i32,
    call: Option<Call>,
    conns: Vec<UnixStream>,
}

fn write_data_call_list(out: &mut Vec<u8>, legacy: bool, active: bool) {
    if !legacy { put_i32(out, 9); } // DataCallState version
    if !active { put_i32(out, 0); return; }
    put_i32(out, 1);
    if legacy {
        put_i32(out, 1); put_i32(out, 2);
        for s in ["IP", "rmnet0", "10.0.2.15"] { put_str(out, Some(s)); }
        return;
    }
    put_i32(out, 0); put_i32(out, -1); put_i32(out, 1); put_i32(out, 2);
    put_str(out, Some("IP")); put_str(out, Some("rmnet0"));
    put_str(out, Some("10.0.2.15/24")); put_str(out, Some("8.8.8.8")); put_str(out, Some("10.0.2.2"));
}

pub struct RilHandle { stop: Arc<AtomicBool>, joins: Vec<JoinHandle<()>> }
impl RilHandle {
    pub fn stop(self) {
        self.stop.store(true, Ordering::Relaxed);
        for j in self.joins { let _ = j.join(); }
    }
}

// Gingerbread encodes the SIM state in RADIO_STATE_CHANGED. HTC interprets
// modern RADIO_ON (10) as NV_SIM_NOT_READY and switches from GSM to CDMA.
fn radio_state(legacy: bool, on: bool) -> i32 {
    if !on { 0 } else if legacy { 4 } else { 10 }
}

fn send_frame(s: &mut UnixStream, body: &[u8]) -> io::Result<()> {
    s.write_all(&(body.len() as u32).to_be_bytes())?;
    s.write_all(body)
}

fn broadcast_unsol(m: &Arc<Mutex<Modem>>, unsol_id: i32, payload: &[u8]) {
    let mut b = Vec::with_capacity(8 + payload.len());
    put_i32(&mut b, 1); // RESPONSE_UNSOLICITED
    put_i32(&mut b, unsol_id);
    b.extend_from_slice(payload);
    m.lock().unwrap().conns.retain_mut(|c| send_frame(c, &b).is_ok());
}

fn write_calls(out: &mut Vec<u8>, call: &Option<Call>, samsung_call_details: bool) {
    let Some(c) = call else { put_i32(out, 0); return; };
    put_i32(out, 1);
    put_i32(out, c.state); put_i32(out, c.index);
    put_i32(out, if c.number.starts_with('+') { 145 } else { 129 });
    put_i32(out, 0); put_i32(out, c.is_mt); put_i32(out, 0); put_i32(out, 1); put_i32(out, 0);
    if samsung_call_details {
        // Samsung/Qualcomm CallDetails: call_type=VOICE(0), call_domain=CS(1), extrasCsv="", extra_flag=0
        put_i32(out, 0); put_i32(out, 1); put_str(out, Some("")); put_i32(out, 0);
    }
    put_str(out, Some(&c.number)); put_i32(out, 0);
    put_str(out, Some(&c.number)); put_i32(out, 0); put_i32(out, 0); // uusInfo absent
}

fn schedule_call_answer(m: Arc<Mutex<Modem>>) {
    thread::spawn(move || {
        thread::sleep(Duration::from_millis(120));
        broadcast_unsol(&m, 1001, &[]);
        thread::sleep(Duration::from_millis(600));
        { let mut g = m.lock().unwrap(); if let Some(ref mut c) = g.call { if c.state == 2 { c.state = 3; } } }
        broadcast_unsol(&m, 1001, &[]);
        thread::sleep(Duration::from_millis(1400));
        { let mut g = m.lock().unwrap(); if let Some(ref mut c) = g.call { if c.state == 3 { c.state = 0; } } }
        broadcast_unsol(&m, 1001, &[]);
    });
}

fn schedule_sms_reply(m: Arc<Mutex<Modem>>, from: String, text: String) {
    thread::spawn(move || {
        thread::sleep(Duration::from_millis(1500));
        let pdu = encode_deliver_pdu(&from, &text);
        let mut p = Vec::new();
        put_str(&mut p, Some(&pdu));
        broadcast_unsol(&m, 1003, &p); // RIL_UNSOL_RESPONSE_NEW_SMS
    });
}

fn handle_req(m: &Arc<Mutex<Modem>>, req_id: i32, token: i32, data: &[u8], mut pos: usize) -> Vec<u8> {
    let (api, legacy) = { let g = m.lock().unwrap(); (g.api, g.legacy) };
    let mut out = Vec::new();
    put_i32(&mut out, 0); // RESPONSE_SOLICITED
    put_i32(&mut out, token);
    put_i32(&mut out, 0); // RIL_E_SUCCESS
    match req_id {
        1 => ril_sim::write_sim_status(&mut out, legacy),
        9 => {
            let g = m.lock().unwrap();
            write_calls(&mut out, &g.call, g.samsung_call_details);
        }
        10 => {
            let num = read_str(data, &mut pos).flatten().unwrap_or_else(|| "100".into());
            println!("  [rild] outgoing call -> {num}");
            m.lock().unwrap().call = Some(Call { index: 1, state: 2, is_mt: 0, number: num });
            schedule_call_answer(m.clone());
        }
        11 => put_str(&mut out, Some(ril_sim::IMSI)),
        12 | 13 | 14 | 72 => {
            m.lock().unwrap().call = None;
            let mc = m.clone();
            thread::spawn(move || { thread::sleep(Duration::from_millis(100)); broadcast_unsol(&mc, 1001, &[]); });
        }
        18 => { put_i32(&mut out, 1); put_i32(&mut out, 16); } // NORMAL_CLEARING
        19 => ril_sim::write_signal_strength(&mut out),
        20 => ril_sim::write_voice_reg(&mut out),
        21 => ril_sim::write_data_reg(&mut out),
        22 => ril_sim::write_operator(&mut out),
        23 => {
            // Parcel contains an int array: count followed by the actual switch.
            let count = read_i32(data, &mut pos).unwrap_or(0);
            let on = count > 0 && read_i32(data, &mut pos).unwrap_or(0) != 0;
            m.lock().unwrap().radio_on = on;
            let mc = m.clone();
            thread::spawn(move || {
                thread::sleep(Duration::from_millis(150));
                if mc.lock().unwrap().radio_on != on { return; }
                let rs = radio_state(legacy, on).to_le_bytes();
                broadcast_unsol(&mc, 1000, &rs);
                broadcast_unsol(&mc, 1019, &[]);
                broadcast_unsol(&mc, 1002, &[]);
            });
        }
        25 | 26 => {
            let _cnt = read_i32(data, &mut pos);
            let _smsc = read_str(data, &mut pos);
            let pdu_hex = read_str(data, &mut pos).flatten().unwrap_or_default();
            let mr = { let mut g = m.lock().unwrap(); g.sms_ref += 1; g.sms_ref };
            put_i32(&mut out, mr); put_str(&mut out, Some("")); put_i32(&mut out, 0);
            if let Some((dest, txt)) = decode_submit_pdu(&pdu_hex) {
                println!("  [rild] SMS -> {dest}: {txt}");
                schedule_sms_reply(m.clone(), dest, format!("WayClassic SIM: получил \"{txt}\""));
            }
        }
        27 if legacy => {
            let on = m.lock().unwrap().data_enabled.load(Ordering::Relaxed);
            m.lock().unwrap().data_active = on;
            if on {
                put_i32(&mut out, 3);
                for s in ["1", "rmnet0", "10.0.2.15"] { put_str(&mut out, Some(s)); }
            } else {
                out[8..12].copy_from_slice(&2i32.to_le_bytes()); // RIL_E_GENERIC_FAILURE
            }
        }
        27 => {
            let on = m.lock().unwrap().data_enabled.load(Ordering::Relaxed);
            m.lock().unwrap().data_active = on;
            if on {
                write_data_call_list(&mut out, false, true);
            } else {
                put_i32(&mut out, 9); put_i32(&mut out, 1);
                put_i32(&mut out, 65535); put_i32(&mut out, -1); put_i32(&mut out, 1); put_i32(&mut out, 0);
                for _ in 0..5 { put_str(&mut out, Some("")); }
            }
        }
        28 => {
            let cmd = read_i32(data, &mut pos).unwrap_or(0);
            let fid = read_i32(data, &mut pos).unwrap_or(0);
            ril_sim::write_sim_io(&mut out, cmd, fid);
        }
        31 => { put_i32(&mut out, 2); put_i32(&mut out, 0); put_i32(&mut out, 0); }
        38 => put_str(&mut out, Some(ril_sim::IMEI)),
        39 => put_str(&mut out, Some("01")),
        40 => {
            if let Some(ref mut c) = m.lock().unwrap().call { c.state = 0; }
            let mc = m.clone();
            thread::spawn(move || { thread::sleep(Duration::from_millis(80)); broadcast_unsol(&mc, 1001, &[]); });
        }
        41 => { m.lock().unwrap().data_active = false; } // DEACTIVATE_DATA_CALL
        42 => { put_i32(&mut out, 1); put_i32(&mut out, 0); } // QUERY_FACILITY_LOCK: disabled
        45 => { put_i32(&mut out, 1); put_i32(&mut out, 0); }
        51 => put_str(&mut out, Some("I9301IXXUANF5-WC")),
        57 => {
            let active = { let g = m.lock().unwrap(); g.data_active && g.data_enabled.load(Ordering::Relaxed) };
            write_data_call_list(&mut out, legacy, active);
        }
        75 => put_i32(&mut out, 0),
        74 | 81 | 104 => { put_i32(&mut out, 1); put_i32(&mut out, 0); }
        98 => { put_i32(&mut out, 4); put_str(&mut out, Some(ril_sim::IMEI)); put_str(&mut out, Some("01")); put_str(&mut out, Some("")); put_str(&mut out, Some("")); }
        100 => put_str(&mut out, Some("\"+79990000000\",145")),
        108 => { put_i32(&mut out, 1); put_i32(&mut out, 11); } // HSPA+
        // API 16 (Jelly Bean 4.1) assigns 109 to IMS_REGISTRATION_STATE (112 on API 17+).
        109 if api <= 16 => { put_i32(&mut out, 2); put_i32(&mut out, 0); put_i32(&mut out, 1); }
        112 => { put_i32(&mut out, 2); put_i32(&mut out, 0); put_i32(&mut out, 1); } // IMS not registered, 3GPP
        _ => {}
    }
    out
}

fn handle_client(mut s: UnixStream, m: Arc<Mutex<Modem>>, stop: Arc<AtomicBool>) {
    {
        let mut g = m.lock().unwrap();
        // Send the handshake only to the new client. On HTC, 1034 means
        // CDMA_SUBSCRIPTION_SOURCE_CHANGED, not RIL_CONNECTED.
        let mut notify = |words: &[i32]| {
            let frame: Vec<u8> = words.iter().flat_map(|i| i.to_le_bytes()).collect();
            send_frame(&mut s, &frame)
        };
        if !g.legacy && notify(&[1, 1034, 1, 9]).is_err() { return; }
        if notify(&[1, 1000, radio_state(g.legacy, g.radio_on)]).is_err()
            || notify(&[1, 1019]).is_err() || notify(&[1, 1002]).is_err() { return; }
        let Ok(dup) = s.try_clone() else { return; };
        g.conns.push(dup);
    }
    let _ = s.set_read_timeout(Some(Duration::from_millis(250)));
    let mut hdr = [0u8; 4];
    while !stop.load(Ordering::Relaxed) {
        match s.read_exact(&mut hdr) {
            Ok(()) => {
                // Qualcomm/Sony multi-SIM RILJ writes a raw 4-byte "SUB1"/"SUB2" preamble
                // with no length prefix right after connecting to /dev/socket/rild.
                if &hdr == b"SUB1" || &hdr == b"SUB2" || &hdr == b"SUB3" { continue; }
                let len = u32::from_be_bytes(hdr) as usize;
                if len > 1024 * 1024 { break; }
                let mut buf = vec![0u8; len];
                if s.read_exact(&mut buf).is_err() { break; }
                let mut pos = 0;
                if let (Some(req_id), Some(tok)) = (read_i32(&buf, &mut pos), read_i32(&buf, &mut pos)) {
                    let rep = handle_req(&m, req_id, tok, &buf, pos);
                    // Unsolicited events use a clone of this socket. Serialize
                    // header + payload with those writes to keep framing intact.
                    let _guard = m.lock().unwrap();
                    if send_frame(&mut s, &rep).is_err() { break; }
                }
            }
            Err(ref e) if e.kind() == io::ErrorKind::WouldBlock || e.kind() == io::ErrorKind::TimedOut => continue,
            Err(_) => break,
        }
    }
}

pub fn start_rild(root: &Path, modem_sock: &Path, samsung_call_details: bool) -> io::Result<RilHandle> {
    start_rild_for_api(root, modem_sock, samsung_call_details, 19)
}

pub fn start_rild_for_api(root: &Path, modem_sock: &Path, samsung_call_details: bool, api: u32) -> io::Result<RilHandle> {
    start_rild_with_data(root, modem_sock, samsung_call_details, api, Arc::new(AtomicBool::new(true)))
}

pub fn start_rild_with_data(
    root: &Path, modem_sock: &Path, samsung_call_details: bool, api: u32, data_enabled: Arc<AtomicBool>,
) -> io::Result<RilHandle> {
    let rild_sock = root.join("dev/socket/rild");
    for p in [&rild_sock, modem_sock] {
        if p.exists() { let _ = fs::remove_file(p); }
        if let Some(d) = p.parent() { fs::create_dir_all(d)?; }
    }
    let rl = UnixListener::bind(&rild_sock)?;
    let _ = fs::set_permissions(&rild_sock, fs::Permissions::from_mode(0o666));
    rl.set_nonblocking(true)?;
    let ml = UnixListener::bind(modem_sock)?;
    ml.set_nonblocking(true)?;
    let stop = Arc::new(AtomicBool::new(false));
    let modem = Arc::new(Mutex::new(Modem {
        api, radio_on: api > 13, data_enabled, data_active: false,
        samsung_call_details, legacy: api <= 13, sms_ref: 0, call: None, conns: Vec::new(),
    }));

    let (st1, m1) = (stop.clone(), modem.clone());
    let j1 = thread::spawn(move || {
        while !st1.load(Ordering::Relaxed) {
            match rl.accept() {
                Ok((s, _)) => { let (mc, sc) = (m1.clone(), st1.clone()); thread::spawn(move || handle_client(s, mc, sc)); }
                Err(ref e) if e.kind() == io::ErrorKind::WouldBlock => thread::sleep(Duration::from_millis(25)),
                Err(_) => break,
            }
        }
    });
    let (st2, m2) = (stop.clone(), modem);
    let j2 = thread::spawn(move || {
        while !st2.load(Ordering::Relaxed) {
            match ml.accept() {
                Ok((mut s, _)) => {
                    let mut line = String::new();
                    let _ = s.read_to_string(&mut line);
                    let mut it = line.trim().splitn(3, ' ');
                    match (it.next(), it.next(), it.next()) {
                        (Some("CALL"), Some(num), _) => {
                            m2.lock().unwrap().call = Some(Call { index: 1, state: 4, is_mt: 1, number: num.into() });
                            broadcast_unsol(&m2, 1001, &[]);
                        }
                        (Some("ANSWER"), _, _) => {
                            if let Some(ref mut c) = m2.lock().unwrap().call { c.state = 0; }
                            broadcast_unsol(&m2, 1001, &[]);
                        }
                        (Some("HANGUP"), _, _) => { m2.lock().unwrap().call = None; broadcast_unsol(&m2, 1001, &[]); }
                        (Some("SMS"), Some(from), Some(txt)) => {
                            let mut p = Vec::new(); put_str(&mut p, Some(&encode_deliver_pdu(from, txt)));
                            broadcast_unsol(&m2, 1003, &p);
                        }
                        (Some("DATA"), Some(val), _) => {
                            let on = val != "0";
                            let legacy = {
                                let mut g = m2.lock().unwrap();
                                g.data_enabled.store(on, Ordering::Relaxed);
                                if !on { g.data_active = false; }
                                g.legacy
                            };
                            let mut p = Vec::new();
                            write_data_call_list(&mut p, legacy, on);
                            broadcast_unsol(&m2, 1010, &p); // RIL_UNSOL_DATA_CALL_LIST_CHANGED
                        }
                        _ => {}
                    }
                }
                Err(ref e) if e.kind() == io::ErrorKind::WouldBlock => thread::sleep(Duration::from_millis(30)),
                Err(_) => break,
            }
        }
    });
    Ok(RilHandle { stop, joins: vec![j1, j2] })
}

pub fn send_modem_cmd(modem_sock: &Path, cmd: &str) -> io::Result<()> {
    let mut s = UnixStream::connect(modem_sock)?;
    s.write_all(cmd.as_bytes())
}
