use super::{fixer, prop_area, runner};
use crate::importer::prop;
use crate::store::{load_meta, ImagePaths};
use std::fs;
use std::io;
use std::path::{Path, PathBuf};
use std::process::Command;

fn active_root(paths: &ImagePaths) -> PathBuf {
    if paths.merged.join("system").is_dir() { paths.merged.clone() } else { paths.rootfs.clone() }
}

fn ensure_props(root: &Path, api: u32) -> io::Result<PathBuf> {
    let mut props = prop::load_build_prop(root);
    props.entry("ro.kernel.qemu".into()).or_insert_with(|| "1".into());
    props.entry("ro.debuggable".into()).or_insert_with(|| "1".into());
    let prop_file = root.join("dev/__properties__");
    prop_area::write_prop_area(&prop_file, api, &props)?;
    Ok(prop_file)
}

/// Run an interactive shell or one-shot Android command (auto-picks qemu-arm vs qemu-aarch64).
pub fn run_shell(id: &str, cmd_args: &[String]) -> io::Result<i32> {
    let paths = ImagePaths::for_id(id);
    let meta = load_meta(&paths.meta_file)?;
    let root = active_root(&paths);
    fixer::prepare_tree(&root, &PathBuf::from("build/guest"))?;
    let _ = ensure_props(&root, meta.api);
    let argv = if cmd_args.is_empty() { vec!["/system/bin/sh".into()] } else { cmd_args.to_vec() };
    runner::run_guest_cmd(&root, &meta, &argv, None)
}

/// Install and launch a 32-bit/64-bit Android APK inside the container:
/// - Extracts native `lib/armeabi-v7a/*.so` (and `arm64-v8a`) to `/data/local/tmp/applib`
/// - If `entry` is a Java class (`com.example.Main`), executes directly via `dalvikvm` / `app_process`
/// - Otherwise invokes `pm install -r` (and `am start -n <entry>` if `pkg/.Activity` is given).
pub fn run_app(id: &str, apk: &Path, entry: Option<&str>) -> io::Result<i32> {
    if !apk.is_file() {
        return Err(io::Error::new(io::ErrorKind::NotFound, format!("APK not found: {}", apk.display())));
    }
    let paths = ImagePaths::for_id(id);
    let meta = load_meta(&paths.meta_file)?;
    let root = active_root(&paths);
    fixer::prepare_tree(&root, &PathBuf::from("build/guest"))?;
    let _ = ensure_props(&root, meta.api);

    let tmp_dir = root.join("data/local/tmp");
    let lib_dir = tmp_dir.join("applib");
    fs::create_dir_all(&lib_dir)?;
    let dst_apk = tmp_dir.join("app.apk");
    fs::copy(apk, &dst_apk)?;
    let _ = Command::new("unzip").args(["-ojq"]).arg(apk).arg("lib/armeabi-v7a/*.so").arg("-d").arg(&lib_dir).status();

    if let Some(target) = entry {
        if !target.contains('/') {
            let vm = if root.join("system/bin/dalvikvm32").is_file() { "/system/bin/dalvikvm32" } else { "/system/bin/dalvikvm" };
            println!("Running 32-bit Android class '{target}' from {} via {vm}...", apk.display());
            let argv = vec![vm.into(), "-cp".into(), "/data/local/tmp/app.apk".into(), target.into()];
            return runner::run_guest_cmd(&root, &meta, &argv, Some("/data/local/tmp/applib"));
        }
    }
    println!("Installing {} via guest PackageManager (pm install -r)...", apk.display());
    let code = runner::run_guest_cmd(&root, &meta, &["/system/bin/pm".into(), "install".into(), "-r".into(), "/data/local/tmp/app.apk".into()], None)?;
    if code == 0 {
        if let Some(activity) = entry {
            println!("Launching activity {activity} via am start...");
            return runner::run_guest_cmd(&root, &meta, &["/system/bin/am".into(), "start".into(), "-n".into(), activity.into()], None);
        }
    }
    Ok(code)
}
