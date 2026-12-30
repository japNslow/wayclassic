use std::collections::BTreeMap;
use std::io::{Cursor, Read, Write};
use std::os::unix::net::UnixStream;
use wayclassic::importer::{boot_img, transfer_list, updater_script};
use wayclassic::runtime::{binder32, elf, input, prop_area};

#[test]
fn test_transfer_list_and_updater_script() {
    let list = "4\n3\n0\n0\nnew 2,1,2\nzero 2,0,1\n";
    let mut src = Cursor::new(vec![0xABu8; 4096]);
    let out = std::env::temp_dir().join("wc_test_tl.img");
    let sz = transfer_list::build_from_reader(list, &mut src, &out).unwrap();
    assert_eq!(sz, 3 * 4096);
    let data = std::fs::read(&out).unwrap();
    assert_eq!(data[0], 0);
    assert_eq!(data[4096], 0xAB);
    let _ = std::fs::remove_file(&out);

    let acts = updater_script::parse_updater_script(
        "symlink(\"toolbox\", \"/system/bin/ls\", \"/system/bin/cat\");\nset_perm(0, 0, 0755, \"/system/bin/sh\");",
    );
    assert_eq!(acts.symlinks.len(), 2);
    assert_eq!(acts.symlinks[0], ("toolbox".into(), "/system/bin/ls".into()));
    assert_eq!(acts.exec_paths, vec!["/system/bin/sh".to_string()]);
}

#[test]
fn test_cpio_prop_area_and_elf_detection() {
    // Minimal valid newc cpio ("070701") with init.rc ("on init\n")
    let name = b"init.rc\0";
    let body = b"on init\n";
    let mut cpio = Vec::new();
    cpio.extend_from_slice(format!("070701{:08x}{:08x}{:08x}{:08x}{:08x}{:08x}{:08x}{:08x}{:08x}{:08x}{:08x}{:08x}{:08x}",
        1, 0x81a4, 0, 0, 1, 0, body.len(), 0, 0, 0, 0, name.len(), 0).as_bytes());
    cpio.extend_from_slice(name);
    while cpio.len() % 4 != 0 { cpio.push(0); }
    cpio.extend_from_slice(body);
    let entries = boot_img::parse_cpio(&cpio);
    assert_eq!(entries.len(), 1);
    assert_eq!(entries[0].name, "init.rc");

    let mut props = BTreeMap::new();
    props.insert("ro.product.model".into(), "GT-I9100".into());
    let v1 = prop_area::build_prop_area(19, &props);
    assert_eq!(u32::from_le_bytes(v1[12..16].try_into().unwrap()), prop_area::PROP_VERSION_V1);
    assert_eq!(u32::from_le_bytes(v1[0..4].try_into().unwrap()), 1);
    // V1 TOC starts at byte 32: upper 8 bits = key len (16), lower 24 bits = info offset (1024).
    assert_eq!(u32::from_le_bytes(v1[32..36].try_into().unwrap()), (16 << 24) | 1024);
    let pf = std::env::temp_dir().join("wc_test_props");
    assert_eq!(prop_area::write_prop_area(&pf, 19, &props).unwrap(), 1);
    props.insert("sys.boot_completed".into(), "1".into());
    assert_eq!(prop_area::write_prop_area(&pf, 19, &props).unwrap(), 2);
    assert_eq!(std::fs::metadata(&pf).unwrap().len(), prop_area::PROP_AREA_SIZE as u64);
    let _ = std::fs::remove_file(&pf);
    let v2 = prop_area::build_prop_area(30, &props);
    assert_eq!(u32::from_le_bytes(v2[12..16].try_into().unwrap()), prop_area::PROP_VERSION_V2);

    let mut arm32 = [0u8; 24]; arm32[0..4].copy_from_slice(b"\x7fELF"); arm32[4] = 1; arm32[18] = 40;
    let mut arm64 = [0u8; 24]; arm64[0..4].copy_from_slice(b"\x7fELF"); arm64[4] = 2; arm64[18] = 183;
    assert_eq!(elf::detect_bytes(&arm32), elf::GuestArch::Arm32);
    assert_eq!(elf::detect_bytes(&arm64), elf::GuestArch::Arm64);
    assert_eq!(elf::detect_bytes(b"#!/system/bin/sh\n"), elf::GuestArch::Script);
    assert_eq!(input::encode_evdev(false, 1, 158, 1).len(), 16);
    assert_eq!(input::encode_evdev(true, 1, 158, 1).len(), 24);
}

#[test]
fn test_binder32_handshake() {
    let sock = std::env::temp_dir().join("wc_test_b32.sock");
    let handle = binder32::start_binder32(&sock).unwrap();
    let mut client = UnixStream::connect(&sock).unwrap();
    let mut msg = [0u8; 16];
    msg[0..4].copy_from_slice(&binder32::B32_HELLO.to_le_bytes());
    client.write_all(&msg).unwrap();
    let mut cid = [0u8; 4];
    client.read_exact(&mut cid).unwrap();
    assert!(u32::from_le_bytes(cid) >= 1);
    handle.stop();
    let _ = std::fs::remove_file(&sock);
}
