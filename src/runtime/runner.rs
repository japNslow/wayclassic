use super::elf::{detect_file, GuestArch};
use crate::importer::init_rc::ServiceSpec;
use crate::store::ImageMeta;
use std::fs::File;
use std::io;
use std::path::Path;
use std::process::{Child, Command, Stdio};

fn build_qemu_cmd(
    root: &Path, meta: &ImageMeta, prog: &str, args: &[String],
    fb_path: Option<&Path>, binder32_sock: Option<&Path>, extra_lib: Option<&str>,
) -> Command {
    let host_bin = root.join(prog.trim_start_matches('/'));
    let arch = detect_file(&host_bin);
    let mut cmd = Command::new(arch.qemu_bin());
    cmd.arg("-L").arg(root).arg("-0").arg(prog);
    let ld_path = match extra_lib {
        Some(extra) => format!("{extra}:{}", arch.ld_library_path()),
        None => arch.ld_library_path().to_string(),
    };
    cmd.arg("-E").arg(format!("BOOTCLASSPATH={}", meta.bootclasspath))
        .arg("-E").arg("ANDROID_ROOT=/system")
        .arg("-E").arg("ANDROID_DATA=/data")
        .arg("-E").arg(format!("LD_LIBRARY_PATH={ld_path}"));
    if let Some(fb) = fb_path { cmd.arg("-E").arg(format!("WAYCLASSIC_FB={}", fb.display())); }
    if let Some(bs) = binder32_sock { cmd.arg("-E").arg(format!("WAYCLASSIC_BINDER32={}", bs.display())); }

    let lib_dir = arch.lib_dir();
    let mut preloads = Vec::new();
    for so in ["libwc_ashmem.so", "libwc_shim.so"] {
        if root.join(format!("{}/{so}", lib_dir.trim_start_matches('/'))).is_file() {
            preloads.push(format!("{lib_dir}/{so}"));
        }
    }
    if arch != GuestArch::Arm64 && meta.binder_mode == "binder32"
        && root.join("system/lib/libwc_binder32.so").is_file()
    {
        preloads.push("/system/lib/libwc_binder32.so".into());
    }
    if !preloads.is_empty() { cmd.arg("-E").arg(format!("LD_PRELOAD={}", preloads.join(":"))); }
    cmd.arg(&host_bin).args(args);
    cmd
}

/// Launch the host SDL2 display viewer forced onto Intel/AMD Mesa iGPU (completely bypassing NVIDIA).
pub fn spawn_display(display_bin: &Path, fb_path: &Path, input_sock: &Path, title: &str) -> io::Result<Child> {
    Command::new(display_bin)
        .arg(fb_path)
        .arg(input_sock)
        .arg(title)
        .env_remove("__NV_PRIME_RENDER_OFFLOAD")
        .env_remove("__VK_LAYER_NV_optimus")
        .env_remove("DRI_PRIME")
        .env("MESA_LOADER_DRIVER_OVERRIDE", "iris")
        .env("__GLX_VENDOR_LIBRARY_NAME", "mesa")
        .env("__EGL_VENDOR_LIBRARY_FILENAMES", "/usr/share/glvnd/egl_vendor.d/50_mesa.json")
        .env("VK_ICD_FILENAMES", "/usr/share/vulkan/icd.d/intel_icd.json")
        .env("VK_DRIVER_FILES", "/usr/share/vulkan/icd.d/intel_icd.json")
        .spawn()
}

/// Spawn a single ARM32 or ARM64 Android guest service under qemu-arm / qemu-aarch64.
pub fn spawn_guest_service(
    root: &Path, log_dir: &Path, meta: &ImageMeta, fb_path: &Path, binder32_sock: Option<&Path>, svc: &ServiceSpec,
) -> io::Result<Child> {
    let prog = svc.argv.first().ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "empty argv"))?;
    let log_file = File::create(log_dir.join(format!("{}.log", svc.name)))?;
    let err_file = log_file.try_clone()?;
    let mut cmd = build_qemu_cmd(root, meta, prog, &svc.argv[1..], Some(fb_path), binder32_sock, None);
    cmd.stdout(Stdio::from(log_file)).stderr(Stdio::from(err_file));
    cmd.spawn()
}

/// Run a one-shot or interactive guest command (sh, getprop, dalvikvm, pm, am) via qemu-arm / qemu-aarch64.
pub fn run_guest_cmd(root: &Path, meta: &ImageMeta, argv: &[String], extra_lib: Option<&str>) -> io::Result<i32> {
    let prog = argv.first().ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "empty argv"))?;
    let mut cmd = build_qemu_cmd(root, meta, prog, &argv[1..], None, None, extra_lib);
    let st = cmd.status()?;
    Ok(st.code().unwrap_or(-1))
}
