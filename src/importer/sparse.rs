use std::fs::{self, File};
use std::io::{self, Read, Seek, SeekFrom, Write};
use std::path::Path;
use std::process::Command;

pub const SPARSE_MAGIC: u32 = 0xED26_FF3A;

pub fn is_sparse(path: &Path) -> io::Result<bool> {
    let mut f = File::open(path)?;
    let mut buf = [0u8; 4];
    if f.read(&mut buf)? < 4 { return Ok(false); }
    Ok(u32::from_le_bytes(buf) == SPARSE_MAGIC)
}

/// Convert an Android sparse image (magic 0xED26FF3A) into a raw ext4 image file.
pub fn unsparse(src: &Path, dst: &Path) -> io::Result<()> {
    let mut inp = File::open(src)?;
    let mut hdr = [0u8; 28];
    inp.read_exact(&mut hdr)?;
    let magic = u32::from_le_bytes(hdr[0..4].try_into().unwrap());
    if magic != SPARSE_MAGIC {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "not an Android sparse image"));
    }
    let file_hdr_sz = u16::from_le_bytes(hdr[8..10].try_into().unwrap()) as u64;
    let chunk_hdr_sz = u16::from_le_bytes(hdr[10..12].try_into().unwrap()) as u64;
    let blk_sz = u32::from_le_bytes(hdr[12..16].try_into().unwrap()) as u64;
    let total_blks = u32::from_le_bytes(hdr[16..20].try_into().unwrap()) as u64;
    let total_chunks = u32::from_le_bytes(hdr[20..24].try_into().unwrap());
    if file_hdr_sz > 28 { inp.seek(SeekFrom::Current((file_hdr_sz - 28) as i64))?; }

    let mut out = File::create(dst)?;
    let mut chdr = [0u8; 12];
    for _ in 0..total_chunks {
        inp.read_exact(&mut chdr)?;
        let ctype = u16::from_le_bytes(chdr[0..2].try_into().unwrap());
        let chunk_sz = u32::from_le_bytes(chdr[4..8].try_into().unwrap()) as u64;
        let bytes = chunk_sz * blk_sz;
        if chunk_hdr_sz > 12 { inp.seek(SeekFrom::Current((chunk_hdr_sz - 12) as i64))?; }
        match ctype {
            0xCAC1 => { io::copy(&mut (&mut inp).take(bytes), &mut out)?; } // RAW
            0xCAC2 => {
                let mut val = [0u8; 4]; inp.read_exact(&mut val)?;
                let block: Vec<u8> = val.iter().copied().cycle().take(blk_sz as usize).collect();
                for _ in 0..chunk_sz { out.write_all(&block)?; }
            }
            0xCAC3 => { out.seek(SeekFrom::Current(bytes as i64))?; } // DONT_CARE
            0xCAC4 => { inp.seek(SeekFrom::Current(4))?; } // CRC32
            other => return Err(io::Error::new(io::ErrorKind::InvalidData, format!("unknown sparse chunk 0x{other:x}"))),
        }
    }
    if total_blks > 0 { out.set_len(total_blks * blk_sz)?; }
    out.flush()
}

/// Extract an ext4 image into `dest_dir` without root using e2fsprogs `debugfs`.
pub fn extract_ext4(raw_img: &Path, dest_dir: &Path) -> io::Result<()> {
    fs::create_dir_all(dest_dir)?;
    let cmd_str = format!("rdump / {}", dest_dir.display());
    let status = Command::new("debugfs").arg("-R").arg(&cmd_str).arg(raw_img).status()?;
    if !status.success() {
        return Err(io::Error::new(io::ErrorKind::Other, format!("debugfs failed with {status}")));
    }
    Ok(())
}
