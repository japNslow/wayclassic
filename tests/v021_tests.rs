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

#[test]
fn test_ril_pdu_and_virtual_sim() {
    use std::io::Read;
    use wayclassic::runtime::{ril_pdu, rild};
    let pdu = ril_pdu::encode_deliver_pdu("+79991234567", "Привет!");
    assert!(pdu.starts_with("00040B91"));
    // Sample GSM 7-bit SMS-SUBMIT to +79991234567 with text "Hi"
    let decoded = ril_pdu::decode_submit_pdu("0001000B919799214365F7000002C834").unwrap();
    assert_eq!(decoded.0, "+79991234567");
    assert_eq!(decoded.1, "Hi");

    let root = tmp_dir("ril");
    let msock = root.join("modem.sock");
    let srv = rild::start_rild(&root, &msock, true).unwrap();
    let mut s = UnixStream::connect(root.join("dev/socket/rild")).unwrap();
    s.set_read_timeout(Some(Duration::from_secs(2))).unwrap();
    // Drain initial unsolicited frame (RIL_UNSOL_RIL_CONNECTED = 1034)
    let mut lenb = [0u8; 4];
    s.read_exact(&mut lenb).unwrap();
    let mut buf = vec![0u8; u32::from_be_bytes(lenb) as usize];
    s.read_exact(&mut buf).unwrap();
    assert_eq!(i32::from_le_bytes(buf[0..4].try_into().unwrap()), 1);
    assert_eq!(i32::from_le_bytes(buf[4..8].try_into().unwrap()), 1034);
    srv.stop();
    let _ = fs::remove_dir_all(&root);
}
