use std::path::Path;
use wayclassic::importer::{init_rc, prop};
use wayclassic::protocol::{FbHeader, FB_MAGIC};

#[test]
fn test_build_prop_and_binder_selection() {
    let sample = "\
# Gingerbread TouchWiz
ro.product.brand=samsung
ro.product.model=GT-I9100
ro.build.version.release=2.3.6
ro.build.version.sdk=10
";
    let p = prop::parse_props(sample);
    assert_eq!(p.get("ro.product.model").map(|s| s.as_str()), Some("GT-I9100"));
    assert_eq!(prop::guess_api("2.3.6"), 10);
    assert_eq!(prop::guess_api("4.4.4"), 19);
    assert_eq!(prop::guess_api("11"), 30);
    assert_eq!(prop::detect_skin(&p, Path::new("/nonexistent")), "TouchWiz");
    assert_eq!(prop::recommended_binder_mode(10), "binder32");
    assert_eq!(prop::recommended_binder_mode(19), "binder32");
    assert_eq!(prop::recommended_binder_mode(21), "binderfs");
    assert_eq!(prop::recommended_binder_mode(30), "binderfs");
}

#[test]
fn test_init_rc_parser() {
    let rc = "\
on init
    export BOOTCLASSPATH /system/framework/core.jar:/system/framework/framework.jar

service servicemanager /system/bin/servicemanager
    class core

service bootanim /system/bin/bootanimation
    disabled
    oneshot
";
    let plan = init_rc::parse_init_rc(rc);
    assert_eq!(plan.exports.get("BOOTCLASSPATH").unwrap(), "/system/framework/core.jar:/system/framework/framework.jar");
    assert_eq!(plan.services.len(), 2);
    assert_eq!(plan.services[0].name, "servicemanager");
    assert!(!plan.services[0].disabled);
    assert_eq!(plan.services[1].name, "bootanim");
    assert!(plan.services[1].disabled && plan.services[1].oneshot);
}

#[test]
fn test_fb_header_layout() {
    let hdr = FbHeader::new(480, 800);
    let raw = hdr.to_bytes();
    assert_eq!(&raw[0..4], &FB_MAGIC);
    assert_eq!(u32::from_le_bytes(raw[8..12].try_into().unwrap()), 480);
    assert_eq!(u32::from_le_bytes(raw[12..16].try_into().unwrap()), 800);
    assert_eq!(u32::from_le_bytes(raw[16..20].try_into().unwrap()), 480 * 4);
}
