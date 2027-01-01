//! Shared framebuffer (fb0) header and input packet format between Rust runtime,
//! C/SDL2 host display (`wayclassic-display`), and ARMv7 guest `gralloc.wayclassic.so`.

use std::fs::{File, OpenOptions};
use std::io::{self, Write};
use std::path::Path;

pub const FB_MAGIC: [u8; 4] = *b"WCFB";
pub const FB_HEADER_SIZE: usize = 32;

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FbHeader {
    pub magic: [u8; 4],
    pub version: u32,
    pub width: u32,
    pub height: u32,
    pub stride: u32,
    pub format: u32, // 1 = RGBA8888
    pub frame_seq: u32,
    pub flags: u32, // bit 0 = primary display blanked by HWC
}

impl FbHeader {
    pub fn new(width: u32, height: u32) -> Self {
        Self { magic: FB_MAGIC, version: 1, width, height, stride: width * 4, format: 1, frame_seq: 0, flags: 0 }
    }

    pub fn to_bytes(&self) -> [u8; FB_HEADER_SIZE] {
        let mut buf = [0u8; FB_HEADER_SIZE];
        buf[0..4].copy_from_slice(&self.magic);
        buf[4..8].copy_from_slice(&self.version.to_le_bytes());
        buf[8..12].copy_from_slice(&self.width.to_le_bytes());
        buf[12..16].copy_from_slice(&self.height.to_le_bytes());
        buf[16..20].copy_from_slice(&self.stride.to_le_bytes());
        buf[20..24].copy_from_slice(&self.format.to_le_bytes());
        buf[24..28].copy_from_slice(&self.frame_seq.to_le_bytes());
        buf[28..32].copy_from_slice(&self.flags.to_le_bytes());
        buf
    }
}

/// Decode an Android RGB565 RLE boot splash (`/logo.rle` or `/initlogo.rle`) into RGBA8888.
pub fn load_rle_splash(root: &Path, width: u32, height: u32) -> Option<Vec<u8>> {
    let rle_path = ["logo.rle", "initlogo.rle"].iter().map(|n| root.join(n)).find(|p| p.is_file())?;
    let data = std::fs::read(rle_path).ok()?;
    let total = (width as usize) * (height as usize);
    let mut out = vec![0u8; total * 4];
    let mut px = 0usize;
    let mut i = 0usize;
    while i + 4 <= data.len() && px < total {
        let cnt = u16::from_le_bytes([data[i], data[i + 1]]) as usize;
        let c = u16::from_le_bytes([data[i + 2], data[i + 3]]);
        let r = (((c >> 11) & 31) as u32 * 255 / 31) as u8;
        let g = (((c >> 5) & 63) as u32 * 255 / 63) as u8;
        let b = ((c & 31) as u32 * 255 / 31) as u8;
        for _ in 0..cnt {
            if px >= total { break; }
            let o = px * 4;
            out[o] = r; out[o + 1] = g; out[o + 2] = b; out[o + 3] = 255;
            px += 1;
        }
        i += 4;
    }
    if px == 0 { return None; }
    Some(out)
}

/// Create and pre-size the shared `fb0` backing file, using `/logo.rle` when available.
pub fn init_fb_file_with_splash(path: &Path, width: u32, height: u32, root: Option<&Path>) -> io::Result<File> {
    if let Some(p) = path.parent() { std::fs::create_dir_all(p)?; }
    let mut f = OpenOptions::new().create(true).read(true).write(true).truncate(true).open(path)?;
    let hdr = FbHeader::new(width, height);
    f.write_all(&hdr.to_bytes())?;
    if let Some(rgba) = root.and_then(|r| load_rle_splash(r, width, height)) {
        f.write_all(&rgba)?;
        f.flush()?;
        return Ok(f);
    }
    let mut row = vec![0u8; (width * 4) as usize];
    for y in 0..height {
        let r = (18 + (y * 28 / height.max(1))) as u8;
        let g = (24 + (y * 60 / height.max(1))) as u8;
        let b = (36 + (y * 70 / height.max(1))) as u8;
        for x in 0..width as usize {
            row[x * 4] = r; row[x * 4 + 1] = g; row[x * 4 + 2] = b; row[x * 4 + 3] = 255;
        }
        f.write_all(&row)?;
    }
    f.flush()?;
    Ok(f)
}

/// Create and pre-size the shared `fb0` backing file (header + RGBA8888 pixel buffer) with a boot gradient.
pub fn init_fb_file(path: &Path, width: u32, height: u32) -> io::Result<File> {
    init_fb_file_with_splash(path, width, height, None)
}
