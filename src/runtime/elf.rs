use std::fs::File;
use std::io::Read;
use std::path::Path;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum GuestArch {
    Arm32,
    Arm64,
    Script,
    Unknown,
}

impl GuestArch {
    pub fn qemu_bin(self) -> &'static str {
        match self {
            GuestArch::Arm64 => "qemu-aarch64",
            _ => "qemu-arm",
        }
    }

    pub fn ld_library_path(self) -> &'static str {
        match self {
            GuestArch::Arm64 => "/vendor/lib64:/system/lib64",
            _ => "/vendor/lib:/system/lib",
        }
    }

    pub fn lib_dir(self) -> &'static str {
        match self {
            GuestArch::Arm64 => "/system/lib64",
            _ => "/system/lib",
        }
    }
}

pub fn detect_bytes(head: &[u8]) -> GuestArch {
    if head.len() >= 2 && &head[0..2] == b"#!" { return GuestArch::Script; }
    if head.len() < 20 || &head[0..4] != b"\x7fELF" { return GuestArch::Unknown; }
    let class = head[4];
    let machine = u16::from_le_bytes([head[18], head[19]]);
    match (class, machine) {
        (1, 40) => GuestArch::Arm32,   // EM_ARM
        (2, 183) => GuestArch::Arm64,  // EM_AARCH64
        (2, _) => GuestArch::Arm64,
        (1, _) => GuestArch::Arm32,
        _ => GuestArch::Unknown,
    }
}

pub fn detect_file(path: &Path) -> GuestArch {
    let Ok(mut f) = File::open(path) else { return GuestArch::Unknown };
    let mut head = [0u8; 24];
    let n = f.read(&mut head).unwrap_or(0);
    detect_bytes(&head[..n])
}
