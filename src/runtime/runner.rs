use crate::importer::init_rc::ServiceSpec;
use crate::store::ImageMeta;
use std::fs::File;
use std::io;
use std::path::Path;
use std::process::{Child, Command, Stdio};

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

/// Spawn a single ARM32 Android guest service under `qemu-arm -L <root>` with log redirection.
pub fn spawn_guest_service(
    root: &Path,
    log_dir: &Path,
    meta: &ImageMeta,
    fb_path: &Path,
    svc: &ServiceSpec,
) -> io::Result<Child> {
    let prog = svc.argv.first().ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "empty argv"))?;
    let host_bin = root.join(prog.trim_start_matches('/'));
    let log_file = File::create(log_dir.join(format!("{}.log", svc.name)))?;
    let err_file = log_file.try_clone()?;

    let mut cmd = Command::new("qemu-arm");
    cmd.arg("-L").arg(root)
        .arg("-0").arg(prog)
        .arg("-E").arg(format!("BOOTCLASSPATH={}", meta.bootclasspath))
        .arg("-E").arg("ANDROID_ROOT=/system")
        .arg("-E").arg("ANDROID_DATA=/data")
        .arg("-E").arg("LD_LIBRARY_PATH=/vendor/lib:/system/lib")
        .arg("-E").arg(format!("WAYCLASSIC_FB={}", fb_path.display()));
    if root.join("system/lib/libwc_ashmem.so").is_file() {
        cmd.arg("-E").arg("LD_PRELOAD=/system/lib/libwc_ashmem.so:/system/lib/libwc_shim.so");
    }
    cmd.arg(&host_bin).args(&svc.argv[1..]);
    cmd.stdout(Stdio::from(log_file)).stderr(Stdio::from(err_file));
    cmd.spawn()
}

/// Run a one-shot guest command (such as `/system/bin/pm install -r ...`) via `qemu-arm`.
pub fn run_guest_cmd(root: &Path, meta: &ImageMeta, argv: &[String]) -> io::Result<i32> {
    let prog = argv.first().ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "empty argv"))?;
    let host_bin = root.join(prog.trim_start_matches('/'));
    let st = Command::new("qemu-arm")
        .arg("-L").arg(root).arg("-0").arg(prog)
        .arg("-E").arg(format!("BOOTCLASSPATH={}", meta.bootclasspath))
        .arg("-E").arg("ANDROID_ROOT=/system").arg("-E").arg("ANDROID_DATA=/data")
        .arg(&host_bin).args(&argv[1..])
        .status()?;
    Ok(st.code().unwrap_or(-1))
}
