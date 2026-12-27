use std::fs::{self, OpenOptions};
use std::io;
use std::os::fd::AsRawFd;
use std::path::Path;
use std::process::Command;

/// Linux `struct binderfs_device` (include/uapi/linux/android/binderfs.h): 256-byte name + major + minor.
#[repr(C)]
struct BinderfsDevice {
    name: [u8; 256],
    major: u32,
    minor: u32,
}

/// `_IOWR('b', 1, struct binderfs_device)` = (3 << 30) | (264 << 16) | ('b' << 8) | 1
const BINDER_CTL_ADD: u64 = (3u64 << 30) | (264u64 << 16) | ((b'b' as u64) << 8) | 1;

extern "C" {
    fn ioctl(fd: i32, request: u64, ...) -> i32;
}

/// Mount a private kernel `binderfs` instance at `mount_dir` and allocate isolated binder nodes.
pub fn setup_binderfs(mount_dir: &Path, nodes: &[&str]) -> io::Result<()> {
    fs::create_dir_all(mount_dir)?;
    let ctrl = mount_dir.join("binder-control");
    if !ctrl.exists() {
        let st = Command::new("mount").args(["-t", "binder", "binder"]).arg(mount_dir).status()?;
        if !st.success() {
            return Err(io::Error::new(
                io::ErrorKind::PermissionDenied,
                "failed to mount binderfs (run with sudo or inside a user+mount namespace)",
            ));
        }
    }
    let ctl_file = OpenOptions::new().read(true).write(true).open(&ctrl)?;
    for &node in nodes {
        if mount_dir.join(node).exists() { continue; }
        let mut dev = BinderfsDevice { name: [0u8; 256], major: 0, minor: 0 };
        let bytes = node.as_bytes();
        let len = bytes.len().min(255);
        dev.name[..len].copy_from_slice(&bytes[..len]);
        let rc = unsafe { ioctl(ctl_file.as_raw_fd(), BINDER_CTL_ADD, &mut dev as *mut BinderfsDevice) };
        if rc != 0 {
            let err = io::Error::last_os_error();
            if err.raw_os_error() != Some(17) { // ignore EEXIST
                return Err(err);
            }
        }
    }
    Ok(())
}

pub fn teardown_binderfs(mount_dir: &Path) {
    if mount_dir.join("binder-control").exists() {
        let _ = Command::new("umount").arg("-l").arg(mount_dir).status();
    }
}
