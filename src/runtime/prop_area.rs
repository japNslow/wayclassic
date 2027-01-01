//! Android Bionic `/dev/__properties__` shared property area generator (v1 & v2).
//! Binary layout reference ported from AEmulator's `PropArea.kt` (https://github.com/uxazu/aemulator, GPL-3.0).

use std::collections::BTreeMap;
use std::fs::{self, OpenOptions};
use std::io::{self, Seek, SeekFrom, Write};
use std::path::Path;

pub const PROP_AREA_SIZE: usize = 131_072; // 128 KiB
pub const PROP_MAGIC: u32 = 0x504F_5250;   // "PROP"
pub const PROP_VERSION_V1: u32 = 0x4543_4F76;
pub const PROP_VERSION_V2: u32 = 0xFC6E_D0AB;

const V1_TOC_OFFSET: usize = 32;  // count(4)+serial(4)+magic(4)+version(4)+reserved[4](16)
const V1_MAX_PROPS: usize = 247;  // (1024 - 32) / 4 = 248 -> Android PA_COUNT_MAX = 247
const V1_INFO_START: usize = 1024;
const V1_INFO_STRIDE: usize = 128; // 32B name + 4B serial + 92B value

fn is_priority_prop(k: &str) -> bool {
    const PFX: &[&str] = &[
        "ro.sf.", "ro.kernel.", "ro.hardware", "ro.build.", "ro.product.", "ro.debuggable",
        "ro.tvout.", "ro.SecEDS.", "ro.opengles.", "ro.zygote", "ro.config.", "ro.setupwizard.",
        "config.", "dalvik.", "persist.sys.", "service.", "sys.", "dev.", "debug.", "init.", "ctl.", "qemu.",
    ];
    PFX.iter().any(|p| k.starts_with(p)) || k.ends_with("_ADJ") || k.ends_with("_MEM")
}

fn put_u32(buf: &mut [u8], off: usize, v: u32) {
    buf[off..off + 4].copy_from_slice(&v.to_le_bytes());
}

/// Build a Bionic v1 (Android 2.3–7.1) or v2 (Android 8.0+) binary property area buffer.
pub fn build_prop_area(api: u32, props: &BTreeMap<String, String>) -> Vec<u8> {
    let mut buf = vec![0u8; PROP_AREA_SIZE];
    if api >= 26 {
        put_u32(&mut buf, 0, 24); // bytes_used_ (root prop_bt)
        put_u32(&mut buf, 4, 0);  // serial_
        put_u32(&mut buf, 8, PROP_MAGIC);
        put_u32(&mut buf, 12, PROP_VERSION_V2);
        return buf;
    }
    put_u32(&mut buf, 8, PROP_MAGIC);
    put_u32(&mut buf, 12, PROP_VERSION_V1);
    let mut ordered: Vec<(&String, &String)> = props.iter().filter(|(k, _)| is_priority_prop(k)).collect();
    ordered.extend(props.iter().filter(|(k, _)| !is_priority_prop(k)));
    let mut count = 0u32;
    for (k, v) in ordered {
        if count as usize >= V1_MAX_PROPS { break; }
        let kb = k.as_bytes();
        let vb = v.as_bytes();
        if kb.is_empty() || kb.len() >= 32 || vb.len() >= 92 { continue; }
        let idx = count as usize;
        let info_off = V1_INFO_START + idx * V1_INFO_STRIDE;
        if info_off + V1_INFO_STRIDE > buf.len() { break; }
        let toc_entry = ((kb.len() as u32) << 24) | ((info_off as u32) & 0x00FF_FFFF);
        put_u32(&mut buf, V1_TOC_OFFSET + idx * 4, toc_entry);
        buf[info_off..info_off + kb.len()].copy_from_slice(kb);
        let serial = ((vb.len() as u32) << 24) | 2; // even serial = ready
        put_u32(&mut buf, info_off + 32, serial);
        buf[info_off + 36..info_off + 36 + vb.len()].copy_from_slice(vb);
        count += 1;
    }
    put_u32(&mut buf, 0, count);
    buf
}

pub fn write_prop_area(path: &Path, api: u32, props: &BTreeMap<String, String>) -> io::Result<usize> {
    if let Some(p) = path.parent() { fs::create_dir_all(p)?; }
    let bytes = build_prop_area(api, props);
    let mut f = OpenOptions::new().create(true).write(true).truncate(false).open(path)?;
    f.seek(SeekFrom::Start(32))?;
    f.write_all(&bytes[32..])?;
    f.seek(SeekFrom::Start(0))?;
    f.write_all(&bytes[..32])?;
    Ok(u32::from_le_bytes(bytes[0..4].try_into().unwrap()) as usize)
}
