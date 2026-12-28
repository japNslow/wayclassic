//! Unprivileged Linux user+mount namespace (`unshare -Urm`) + `chroot` container helper.
//! Binds host `/usr/lib`, `/lib64`, `qemu-arm`/`qemu-aarch64`, and `run/` into the guest rootfs
//! (none of these collide with Android's `/system`, `/vendor`, `/data`, or `/dev`).

use std::fs;
use std::path::Path;
use std::process::Command;

pub fn unshare_supported() -> bool {
    Command::new("unshare")
        .args(["-Urm", "true"])
        .status()
        .map(|s| s.success())
        .unwrap_or(false)
}

/// Prepare mount-point stubs inside `root` for host x86_64 QEMU libs & `dev/wc_run`.
pub fn ensure_chroot_mountpoints(root: &Path) {
    for d in ["usr/lib", "lib64", "usr/bin", "dev/wc_run", "proc"] {
        let _ = fs::create_dir_all(root.join(d));
    }
    for f_rel in ["usr/bin/qemu-arm", "usr/bin/qemu-aarch64", "dev/null", "dev/zero", "dev/urandom", "dev/random"] {
        let f = root.join(f_rel);
        if !f.exists() { let _ = fs::write(&f, b""); }
    }
}

/// Wrap an Android guest command inside `unshare -Urm` + bind mounts + `chroot <root>`.
/// Inside the chroot, `WAYCLASSIC_FB` and `WAYCLASSIC_BINDER32` are reached under `/dev/wc_run/...`.
pub fn build_chroot_command(
    root: &Path,
    run_dir: Option<&Path>,
    qemu_bin: &str,
    envs: &[(String, String)],
    prog: &str,
    args: &[String],
) -> Command {
    ensure_chroot_mountpoints(root);
    let mut script = format!(
        "set -e; \
         mount --bind /usr/lib '{r}/usr/lib'; \
         mount --bind /lib64 '{r}/lib64'; \
         mount --bind /usr/bin/{q} '{r}/usr/bin/{q}'; \
         mount --rbind /proc '{r}/proc' 2>/dev/null || true; \
         for d in null zero urandom random; do mount --bind /dev/$d '{r}/dev/'$d 2>/dev/null || true; done; ",
        r = root.display(),
        q = qemu_bin,
    );
    if let Some(run) = run_dir {
        script.push_str(&format!("mount --bind '{}' '{}/dev/wc_run'; ", run.display(), root.display()));
    }
    script.push_str(&format!("exec env -i chroot '{}' /usr/bin/{} -0 '{}'", root.display(), qemu_bin, prog));
    if std::env::var("WC_STRACE").is_ok() { script.push_str(" -strace"); }
    for (k, v) in envs {
        script.push_str(&format!(" -E '{}={}'", k, v.replace('\'', "'\\''")));
    }
    script.push_str(&format!(" '{prog}'"));
    for a in args {
        script.push_str(&format!(" '{}'", a.replace('\'', "'\\''")));
    }
    let mut cmd = Command::new("unshare");
    cmd.args(["-Urm", "sh", "-c", &script]);
    cmd
}
