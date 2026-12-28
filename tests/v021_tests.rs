use std::collections::BTreeMap;
use std::fs;
use std::io::Write;
use std::os::unix::net::UnixStream;
use std::sync::mpsc;
use std::time::{Duration, SystemTime, UNIX_EPOCH};
use wayclassic::importer::init_rc::ServiceSpec;
use wayclassic::runtime::{namespace, prop_service, supervisor};

fn tmp_dir(tag: &str) -> std::path::PathBuf {
    let n = SystemTime::now().duration_since(UNIX_EPOCH).unwrap().as_nanos();
    let d = std::env::temp_dir().join(format!("wc_v021_{tag}_{n}"));
    fs::create_dir_all(&d).unwrap();
    d
}

fn send_prop(sock: &std::path::Path, key: &str, val: &str) {
    let mut pkt = [0u8; 128];
    pkt[0..4].copy_from_slice(&1u32.to_le_bytes());
    pkt[4..4 + key.len()].copy_from_slice(key.as_bytes());
    pkt[36..36 + val.len()].copy_from_slice(val.as_bytes());
    let mut s = UnixStream::connect(sock).unwrap();
    s.write_all(&pkt).unwrap();
}

#[test]
fn test_prop_service_ctl_start_and_boot_completed() {
    let root = tmp_dir("prop");
    let (tx, rx) = mpsc::channel();
    let mut init = BTreeMap::new();
    supervisor::apply_touchwiz_props(&mut init);
    let srv = prop_service::start_prop_service(&root, 19, init, tx).unwrap();
    let sock = root.join("dev/socket/property_service");
    send_prop(&sock, "ctl.start", "bootanim");
    send_prop(&sock, "persist.sys.locale", "ru_RU");
    send_prop(&sock, "sys.boot_completed", "1");
    let ev1 = rx.recv_timeout(Duration::from_secs(2)).unwrap();
    let ev2 = rx.recv_timeout(Duration::from_secs(2)).unwrap();
    assert!(matches!(ev1, prop_service::PropEvent::CtlStart(ref s) if s == "bootanim"));
    assert!(matches!(ev2, prop_service::PropEvent::BootCompleted));
    assert_eq!(fs::read_to_string(root.join("data/property/persist.sys.locale")).unwrap(), "ru_RU");
    srv.stop();
    let _ = fs::remove_dir_all(&root);
}

#[test]
fn test_supervisor_order_and_namespace_stubs() {
    let root = tmp_dir("sup");
    fs::create_dir_all(root.join("system/bin")).unwrap();
    fs::write(root.join("system/bin/bootanimation"), b"ELF").unwrap();
    let mk = |n: &str| ServiceSpec { name: n.into(), argv: vec![format!("/system/bin/{n}")], disabled: false, oneshot: false };
    let ordered = supervisor::ordered_core_services(&[mk("rild"), mk("zygote"), mk("surfaceflinger"), mk("servicemanager")]);
    let names: Vec<_> = ordered.iter().map(|s| s.name.as_str()).collect();
    assert_eq!(names, vec!["servicemanager", "wc_healthd", "surfaceflinger", "zygote"]);
    assert!(supervisor::resolve_ctl_service("bootanim", &[], &root).is_some());
    namespace::ensure_chroot_mountpoints(&root);
    assert!(root.join("dev/wc_run").is_dir() && root.join("dev/urandom").is_file() && root.join("usr/lib").is_dir());
    let _ = fs::remove_dir_all(&root);
}
