//! Sony Flashtool `.ftf` (`.sin` v2 sparse ext4 + ELF `kernel.sin` ramdisk) extractor.

use super::{boot_img, sparse};
use std::fs::{self, File};
use std::io::{self, Read, Seek, SeekFrom, Write};
use std::path::Path;
use std::process::Command;

fn be32(b: &[u8], o: usize) -> u32 { u32::from_be_bytes(b[o..o + 4].try_into().unwrap()) }
fn le32(b: &[u8], o: usize) -> u32 { u32::from_le_bytes(b[o..o + 4].try_into().unwrap()) }
fn le16(b: &[u8], o: usize) -> u16 { u16::from_le_bytes(b[o..o + 2].try_into().unwrap()) }

/// Convert a Sony SIN v2 (`0x02`) sparse image into a raw ext4 image using its 41-byte hash chunk map.
fn unsin_v2_to_raw(sin_path: &Path, raw_out: &Path) -> io::Result<()> {
    let mut f = File::open(sin_path)?;
    let mut fixed = [0u8; 15];
    f.read_exact(&mut fixed)?;
    if fixed[0] != 2 {
        return Err(io::Error::new(io::ErrorKind::InvalidData, format!("unsupported SIN version {}", fixed[0])));
    }
    let hdr_len = be32(&fixed, 2) as u64;
    let hash_len = be32(&fixed, 11) as usize;
    let mut htab = vec![0u8; hash_len];
    f.read_exact(&mut htab)?;
    f.seek(SeekFrom::Start(hdr_len))?;
    let mut out = File::create(raw_out)?;
    let mut buf = vec![0u8; 512 * 1024];
    let entries = hash_len / 41;
    for i in 0..entries {
        let dst_off = be32(&htab, i * 41) as u64;
        let len = be32(&htab, i * 41 + 4) as usize;
        // Entry 0 (len=16) is the partition_info header right before payload data; skip it.
        if i == 0 && len == 16 && dst_off == 0 {
            f.seek(SeekFrom::Current(16))?;
            continue;
        }
        out.seek(SeekFrom::Start(dst_off))?;
        let mut rem = len;
        while rem > 0 {
            let want = rem.min(buf.len());
            let n = f.read(&mut buf[..want])?;
            if n == 0 { break; }
            out.write_all(&buf[..n])?;
            rem -= n;
        }
    }
    Ok(())
}

/// Extract gzip/cpio ramdisk from Sony ELF `kernel.sin` (`PT_LOAD` segment containing gzip/cpio).
fn extract_sony_kernel_ramdisk(sin_bytes: &[u8]) -> Option<Vec<boot_img::CpioEntry>> {
    if sin_bytes.len() < 32 || sin_bytes[0] != 2 { return None; }
    let off = be32(sin_bytes, 2) as usize + 16;
    let elf = sin_bytes.get(off..)?;
    if elf.len() < 52 || &elf[0..4] != b"\x7fELF" { return None; }
    let (phoff, phent, phnum) = (le32(elf, 28) as usize, le16(elf, 42) as usize, le16(elf, 44) as usize);
    for i in 0..phnum {
        let o = phoff + i * phent;
        if o + 32 > elf.len() { break; }
        let (po, fs) = (le32(elf, o + 4) as usize, le32(elf, o + 16) as usize);
        if let Some(seg) = elf.get(po..po.saturating_add(fs)) {
            if let Some(cpio) = boot_img::decompress_ramdisk(seg) {
                let entries = boot_img::parse_cpio(&cpio);
                if !entries.is_empty() { return Some(entries); }
            }
        }
    }
    None
}

pub fn extract_sony_ftf(ftf_path: &Path, rootfs: &Path, work_dir: &Path) -> io::Result<()> {
    let tmp = work_dir.join("ftf");
    fs::create_dir_all(&tmp)?;
    println!("  [ftf] extracting system.sin & kernel.sin ...");
    let _ = Command::new("unzip").args(["-oq"]).arg(ftf_path).args(["system.sin", "kernel.sin", "-d"]).arg(&tmp).status();
    let sys_sin = tmp.join("system.sin");
    if !sys_sin.is_file() {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "no system.sin found inside Sony FTF"));
    }
    let raw = tmp.join("system.raw.img");
    println!("  [ftf] unpacking Sony SIN v2 sparse ext4 image...");
    unsin_v2_to_raw(&sys_sin, &raw)?;
    let _ = fs::remove_file(&sys_sin);
    sparse::extract_ext4(&raw, &rootfs.join("system"))?;
    let _ = fs::remove_file(&raw);
    if let Ok(kb) = fs::read(tmp.join("kernel.sin")) {
        if let Some(rd) = extract_sony_kernel_ramdisk(&kb) {
            let n = boot_img::install_ramdisk_files(rootfs, &rd)?;
            println!("  [ftf] kernel.sin ELF ramdisk extracted: {n} files (init.rc/default.prop)");
        }
    }
    Ok(())
}
