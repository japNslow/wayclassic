use std::env;
use std::path::Path;
use std::process;
use wayclassic::{doctor, importer, protocol, runtime, store};

fn usage() {
    eprintln!(
        "wayclassic {} — Waydroid-inspired Linux runner for classic ARM32 & ARM64 Android\n\n\
         Usage:\n  \
           wayclassic doctor                              Check binderfs, overlayfs, qemu-arm/aarch64, Intel iGPU\n  \
           wayclassic import <rom.zip|img> [id]           Import CWM/TWRP/OTA ZIP or sparse/raw image\n  \
           wayclassic list                                List imported firmware images\n  \
           wayclassic run <id> [--panel] [-v|--verbose] [--strace] [--dry-run]\n  \
                                                          Start container + SDL2 display (--panel opens GUI remote, -v/-vv/--strace streams logs & syscalls)\n  \
           wayclassic shell <id> [cmd...]                 Run Android shell/command (auto arm32/arm64)\n  \
           wayclassic app <id> <app.apk> [class|activity] Launch 32-bit/64-bit APK or Dalvik class\n  \
           wayclassic install <id> <app.apk>              Install APK via guest PackageManager\n  \
           wayclassic record <id> start|stop|toggle       Control screen recording (F9)\n  \
           wayclassic call <id> <number>                  Trigger an incoming phone call on virtual SIM\n  \
           wayclassic sms <id> <from> <text>              Deliver an incoming SMS (UTF-8 / Cyrillic) to virtual SIM\n  \
           wayclassic net <id> status|on|off|block|unblock|clear\n  \
                                                          Toggle mobile data and manage live DNS NXDOMAIN list\n  \
           wayclassic snapshot <id> <name>                Save an overlayfs /data snapshot\n  \
           wayclassic restore <id> <name>                 Restore a saved snapshot\n  \
           wayclassic delete <id>                         Remove an imported image\n  \
           wayclassic demo-display                        Open SDL2 framebuffer test on Intel iGPU",
        env!("CARGO_PKG_VERSION")
    );
}

fn main() {
    let args: Vec<String> = env::args().skip(1).collect();
    if args.is_empty() { usage(); return; }
    if let Err(e) = dispatch(&args) { eprintln!("error: {e}"); process::exit(1); }
}

fn dispatch(args: &[String]) -> Result<(), Box<dyn std::error::Error>> {
    match args[0].as_str() {
        "doctor" => { if !doctor::run_doctor() { process::exit(1); } Ok(()) }
        "import" if args.len() >= 2 => {
            let m = importer::import_firmware(Path::new(&args[1]), args.get(2).map(|s| s.as_str()))?;
            println!("Imported '{}' -> {} (Android {} API {}, {}, binder={})", m.id, m.name, m.release, m.api, m.abi, m.binder_mode);
            Ok(())
        }
        "list" => {
            let imgs = store::list_images()?;
            if imgs.is_empty() { println!("No images imported yet. Run: wayclassic import <rom.zip|system.img>"); }
            for m in imgs { println!("  {:<16} Android {:<5} (API {:<2}) {:<12} {:<10} {}", m.id, m.release, m.api, m.abi, m.binder_mode, m.name); }
            Ok(())
        }
        "run" if args.len() >= 2 => {
            let flags = &args[2..];
            let vv = flags.iter().any(|a| a == "-vv");
            let opts = runtime::RunOpts {
                dry_run: flags.iter().any(|a| a == "--dry-run"),
                panel: flags.iter().any(|a| a == "--panel"),
                verbose: vv || flags.iter().any(|a| a == "-v" || a == "--verbose"),
                strace: vv || flags.iter().any(|a| a == "--strace"),
            };
            runtime::run_vm(&args[1], opts).map_err(Into::into)
        }
        "shell" if args.len() >= 2 => {
            let code = runtime::app_runner::run_shell(&args[1], &args[2..])?;
            if code != 0 { process::exit(code); }
            Ok(())
        }
        "app" if args.len() >= 3 => {
            let code = runtime::app_runner::run_app(&args[1], Path::new(&args[2]), args.get(3).map(|s| s.as_str()))?;
            if code != 0 { process::exit(code); }
            Ok(())
        }
        "install" if args.len() >= 3 => runtime::install_apk(&args[1], Path::new(&args[2])).map_err(Into::into),
        "record" if args.len() == 3 && matches!(args[2].as_str(), "start" | "stop" | "toggle") => {
            let paths = store::ImagePaths::for_id(&args[1]);
            let sock = std::os::unix::net::UnixDatagram::unbound()?;
            sock.set_nonblocking(true)?;
            sock.send_to(args[2].as_bytes(), paths.run.join("fb0.rec"))?;
            println!("Recording request sent. Output directory: {}", paths.shared.join("Movies/ScreenRecorder").display());
            Ok(())
        }
        "call" if args.len() >= 3 => {
            let sock = store::ImagePaths::for_id(&args[1]).run.join("modem.sock");
            runtime::rild::send_modem_cmd(&sock, &format!("CALL {}", args[2]))?;
            println!("Incoming call from {} triggered.", args[2]); Ok(())
        }
        "hangup" if args.len() >= 2 => {
            let sock = store::ImagePaths::for_id(&args[1]).run.join("modem.sock");
            runtime::rild::send_modem_cmd(&sock, "HANGUP")?; Ok(())
        }
        "sms" if args.len() >= 4 => {
            let sock = store::ImagePaths::for_id(&args[1]).run.join("modem.sock");
            let text = args[3..].join(" ");
            runtime::rild::send_modem_cmd(&sock, &format!("SMS {} {}", args[2], text))?;
            println!("Incoming SMS from {} delivered.", args[2]); Ok(())
        }
        "net" if args.len() >= 3 => {
            let paths = store::ImagePaths::for_id(&args[1]);
            let net_sock = paths.run.join("net.sock");
            let modem_sock = paths.run.join("modem.sock");
            let cmd = match (args[2].as_str(), args.get(3).map(String::as_str)) {
                ("status", _) => "STATUS".to_string(),
                ("on", _) => { let _ = runtime::rild::send_modem_cmd(&modem_sock, "DATA 1"); "DATA 1".into() }
                ("off", _) => { let _ = runtime::rild::send_modem_cmd(&modem_sock, "DATA 0"); "DATA 0".into() }
                ("block", Some(d)) => format!("BLOCK {d}"),
                ("unblock", Some(d)) => format!("UNBLOCK {d}"),
                ("map", Some(d)) if args.len() >= 5 => format!("MAP {d} {}", args[4]),
                ("unmap", Some(d)) => format!("UNMAP {d}"),
                ("clear", _) => "CLEAR".into(),
                _ => { usage(); process::exit(2); }
            };
            print!("{}", runtime::dnsproxy::send_net_cmd(&net_sock, &cmd)?);
            Ok(())
        }
        "snapshot" if args.len() >= 3 => {
            let p = runtime::overlay::create_snapshot(&store::ImagePaths::for_id(&args[1]), &args[2])?;
            println!("Snapshot saved: {}", p.display()); Ok(())
        }
        "restore" if args.len() >= 3 => {
            runtime::overlay::restore_snapshot(&store::ImagePaths::for_id(&args[1]), &args[2])?;
            println!("Snapshot '{}' restored.", args[2]); Ok(())
        }
        "delete" if args.len() >= 2 => { store::delete_image(&args[1])?; println!("Deleted '{}'.", args[1]); Ok(()) }
        "demo-display" => {
            let fb = std::env::temp_dir().join("wayclassic-demo.fb0");
            let sock = std::env::temp_dir().join("wayclassic-demo.sock");
            protocol::init_fb_file(&fb, 480, 800)?;
            let mut ch = runtime::runner::spawn_display(Path::new("build/wayclassic-display"), &fb, &sock, "wayclassic — Intel iGPU Demo")?;
            let _ = ch.wait(); Ok(())
        }
        _ => { usage(); process::exit(2); }
    }
}
