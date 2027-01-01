use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

pub struct Check {
    pub name: &'static str,
    pub ok: bool,
    pub detail: String,
    pub required: bool,
}

fn has_fs(fs_name: &str) -> bool {
    fs::read_to_string("/proc/filesystems")
        .map(|s| s.lines().any(|l| l.split_whitespace().last() == Some(fs_name)))
        .unwrap_or(false)
}

fn which_ver(bin: &str, flag: &str) -> Option<String> {
    let out = Command::new(bin).arg(flag).output().ok()?;
    let txt = String::from_utf8_lossy(&out.stdout);
    let err = String::from_utf8_lossy(&out.stderr);
    let line = txt.lines().next().or_else(|| err.lines().next()).unwrap_or("present");
    Some(line.trim().to_string())
}

fn find_display_bin() -> Option<PathBuf> {
    let local = PathBuf::from("build/wayclassic-display");
    if local.exists() { return Some(local); }
    let exe = std::env::current_exe().ok()?;
    for anc in exe.ancestors().skip(1).take(4) {
        let p = anc.join("build/wayclassic-display");
        if p.exists() { return Some(p); }
    }
    None
}

pub fn run_doctor() -> bool {
    let disp = find_display_bin();
    let checks = vec![
        Check { name: "Kernel binderfs", ok: has_fs("binder"), detail: "nodev binder in /proc/filesystems".into(), required: true },
        Check { name: "Kernel overlayfs", ok: has_fs("overlay"), detail: "nodev overlay in /proc/filesystems".into(), required: true },
        Check { name: "qemu-arm", ok: which_ver("qemu-arm", "--version").is_some(), detail: which_ver("qemu-arm", "--version").unwrap_or_else(|| "missing".into()), required: true },
        Check { name: "qemu-aarch64", ok: which_ver("qemu-aarch64", "--version").is_some(), detail: which_ver("qemu-aarch64", "--version").unwrap_or_else(|| "optional (for 64-bit HALs)".into()), required: false },
        Check { name: "debugfs (e2fsprogs)", ok: which_ver("debugfs", "-V").is_some(), detail: which_ver("debugfs", "-V").unwrap_or_else(|| "missing".into()), required: true },
        Check { name: "brotli", ok: which_ver("brotli", "--version").is_some(), detail: which_ver("brotli", "--version").unwrap_or_else(|| "missing".into()), required: false },
        Check { name: "unzip", ok: which_ver("unzip", "-v").is_some(), detail: which_ver("unzip", "-v").unwrap_or_else(|| "missing".into()), required: true },
        Check { name: "Mesa / Intel iGPU", ok: Path::new("/usr/share/glvnd/egl_vendor.d/50_mesa.json").exists(), detail: if Path::new("/usr/share/vulkan/icd.d/intel_icd.json").exists() { "Mesa EGL + Intel ANV ready (NVIDIA bypassed)".into() } else { "Mesa EGL check".into() }, required: false },
        Check { name: "SDL2 display binary", ok: disp.is_some(), detail: disp.map(|p| p.display().to_string()).unwrap_or_else(|| "run `make display`".into()), required: false },
    ];
    println!("wayclassic doctor — Linux host readiness\n");
    let mut all_req = true;
    for c in &checks {
        let icon = if c.ok { "[OK]  " } else if c.required { "[FAIL]" } else { "[WARN]" };
        if !c.ok && c.required { all_req = false; }
        println!("  {} {:<22} {}", icon, c.name, c.detail);
    }
    println!("\nSummary: {}", if all_req { "Ready to run classic ARM Android containers!" } else { "Missing required host packages above." });
    all_req
}
