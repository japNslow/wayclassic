//! Modular ROM family profiles so core runtime stays OS-agnostic across Android 2.3–11+.

use crate::store::ImageMeta;
use std::collections::BTreeMap;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum RomFamily {
    TouchWiz,
    Miui,
    Generic,
}

pub fn detect_family(meta: &ImageMeta, props: &BTreeMap<String, String>) -> RomFamily {
    let brand = props.get("ro.product.brand").map(String::as_str).unwrap_or("");
    let name_l = meta.name.to_lowercase();
    if brand.eq_ignore_ascii_case("samsung") || name_l.contains("touchwiz") || name_l.contains("samsung") {
        return RomFamily::TouchWiz;
    }
    if props.contains_key("ro.miui.ui.version.name") || brand.eq_ignore_ascii_case("xiaomi") || brand.eq_ignore_ascii_case("redmi") {
        return RomFamily::Miui;
    }
    RomFamily::Generic
}

pub fn apply_profile_props(family: RomFamily, api: u32, props: &mut BTreeMap<String, String>) {
    for (k, v) in [
        ("ro.kernel.qemu", "1"), ("ro.kernel.qemu.gles", "1"), ("ro.debuggable", "1"),
        ("ro.opengles.version", "131072"), ("ro.hardware.gralloc", "default"),
        ("ro.config.low_ram", "true"), ("config.disable_atlas", "true"),
        ("persist.sys.ui.hw", "false"), ("ro.setupwizard.mode", "DISABLED"),
        ("service.bootanim.exit", "0"), ("debug.sf.nobootanimation", "0"),
    ] {
        props.insert(k.into(), v.into());
    }
    if api <= 19 {
        props.insert("persist.sys.dalvik.vm.lib".into(), "libdvm.so".into());
    }
    if family == RomFamily::TouchWiz {
        for (k, v) in [("ro.tvout.enable", "false"), ("ro.SecEDS.enable", "false"), ("ro.sf.lcd_density", "320")] {
            props.insert(k.into(), v.into());
        }
    }
}

pub fn profile_park_apks(family: RomFamily) -> &'static [&'static str] {
    match family {
        RomFamily::TouchWiz => &[
            "GmsCore.apk", "GoogleServicesFramework.apk", "GooglePartnerSetup.apk", "Velvet.apk",
            "S-Voice_Android_phone.apk", "SetupWizard.apk",
            "SecSetupWizard2013.apk", "SecSetupWizard2013.odex",
            "FmmDM.apk", "FmmDM.odex", "FmmDS.apk", "FmmDS.odex",
            "com.qualcomm.location.apk", "com.qualcomm.location.odex",
            "AccuweatherPhone2013.apk", "AccuweatherPhone2013.odex",
        ],
        RomFamily::Miui => &["Provision.apk", "SetupWizard.apk"],
        RomFamily::Generic => &["SetupWizard.apk"],
    }
}
