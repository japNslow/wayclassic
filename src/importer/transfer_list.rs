//! Block-OTA sparse image builder (`*.transfer.list` + `*.new.dat` / `*.new.dat.br`).
//! Ported from AEmulator's `TransferList.kt` (https://github.com/uxazu/aemulator, GPL-3.0).

use std::fs::OpenOptions;
use std::io::{self, Read, Seek, SeekFrom, Write};
use std::path::Path;
use std::process::{Command, Stdio};

const BLOCK: u64 = 4096;

pub fn parse_ranges(spec: &str) -> io::Result<Vec<(u64, u64)>> {
    let vals: Result<Vec<u64>, _> = spec.split(',').map(|s| s.trim().parse::<u64>()).collect();
    let v = vals.map_err(|e| io::Error::new(io::ErrorKind::InvalidData, format!("bad range: {e}")))?;
    let mut out = Vec::new();
    let mut i = 1;
    while i + 1 < v.len() {
        out.push((v[i], v[i + 1]));
        i += 2;
    }
    Ok(out)
}

fn read_exact_or_zero<R: Read>(r: &mut R, buf: &mut [u8]) -> io::Result<()> {
    let mut off = 0;
    while off < buf.len() {
        let n = r.read(&mut buf[off..])?;
        if n == 0 { buf[off..].fill(0); return Ok(()); }
        off += n;
    }
    Ok(())
}

pub fn build_from_reader<R: Read>(list_text: &str, data: &mut R, out_path: &Path) -> io::Result<u64> {
    let lines: Vec<&str> = list_text.lines().map(str::trim).filter(|l| !l.is_empty()).collect();
    if lines.len() < 2 {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "transfer.list too short"));
    }
    let version: u32 = lines[0].parse().map_err(|_| io::Error::new(io::ErrorKind::InvalidData, "bad version"))?;
    let total_blocks: u64 = lines[1].parse().map_err(|_| io::Error::new(io::ErrorKind::InvalidData, "bad block count"))?;
    let cmd_start = if version >= 2 { 4 } else { 2 };

    let mut out = OpenOptions::new().create(true).read(true).write(true).truncate(true).open(out_path)?;
    out.set_len(total_blocks * BLOCK)?;
    let mut buf = vec![0u8; (BLOCK * 256) as usize];
    for ln in lines.iter().skip(cmd_start) {
        let mut parts = ln.split_whitespace();
        match parts.next().unwrap_or("") {
            "new" => {
                let spec = parts.next().unwrap_or("");
                for (a, b) in parse_ranges(spec)? {
                    let mut blk = a;
                    while blk < b {
                        let n = (b - blk).min(256) as usize;
                        let chunk = &mut buf[..n * BLOCK as usize];
                        read_exact_or_zero(data, chunk)?;
                        out.seek(SeekFrom::Start(blk * BLOCK))?;
                        out.write_all(chunk)?;
                        blk += n as u64;
                    }
                }
            }
            "zero" | "erase" => {}
            "move" | "bsdiff" | "imgdiff" | "stash" | "free" => {
                return Err(io::Error::new(io::ErrorKind::Unsupported, "incremental OTA not supported; full ROM required"));
            }
            _ => {}
        }
    }
    out.flush()?;
    Ok(total_blocks * BLOCK)
}

/// Build an ext4 image from a `.new.dat` or brotli-compressed `.new.dat.br` file on disk.
pub fn build_from_file(list_text: &str, dat_path: &Path, out_path: &Path) -> io::Result<u64> {
    let is_br = dat_path.extension().and_then(|e| e.to_str()).map(|e| e.eq_ignore_ascii_case("br")).unwrap_or(false);
    if is_br {
        let mut child = Command::new("brotli").args(["-dc"]).arg(dat_path).stdout(Stdio::piped()).spawn()?;
        let mut stdout = child.stdout.take().ok_or_else(|| io::Error::new(io::ErrorKind::Other, "brotli stdout"))?;
        let sz = build_from_reader(list_text, &mut stdout, out_path)?;
        let st = child.wait()?;
        if !st.success() { return Err(io::Error::new(io::ErrorKind::Other, format!("brotli failed: {st}"))); }
        Ok(sz)
    } else {
        let mut f = std::fs::File::open(dat_path)?;
        build_from_reader(list_text, &mut f, out_path)
    }
}
