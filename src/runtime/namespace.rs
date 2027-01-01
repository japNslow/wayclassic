//! Unprivileged Linux user+mount+PID namespace (`unshare -Urmpf`) + `chroot` container helper.
//! Keeps all guest PIDs/TIDs < 65535 (required by Android 4.4 Bionic's 16-bit recursive mutex owner field).

use std::fs;
use std::path::Path;
use std::process::Command;

pub fn unshare_supported() -> bool {
    Command::new("unshare").args(["-Urmpf", "true"]).status().map(|s| s.success()).unwrap_or(false)
        || Command::new("unshare").args(["-Urm", "true"]).status().map(|s| s.success()).unwrap_or(false)
}

pub fn pidns_supported() -> bool {
    Command::new("unshare").args(["-Urmpf", "--mount-proc", "true"]).status().map(|s| s.success()).unwrap_or(false)
}

pub fn in_pidns() -> bool {
    std::env::var("WAYCLASSIC_IN_PIDNS").as_deref() == Ok("1")
}

fn resolve_host_qemu(qemu_bin: &str) -> String {
    let rel = std::path::PathBuf::from("build").join(qemu_bin);
    if rel.is_file() {
        if let Ok(abs) = fs::canonicalize(&rel) { return abs.display().to_string(); }
    }
    if let Ok(exe) = std::env::current_exe() {
        for anc in exe.ancestors().skip(1).take(4) {
            let p = anc.join(&rel);
            if p.is_file() { return p.display().to_string(); }
        }
    }
    format!("/usr/bin/{qemu_bin}")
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

/// Mount container bind mounts once when already inside the shared `unshare -Urmpf` PID+mount namespace.
pub fn setup_container_mounts(root: &Path, run_dir: &Path, qemu_bin: &str) {
    ensure_chroot_mountpoints(root);
    let hq = resolve_host_qemu(qemu_bin);
    let script = format!(
        "mount --bind /usr/lib '{r}/usr/lib'; \
         mount --bind /lib64 '{r}/lib64'; \
         mount --bind '{hq}' '{r}/usr/bin/{q}'; \
         mount --bind '{run}' '{r}/dev/wc_run'; \
         mount -t proc proc '{r}/proc' 2>/dev/null || mount --rbind /proc '{r}/proc' 2>/dev/null || true; \
         for d in null zero urandom random; do mount --bind /dev/$d '{r}/dev/'$d 2>/dev/null || true; done",
        r = root.display(), run = run_dir.display(), hq = hq, q = qemu_bin
    );
    let _ = Command::new("sh").args(["-c", &script]).status();
}

/// Wrap an Android guest command inside `chroot <root>` (reusing container PIDns if active, else `unshare -Urmpf`).
pub fn build_chroot_command(
    root: &Path,
    run_dir: Option<&Path>,
    qemu_bin: &str,
    envs: &[(String, String)],
    prog: &str,
    args: &[String],
) -> Command {
    if in_pidns() {
        let mut cmd = Command::new("chroot");
        cmd.env_clear().arg(root).arg(format!("/usr/bin/{qemu_bin}")).arg("-0").arg(prog);
        if std::env::var("WC_STRACE").is_ok() { cmd.arg("-strace"); }
        for (k, v) in envs {
            if v.contains(',') { cmd.env(k, v); } else { cmd.arg("-E").arg(format!("{k}={v}")); }
        }
        cmd.arg(prog).args(args);
        return cmd;
    }
    ensure_chroot_mountpoints(root);
    let hq = resolve_host_qemu(qemu_bin);
    let mut script = format!(
        "set -e; \
         mount --bind /usr/lib '{r}/usr/lib'; \
         mount --bind /lib64 '{r}/lib64'; \
         mount --bind '{hq}' '{r}/usr/bin/{q}'; \
         mount -t proc proc '{r}/proc' 2>/dev/null || mount --rbind /proc '{r}/proc' 2>/dev/null || true; \
         for d in null zero urandom random; do mount --bind /dev/$d '{r}/dev/'$d 2>/dev/null || true; done; ",
        r = root.display(), hq = hq, q = qemu_bin
    );
    if let Some(run) = run_dir {
        script.push_str(&format!("mount --bind '{}' '{}/dev/wc_run'; ", run.display(), root.display()));
    }
    script.push_str("exec env -i");
    for (k, v) in envs {
        if v.contains(',') {
            script.push_str(&format!(" '{}={}'", k, v.replace('\'', "'\\''")));
        }
    }
    script.push_str(&format!(" chroot '{}' /usr/bin/{} -0 '{}'", root.display(), qemu_bin, prog));
    if std::env::var("WC_STRACE").is_ok() { script.push_str(" -strace"); }
    for (k, v) in envs {
        if !v.contains(',') {
            script.push_str(&format!(" -E '{}={}'", k, v.replace('\'', "'\\''")));
        }
    }
    script.push_str(&format!(" '{prog}'"));
    for a in args {
        script.push_str(&format!(" '{}'", a.replace('\'', "'\\''")));
    }
    let mut cmd = Command::new("unshare");
    if pidns_supported() {
        cmd.args(["-Urmpf", "--mount-proc", "sh", "-c", &script]);
    } else {
        cmd.args(["-Urm", "sh", "-c", &script]);
    }
    cmd
}
