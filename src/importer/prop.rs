use std::collections::BTreeMap;
use std::fs;
use std::path::Path;

pub fn parse_props(text: &str) -> BTreeMap<String, String> {
    let mut map = BTreeMap::new();
    for raw in text.lines() {
        let line = raw.trim();
        if line.is_empty() || line.starts_with('#') { continue; }
        if let Some((k, v)) = line.split_once('=') {
            map.insert(k.trim().to_string(), v.trim().to_string());
        }
    }
    map
}

pub fn load_build_prop(rootfs: &Path) -> BTreeMap<String, String> {
    for rel in ["system/build.prop", "system/system/build.prop", "build.prop"] {
        let p = rootfs.join(rel);
        if let Ok(txt) = fs::read_to_string(&p) {
            return parse_props(&txt);
        }
    }
    BTreeMap::new()
}

pub fn guess_api(release: &str) -> u32 {
    match release {
        r if r.starts_with("2.3") => 10,
        r if r.starts_with("4.0") => 15,
        r if r.starts_with("4.1") => 16,
        r if r.starts_with("4.2") => 17,
        r if r.starts_with("4.3") => 18,
        r if r.starts_with("4.4") => 19,
        r if r.starts_with("5.0") => 21,
        r if r.starts_with("5.1") => 22,
        r if r.starts_with("6") => 23,
        r if r.starts_with("7.0") => 24,
        r if r.starts_with("7") => 25,
        r if r.starts_with("8.0") => 26,
        r if r.starts_with("8") => 27,
        r if r.starts_with("9") => 28,
        r if r.starts_with("10") => 29,
        r if r.starts_with("11") => 30,
        _ => 19,
    }
}

pub fn detect_skin(props: &BTreeMap<String, String>, rootfs: &Path) -> String {
    let brand = props.get("ro.product.brand").or_else(|| props.get("ro.product.manufacturer")).map(|s| s.to_lowercase()).unwrap_or_default();
    let has = |p: &str| rootfs.join(p).exists();
    if let Some(v) = props.get("ro.miui.ui.version.name") { return format!("MIUI {v}"); }
    if props.contains_key("ro.cm.version") { return "CyanogenMod".into(); }
    if props.contains_key("ro.lineage.version") { return "LineageOS".into(); }
    if brand.contains("htc") || has("system/framework/com.htc.framework.jar") { return "HTC Sense".into(); }
    if has("system/framework/twframework.jar") || brand.contains("samsung") { return "TouchWiz".into(); }
    if brand.contains("sony") || brand.contains("semc") { return "Xperia UI".into(); }
    "AOSP".into()
}

/// Kernel binderfs on 64-bit Linux uses Binder protocol v8 (Android 5.0+ / API 21+);
/// classic Android 2.3-4.4 (API < 21) expects 32-bit Binder protocol v7.
pub fn recommended_binder_mode(api: u32) -> &'static str {
    if api >= 21 { "binderfs" } else { "binder32" }
}
