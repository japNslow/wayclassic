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
    send_prop(&sock, "sys.powerctl", "shutdown");
    let ev1 = rx.recv_timeout(Duration::from_secs(2)).unwrap();
    let ev2 = rx.recv_timeout(Duration::from_secs(2)).unwrap();
    let ev3 = rx.recv_timeout(Duration::from_secs(2)).unwrap();
    assert!(matches!(ev1, prop_service::PropEvent::CtlStart(ref s) if s == "bootanim"));
    assert!(matches!(ev2, prop_service::PropEvent::BootCompleted));
    assert!(matches!(ev3, prop_service::PropEvent::PowerOff(ref s) if s == "shutdown"));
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

#[test]
fn legacy_radio_stays_gsm_and_uses_pre_ims_sim_status() {
    use std::io::Read;
    use wayclassic::runtime::rild;

    fn frame(s: &mut UnixStream) -> Vec<i32> {
        let mut size = [0; 4];
        s.read_exact(&mut size).unwrap();
        let mut data = vec![0; u32::from_be_bytes(size) as usize];
        s.read_exact(&mut data).unwrap();
        data.chunks_exact(4).map(|w| i32::from_le_bytes(w.try_into().unwrap())).collect()
    }
    fn request(s: &mut UnixStream, words: &[i32]) {
        s.write_all(&((words.len() * 4) as u32).to_be_bytes()).unwrap();
        for word in words { s.write_all(&word.to_le_bytes()).unwrap(); }
    }

    let root = tmp_dir("ril_gb");
    let srv = rild::start_rild_for_api(&root, &root.join("modem.sock"), false, 10).unwrap();
    let mut s = UnixStream::connect(root.join("dev/socket/rild")).unwrap();
    s.set_read_timeout(Some(Duration::from_secs(2))).unwrap();
    assert_eq!(frame(&mut s), [1, 1000, 0]);
    assert_eq!(frame(&mut s), [1, 1019]);
    assert_eq!(frame(&mut s), [1, 1002]);
    for (token, power, state) in [(7, 1, 4), (8, 0, 0)] {
        request(&mut s, &[23, token, 1, power]);
        assert_eq!(frame(&mut s), [0, token, 0]);
        assert_eq!(frame(&mut s), [1, 1000, state]);
        assert_eq!(frame(&mut s), [1, 1019]);
        assert_eq!(frame(&mut s), [1, 1002]);
    }
    request(&mut s, &[1, 9]);
    assert_eq!(&frame(&mut s)[..10], &[0, 9, 0, 1, 0, 0, -1, 1, 2, 5]);
    drop(s);
    srv.stop();
    fs::remove_dir_all(root).unwrap();
}

#[test]
fn kitkat_codec_registry_and_wake_keys_survive_repeated_boot() {
    use wayclassic::runtime::fixer::prepare_tree;
    let root = tmp_dir("kitkat");
    fs::create_dir_all(root.join("system/etc")).unwrap();
    fs::write(root.join("system/etc/media_codecs.xml"), "vorbis").unwrap();
    for _ in 0..2 {
        prepare_tree(&root, &root.join("guest"), 19).unwrap();
        assert_eq!(fs::read_to_string(root.join("etc/media_codecs.xml")).unwrap(), "vorbis");
        let kl = fs::read_to_string(root.join("system/usr/keylayout/wayclassic_touch.kl")).unwrap();
        assert!(kl.lines().any(|line| line == "key 116 POWER WAKE"));
    }
    fs::remove_dir_all(root).unwrap();
}

#[test]
fn rild_accepts_sub1_preamble_and_replies_to_requests() {
    use std::io::Read;
    use wayclassic::runtime::rild;

    let root = tmp_dir("ril_sub1");
    let srv = rild::start_rild_for_api(&root, &root.join("modem.sock"), false, 16).unwrap();
    let mut s = UnixStream::connect(root.join("dev/socket/rild")).unwrap();
    s.set_read_timeout(Some(Duration::from_secs(2))).unwrap();
    // Drain 4 unsolicited startup frames (1034, 1000, 1019, 1002).
    for _ in 0..4 {
        let mut sz = [0u8; 4];
        s.read_exact(&mut sz).unwrap();
        let mut buf = vec![0u8; u32::from_be_bytes(sz) as usize];
        s.read_exact(&mut buf).unwrap();
    }
    // Qualcomm/Sony RILJ sends raw 4-byte "SUB1" with no length header.
    s.write_all(b"SUB1").unwrap();
    // Follow immediately with RIL_REQUEST_GET_SIM_STATUS (1), token 42.
    s.write_all(&(8u32).to_be_bytes()).unwrap();
    s.write_all(&(1i32).to_le_bytes()).unwrap();
    s.write_all(&(42i32).to_le_bytes()).unwrap();
    let mut sz = [0u8; 4];
    s.read_exact(&mut sz).unwrap();
    let mut rep = vec![0u8; u32::from_be_bytes(sz) as usize];
    s.read_exact(&mut rep).unwrap();
    assert_eq!(i32::from_le_bytes(rep[0..4].try_into().unwrap()), 0);
    assert_eq!(i32::from_le_bytes(rep[4..8].try_into().unwrap()), 42);
    assert_eq!(i32::from_le_bytes(rep[8..12].try_into().unwrap()), 0);
    // API 16 RIL_REQUEST_IMS_REGISTRATION_STATE (109) must return [2, 0, 1].
    s.write_all(&(8u32).to_be_bytes()).unwrap();
    s.write_all(&(109i32).to_le_bytes()).unwrap();
    s.write_all(&(43i32).to_le_bytes()).unwrap();
    s.read_exact(&mut sz).unwrap();
    let mut ims = vec![0u8; u32::from_be_bytes(sz) as usize];
    s.read_exact(&mut ims).unwrap();
    let words: Vec<i32> = ims.chunks_exact(4).map(|w| i32::from_le_bytes(w.try_into().unwrap())).collect();
    assert_eq!(words, [0, 43, 0, 2, 0, 1]);
    drop(s);
    srv.stop();
    fs::remove_dir_all(root).unwrap();
}

#[test]
fn dns_proxy_nxdomain_and_apn_injection() {
    use std::sync::atomic::AtomicBool;
    use std::sync::Arc;
    use wayclassic::runtime::{dnsproxy, fixer};

    assert_eq!(dnsproxy::normalize_domain(" https://*.YouTube.com/watch ").as_deref(), Some("youtube.com"));
    let root = tmp_dir("dns_apn");
    fs::create_dir_all(root.join("system/etc")).unwrap();
    fs::write(root.join("system/etc/apns-conf.xml"), "<apns version=\"7\">\n</apns>\n").unwrap();
    fixer::ensure_wayclassic_apn(&root).unwrap();
    let xml = fs::read_to_string(root.join("system/etc/apns-conf.xml")).unwrap();
    assert!(xml.contains("mcc=\"250\"") && xml.contains("mnc=\"01\"") && xml.contains("WayClassic Internet"));

    let sock = root.join("net.sock");
    let bl = root.join("nxdomain.txt");
    let data = Arc::new(AtomicBool::new(true));
    let srv = dnsproxy::start_net_proxy(&sock, &bl, data).unwrap();
    assert!(dnsproxy::send_net_cmd(&sock, "BLOCK youtube.com").unwrap().starts_with("OK BLOCKED youtube.com"));
    assert_eq!(dnsproxy::send_net_cmd(&sock, "RESOLVE m.youtube.com 2").unwrap(), "NXDOMAIN\n");
    assert_eq!(dnsproxy::send_net_cmd(&sock, "DATA 0").unwrap(), "OK DATA=0\n");
    assert_eq!(dnsproxy::send_net_cmd(&sock, "RESOLVE example.com 2").unwrap(), "OFFLINE\n");
    let st = dnsproxy::send_net_cmd(&sock, "STATUS").unwrap();
    assert!(st.contains("DATA=0") && st.contains("BLOCKED=youtube.com") && st.contains("m.youtube.com:1"));
    assert!(dnsproxy::send_net_cmd(&sock, "UNBLOCK youtube.com").unwrap().starts_with("OK UNBLOCKED"));
    assert_eq!(dnsproxy::send_net_cmd(&sock, "DATA 1").unwrap(), "OK DATA=1\n");
    assert!(dnsproxy::send_net_cmd(&sock, "MAP gdata.youtube.com 127.0.0.1").unwrap().starts_with("OK MAPPED"));
    assert_eq!(dnsproxy::send_net_cmd(&sock, "RESOLVE gdata.youtube.com 2").unwrap(), "OK 127.0.0.1\n");
    assert!(dnsproxy::send_net_cmd(&sock, "UNMAP gdata.youtube.com").unwrap().starts_with("OK UNMAPPED"));
    srv.stop();
    fs::remove_dir_all(root).unwrap();
}
