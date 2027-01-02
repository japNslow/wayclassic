use super::elf::{detect_file, GuestArch};
use super::namespace;
use crate::importer::init_rc::ServiceSpec;
use crate::store::ImageMeta;
use std::ffi::CString;
use std::fs::{self, File};
use std::io;
use std::os::fd::IntoRawFd;
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::{MetadataExt, PermissionsExt};
use std::os::unix::net::UnixListener;
use std::os::unix::process::CommandExt;
use std::path::Path;
use std::process::{Child, Command, Stdio};
use std::sync::OnceLock;

extern "C" {
    fn open(path: *const std::ffi::c_char, oflag: i32, ...) -> i32;
    fn dup2(oldfd: i32, newfd: i32) -> i32;
    fn close(fd: i32) -> i32;
}

fn use_chroot() -> bool {
    static CACHE: OnceLock<bool> = OnceLock::new();
    *CACHE.get_or_init(namespace::unshare_supported)
}

fn collect_envs(
    root: &Path, meta: &ImageMeta, arch: GuestArch, chroot: bool,
    fb_path: Option<&Path>, binder32_sock: Option<&Path>, extra_lib: Option<&str>, sock_name: Option<&str>,
) -> Vec<(String, String)> {
    let base_ld = format!("{}:/system/vendor/lib", arch.ld_library_path());
    let ld_path = match extra_lib {
        Some(extra) => format!("{extra}:{base_ld}"),
        None => base_ld,
    };
    let mut envs = vec![
        ("BOOTCLASSPATH".into(), meta.bootclasspath.clone()),
        ("ANDROID_ROOT".into(), "/system".into()),
        ("ANDROID_DATA".into(), "/data".into()),
        ("PATH".into(), "/sbin:/vendor/bin:/system/sbin:/system/bin:/system/xbin".into()),
        ("ANDROID_ASSETS".into(), "/system/app".into()),
        ("ANDROID_STORAGE".into(), "/storage".into()),
        ("ANDROID_BOOTLOGO".into(), "1".into()),
        ("ASEC_MOUNTPOINT".into(), "/mnt/asec".into()),
        ("LOOP_MOUNTPOINT".into(), "/mnt/obb".into()),
        ("EXTERNAL_STORAGE".into(), "/storage/emulated/legacy".into()),
        ("EMULATED_STORAGE_SOURCE".into(), "/mnt/shell/emulated".into()),
        ("EMULATED_STORAGE_TARGET".into(), "/storage/emulated".into()),
        ("LD_LIBRARY_PATH".into(), ld_path),
        ("WAYCLASSIC_API".into(), meta.api.to_string()),
    ];
    if let Some(dir) = root.parent().and_then(|p| p.metadata().ok()) {
        envs.push(("WC_INSTANCE".into(), format!("{:x}.{:x}", dir.dev(), dir.ino())));
    }
    if let Some(fb) = fb_path {
        let p = if chroot { "/dev/wc_run/fb0".into() } else { fb.display().to_string() };
        envs.push(("WAYCLASSIC_FB".into(), p));
    }
    if let Some(bs) = binder32_sock {
        let p = if chroot { "/dev/wc_run/binder32.sock".into() } else { bs.display().to_string() };
        envs.push(("WAYCLASSIC_BINDER32".into(), p));
    }
    let lib_dir = arch.lib_dir();
    let mut preloads = Vec::new();
    // Put libwc_shim.so FIRST so libwc_binder32.so resolves geteuid() to our virtual UID tracker.
    if root.join(format!("{}/libwc_shim.so", lib_dir.trim_start_matches('/'))).is_file() {
        preloads.push(format!("{lib_dir}/libwc_shim.so"));
    }
    let b32 = arch != GuestArch::Arm64 && meta.binder_mode == "binder32"
        && root.join("system/lib/libwc_binder32.so").is_file();
    if b32 {
        preloads.push("/system/lib/libwc_binder32.so".to_string());
    } else if root.join(format!("{}/libwc_ashmem.so", lib_dir.trim_start_matches('/'))).is_file() {
        preloads.push(format!("{lib_dir}/libwc_ashmem.so"));
    }
    if meta.api <= 16 && arch != GuestArch::Arm64 && sock_name == Some("zygote")
        && root.join("system/lib/libwc_power.so").is_file() {
        preloads.push("/system/lib/libwc_power.so".into());
    }
    if !preloads.is_empty() { envs.push(("LD_PRELOAD".into(), preloads.join(":"))); }
    if meta.api < 19 {
        envs.push(("ANDROID_PROPERTY_WORKSPACE".into(), format!("9,{}", super::prop_area::PROP_AREA_SIZE)));
    }
    if let Some(sn) = sock_name {
        envs.push((format!("ANDROID_SOCKET_{sn}"), "10".into()));
    }
    if let Ok(v) = std::env::var("WC_DEBUG") { envs.push(("WC_DEBUG".into(), v)); }
    envs
}

fn attach_inherited_fds(cmd: &mut Command, root: &Path, api: u32, sock_name: Option<&str>) {
    let prop_cpath = if api < 19 {
        CString::new(root.join("dev/__properties__").as_os_str().as_bytes()).ok()
    } else { None };
    let sock_fd: Option<i32> = sock_name.and_then(|sn| {
        let sp = root.join("dev/socket").join(sn);
        let _ = fs::remove_file(&sp);
        if let Some(d) = sp.parent() { let _ = fs::create_dir_all(d); }
        let l = UnixListener::bind(&sp).ok()?;
        let _ = fs::set_permissions(&sp, fs::Permissions::from_mode(0o666));
        Some(l.into_raw_fd())
    });
    if prop_cpath.is_none() && sock_fd.is_none() { return; }
    unsafe {
        cmd.pre_exec(move || {
            if let Some(ref cp) = prop_cpath {
                let fd = open(cp.as_ptr(), 0); // O_RDONLY without O_CLOEXEC
                if fd >= 0 && fd != 9 { let _ = dup2(fd, 9); let _ = close(fd); }
            }
            if let Some(sfd) = sock_fd {
                let _ = dup2(sfd, 10); // dup2 clears O_CLOEXEC on fd 10
                if sfd != 10 { let _ = close(sfd); }
            }
            Ok(())
        });
    }
}

fn build_qemu_cmd(
    root: &Path, run_dir: Option<&Path>, meta: &ImageMeta, prog: &str, args: &[String],
    fb_path: Option<&Path>, binder32_sock: Option<&Path>, extra_lib: Option<&str>, sock_name: Option<&str>,
) -> Command {
    let host_bin = root.join(prog.trim_start_matches('/'));
    let arch = detect_file(&host_bin);
    let chroot = use_chroot();
    let envs = collect_envs(root, meta, arch, chroot, fb_path, binder32_sock, extra_lib, sock_name);
    let mut cmd = if chroot {
        namespace::build_chroot_command(root, run_dir, arch.qemu_bin(), &envs, prog, args)
    } else {
        let mut c = Command::new(arch.qemu_bin());
        c.env_clear();
        c.arg("-L").arg(root).arg("-0").arg(prog);
        for (k, v) in envs {
            if v.contains(',') { c.env(k, v); } else { c.arg("-E").arg(format!("{k}={v}")); }
        }
        c.arg(&host_bin).args(args);
        c
    };
    attach_inherited_fds(&mut cmd, root, meta.api, sock_name);
    cmd
}

/// Launch the host SDL2 PCM audio server (`wayclassic-audio`) bridged to PipeWire/PulseAudio.
pub fn spawn_audio_server(audio_bin: &Path, sock_path: &Path) -> io::Result<Child> {
    Command::new(audio_bin).arg(sock_path).spawn()
}

/// Launch the host GLES 2.0 Mesa server (`wayclassic-gl`) forced onto Intel/AMD Mesa iGPU.
pub fn spawn_gl_server(gl_bin: &Path, sock_path: &Path, fb_path: &Path) -> io::Result<Child> {
    Command::new(gl_bin)
        .arg(sock_path)
        .arg(fb_path)
        .env_remove("__NV_PRIME_RENDER_OFFLOAD")
        .env_remove("__VK_LAYER_NV_optimus")
        .env_remove("DRI_PRIME")
        .env_remove("MESA_LOADER_DRIVER_OVERRIDE")
        .env("__GLX_VENDOR_LIBRARY_NAME", "mesa")
        .env("__EGL_VENDOR_LIBRARY_FILENAMES", "/usr/share/glvnd/egl_vendor.d/50_mesa.json")
        .spawn()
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

/// Launch the companion PySide6 GUI remote control panel (navigation, volume, power, virtual SIM calls & SMS).
pub fn spawn_panel(panel_script: &Path, input_sock: &Path, modem_sock: &Path, title: &str) -> io::Result<Child> {
    Command::new("python3")
        .arg(panel_script)
        .arg(input_sock)
        .arg(modem_sock)
        .arg(title)
        .env_remove("__NV_PRIME_RENDER_OFFLOAD")
        .env_remove("__VK_LAYER_NV_optimus")
        .env_remove("DRI_PRIME")
        .env("QT_OPENGL", "software")
        .env("MESA_LOADER_DRIVER_OVERRIDE", "iris")
        .env("__GLX_VENDOR_LIBRARY_NAME", "mesa")
        .env("__EGL_VENDOR_LIBRARY_FILENAMES", "/usr/share/glvnd/egl_vendor.d/50_mesa.json")
        .spawn()
}

/// Spawn a single ARM32 or ARM64 Android guest service under qemu-arm / qemu-aarch64.
pub fn spawn_guest_service(
    root: &Path, log_dir: &Path, meta: &ImageMeta, fb_path: &Path, binder32_sock: Option<&Path>, svc: &ServiceSpec,
) -> io::Result<Child> {
    let prog = svc.argv.first().ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "empty argv"))?;
    let log_file = File::create(log_dir.join(format!("{}.log", svc.name)))?;
    let err_file = log_file.try_clone()?;
    let sock = match svc.name.as_str() { "zygote" | "installd" => Some(svc.name.as_str()), _ => None };
    let mut cmd = build_qemu_cmd(root, Some(log_dir), meta, prog, &svc.argv[1..], Some(fb_path), binder32_sock, None, sock);
    cmd.stdout(Stdio::from(log_file)).stderr(Stdio::from(err_file));
    cmd.spawn()
}

/// Run a one-shot or interactive guest command (sh, getprop, dalvikvm, pm, am) via qemu-arm / qemu-aarch64.
pub fn run_guest_cmd(root: &Path, meta: &ImageMeta, argv: &[String], extra_lib: Option<&str>) -> io::Result<i32> {
    let prog = argv.first().ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "empty argv"))?;
    let run_dir = root.parent().map(|p| p.join("run")).filter(|p| p.is_dir());
    let b32 = run_dir.as_ref().map(|p| p.join("binder32.sock")).filter(|p| p.exists());
    let mut cmd = build_qemu_cmd(root, run_dir.as_deref(), meta, prog, &argv[1..], None, b32.as_deref(), extra_lib, None);
    let st = cmd.status()?;
    Ok(st.code().unwrap_or(-1))
}
