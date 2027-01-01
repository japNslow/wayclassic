//! Android RIL Parcel helpers and GSM 03.40 SMS PDU encoder/decoder (UCS-2 + GSM 7-bit).

pub fn put_i32(buf: &mut Vec<u8>, v: i32) { buf.extend_from_slice(&v.to_le_bytes()); }

pub fn put_str(buf: &mut Vec<u8>, s: Option<&str>) {
    let Some(s) = s else { put_i32(buf, -1); return; };
    let u16s: Vec<u16> = s.encode_utf16().collect();
    put_i32(buf, u16s.len() as i32);
    for c in u16s { buf.extend_from_slice(&c.to_le_bytes()); }
    buf.extend_from_slice(&[0, 0]);
    while buf.len() % 4 != 0 { buf.push(0); }
}

pub fn read_i32(data: &[u8], pos: &mut usize) -> Option<i32> {
    if *pos + 4 > data.len() { return None; }
    let v = i32::from_le_bytes(data[*pos..*pos + 4].try_into().ok()?);
    *pos += 4; Some(v)
}

pub fn read_str(data: &[u8], pos: &mut usize) -> Option<Option<String>> {
    let len = read_i32(data, pos)?;
    if len < 0 { return Some(None); }
    let bytes = (len as usize + 1) * 2;
    if *pos + bytes > data.len() { return None; }
    let mut u16s = Vec::with_capacity(len as usize);
    for i in 0..len as usize {
        u16s.push(u16::from_le_bytes([data[*pos + i * 2], data[*pos + i * 2 + 1]]));
    }
    *pos += (bytes + 3) & !3;
    Some(Some(String::from_utf16_lossy(&u16s)))
}

fn hex_to_bytes(hex: &str) -> Vec<u8> {
    let b = hex.as_bytes();
    (0..b.len() / 2).filter_map(|i| u8::from_str_radix(std::str::from_utf8(&b[i * 2..i * 2 + 2]).ok()?, 16).ok()).collect()
}

fn to_hex(bytes: &[u8]) -> String {
    bytes.iter().map(|b| format!("{b:02X}")).collect()
}

fn encode_semi_octets(digits: &str) -> Vec<u8> {
    let ds: Vec<u8> = digits.bytes().filter(|c| c.is_ascii_digit()).map(|c| c - b'0').collect();
    let mut out = Vec::new();
    let mut i = 0;
    while i < ds.len() {
        let lo = ds[i];
        let hi = if i + 1 < ds.len() { ds[i + 1] } else { 0x0F };
        out.push((hi << 4) | lo);
        i += 2;
    }
    out
}

pub fn encode_deliver_pdu(sender: &str, text: &str) -> String {
    let intl = sender.starts_with('+');
    let digits: String = sender.chars().filter(|c| c.is_ascii_digit()).collect();
    let digits = if digits.is_empty() { "100".to_string() } else { digits };
    let mut pdu = vec![0x00, 0x04, digits.len() as u8, if intl { 0x91 } else { 0x81 }];
    pdu.extend_from_slice(&encode_semi_octets(&digits));
    pdu.extend_from_slice(&[0x00, 0x08, 0x72, 0x10, 0x10, 0x61, 0x02, 0x00, 0x82]); // PID=0, DCS=UCS2, SCTS
    let u16s: Vec<u16> = text.encode_utf16().take(70).collect();
    pdu.push((u16s.len() * 2) as u8);
    for c in u16s { pdu.extend_from_slice(&c.to_be_bytes()); }
    to_hex(&pdu)
}

pub fn decode_submit_pdu(hex: &str) -> Option<(String, String)> {
    let b = hex_to_bytes(hex);
    if b.len() < 6 { return None; }
    let mut i = 1 + b[0] as usize; // skip SMSC
    if i + 4 > b.len() { return None; }
    let fo = b[i]; i += 2; // FO + MR
    let da_digits = b[i] as usize; let toa = b[i + 1]; i += 2;
    let da_bytes = (da_digits + 1) / 2;
    if i + da_bytes + 3 > b.len() { return None; }
    let mut num = if toa == 0x91 { String::from("+") } else { String::new() };
    for &byte in &b[i..i + da_bytes] {
        let lo = byte & 0x0F; let hi = byte >> 4;
        if lo < 10 { num.push((b'0' + lo) as char); }
        if hi < 10 { num.push((b'0' + hi) as char); }
    }
    i += da_bytes;
    let _pid = b[i]; let dcs = b[i + 1]; i += 2;
    let vpf = (fo >> 3) & 3;
    i += match vpf { 2 => 1, 1 | 3 => 7, _ => 0 };
    if i >= b.len() { return Some((num, String::new())); }
    let udl = b[i] as usize; i += 1;
    let ud = &b[i..];
    let text = if (dcs & 0x0C) == 0x08 {
        let u16s: Vec<u16> = ud.chunks_exact(2).take(udl / 2).map(|c| u16::from_be_bytes([c[0], c[1]])).collect();
        String::from_utf16_lossy(&u16s)
    } else {
        let mut s = String::new();
        for k in 0..udl {
            let bit = k * 7; let byte = bit / 8; let off = bit % 8;
            if byte >= ud.len() { break; }
            let mut ch = (ud[byte] >> off) & 0x7F;
            if off > 1 && byte + 1 < ud.len() { ch |= (ud[byte + 1] << (8 - off)) & 0x7F; }
            s.push(ch as char);
        }
        s
    };
    Some((num, text))
}
