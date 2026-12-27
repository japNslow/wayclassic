//! Android `boot.img` ramdisk extractor (`ANDROID!`, MTK `0x58881688`, `cpio 070701/070702`).
//! Ported from AEmulator's `BootImage.kt` (https://github.com/uxazu/aemulator, GPL-3.0).

use std::fs;
use std::io::{self, Write};
use std::path::Path;
use std::process::{Command, Stdio};

#[derive(Debug, Clone)]
pub struct CpioEntry {
    pub name: String,
    pub mode: u32,
    pub data: Vec<u8>,
}

pub fn parse_cpio(data: &[u8]) -> Vec<CpioEntry> {
    let mut out = Vec::new();
    let mut off = 0usize;
    while off + 110 <= data.len() {
        let magic = &data[off..off + 6];
        if magic != b"070701" && magic != b"070702" { break; }
        let hex = |idx: usize| -> u32 {
            std::str::from_utf8(&data[off + 6 + idx * 8..off + 14 + idx * 8])
                .ok().and_then(|s| u32::from_str_radix(s, 16).ok()).unwrap_or(0)
        };
        let mode = hex(1);
        let file_size = hex(6) as usize;
        let name_size = hex(11) as usize;
        let name_start = off + 110;
        if name_start + name_size > data.len() { break; }
        let raw_name = &data[name_start..name_start + name_size.saturating_sub(1)];
        let name = String::from_utf8_lossy(raw_name).trim_start_matches("./").trim_start_matches('/').to_string();
        let data_start = (name_start + name_size + 3) & !3;
        if name == "TRAILER!!!" { break; }
        let data_end = (data_start + file_size).min(data.len());
        out.push(CpioEntry { name, mode, data: data[data_start..data_end].to_vec() });
        off = (data_start + file_size + 3) & !3;
    }
    out
}

fn pipe_decompress(cmd: &str, args: &[&str], input: &[u8]) -> Option<Vec<u8>> {
    let mut ch = Command::new(cmd).args(args).stdin(Stdio::piped()).stdout(Stdio::piped()).stderr(Stdio::null()).spawn().ok()?;
    let mut stdin = ch.stdin.take()?;
    let bytes = input.to_vec();
    let writer = std::thread::spawn(move || { let _ = stdin.write_all(&bytes); });
    let out = ch.wait_with_output().ok()?;
    let _ = writer.join();
    if out.stdout.len() >= 6 { Some(out.stdout) } else { None }
}

pub fn decompress_ramdisk(raw: &[u8]) -> Option<Vec<u8>> {
    if raw.len() < 6 { return None; }
    if &raw[0..6] == b"070701" || &raw[0..6] == b"070702" { return Some(raw.to_vec()); }
    if raw[0] == 0x1f && raw[1] == 0x8b { return pipe_decompress("gzip", &["-dc"], raw); }
    if raw[0] == 0xfd && &raw[1..5] == b"7zXZ" { return pipe_decompress("xz", &["-dc"], raw); }
    if raw[0] == 0x04 && raw[1] == 0x22 && raw[2] == 0x4d && raw[3] == 0x18 { return pipe_decompress("lz4", &["-dc"], raw); }
    if raw[0] == 0x02 && raw[1] == 0x21 && raw[2] == 0x4c { return pipe_decompress("lz4", &["-dc"], raw); }
    None
}

pub fn extract_ramdisk(img: &[u8]) -> Option<Vec<CpioEntry>> {
    if img.len() < 64 || &img[0..8] != b"ANDROID!" { return None; }
    let u32le = |o: usize| u32::from_le_bytes(img[o..o + 4].try_into().unwrap()) as usize;
    let header_ver = u32le(40);
    let (kernel_sz, ramdisk_sz, page_sz) = if (3..=8).contains(&header_ver) {
        (u32le(8), u32le(12), 4096usize)
    } else {
        let ps = u32le(36);
        (u32le(8), u32le(16), if (2048..=131072).contains(&ps) { ps } else { 2048 })
    };
    let k_pages = (kernel_sz + page_sz - 1) / page_sz;
    let mut off = (1 + k_pages) * page_sz;
    let mut len = ramdisk_sz;
    if off + len > img.len() || len < 6 { return None; }
    if len > 512 && u32le(off) == 0x5888_1688 { off += 512; len -= 512; } // MTK ramdisk header
    let cpio_bytes = decompress_ramdisk(&img[off..off + len])?;
    let entries = parse_cpio(&cpio_bytes);
    if entries.is_empty() { None } else { Some(entries) }
}

pub fn install_ramdisk_files(rootfs: &Path, entries: &[CpioEntry]) -> io::Result<usize> {
    let mut count = 0;
    for e in entries {
        if e.name.is_empty() || e.name.starts_with("system/") || e.name.starts_with("data/") || e.name.starts_with("dev/") { continue; }
        let kind = e.mode & 0xF000;
        let dst = rootfs.join(&e.name);
        if kind == 0x4000 { let _ = fs::create_dir_all(&dst); }
        else if kind == 0x8000 && e.name != "init" && !e.name.starts_with("sbin/ueventd") {
            if let Some(p) = dst.parent() { fs::create_dir_all(p)?; }
            fs::write(&dst, &e.data)?;
            count += 1;
        }
    }
    Ok(count)
}
