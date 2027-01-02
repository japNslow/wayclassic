//! Modular ROM family profiles so core runtime stays OS-agnostic across Android 2.3–11+.

use crate::store::ImageMeta;
use std::collections::BTreeMap;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum RomFamily {
    TouchWiz,
    HtcSense,
    Xperia,
    Miui,
    Generic,
}

pub fn detect_family(meta: &ImageMeta, props: &BTreeMap<String, String>) -> RomFamily {
    let brand = props.get("ro.product.brand").map(String::as_str).unwrap_or("");
    let name_l = meta.name.to_lowercase();
    if brand.eq_ignore_ascii_case("samsung") || name_l.contains("touchwiz") || name_l.contains("samsung") {
        return RomFamily::TouchWiz;
    }
    if brand.to_lowercase().starts_with("htc") || name_l.contains("htc") || name_l.contains("sense") {
        return RomFamily::HtcSense;
    }
    if brand.to_lowercase().contains("sony") || name_l.contains("xperia") || name_l.contains("sony") {
        return RomFamily::Xperia;
    }
    if props.contains_key("ro.miui.ui.version.name") || brand.eq_ignore_ascii_case("xiaomi") || brand.eq_ignore_ascii_case("redmi") {
        return RomFamily::Miui;
    }
    RomFamily::Generic
}

pub fn apply_profile_props(family: RomFamily, api: u32, props: &mut BTreeMap<String, String>) {
    let (gles_flag, gles_ver) = if api >= 18 { ("1", "131072") } else { ("0", "65536") };
    let low_ram = if api >= 19 { "false" } else { "true" };
    for (k, v) in [
        ("ro.kernel.qemu", "1"), ("ro.kernel.qemu.gles", gles_flag), ("ro.debuggable", "1"),
        ("ro.opengles.version", gles_ver), ("ro.hardware.gralloc", "default"),
        ("ro.config.low_ram", low_ram), ("config.disable_atlas", "true"),
        ("persist.sys.ui.hw", "false"), ("ro.setupwizard.mode", "DISABLED"),
        ("service.bootanim.exit", "0"), ("debug.sf.nobootanimation", "0"),
        ("net.dns1", "8.8.8.8"), ("net.dns2", "1.1.1.1"), ("net.rmnet0.dns1", "8.8.8.8"),
    ] {
        props.insert(k.into(), v.into());
    }
    if api <= 15 {
        for (k, v) in [
            ("ro.FOREGROUND_APP_ADJ", "0"), ("ro.VISIBLE_APP_ADJ", "1"), ("ro.HOME_APP_ADJ", "2"),
            ("ro.PERCEPTIBLE_APP_ADJ", "3"), ("ro.HEAVY_WEIGHT_APP_ADJ", "4"), ("ro.SECONDARY_SERVER_ADJ", "5"),
            ("ro.BACKUP_APP_ADJ", "6"), ("ro.HIDDEN_APP_MIN_ADJ", "7"), ("ro.EMPTY_APP_ADJ", "15"),
            ("ro.FOREGROUND_APP_MEM", "2048"), ("ro.VISIBLE_APP_MEM", "3072"), ("ro.PERCEPTIBLE_APP_MEM", "4096"),
            ("ro.HEAVY_WEIGHT_APP_MEM", "4096"), ("ro.SECONDARY_SERVER_MEM", "6144"), ("ro.BACKUP_APP_MEM", "6144"),
            ("ro.HOME_APP_MEM", "6144"), ("ro.HIDDEN_APP_MEM", "7168"), ("ro.EMPTY_APP_MEM", "8192"),
        ] {
            props.entry(k.into()).or_insert_with(|| v.into());
        }
    }
    if api <= 19 {
        props.insert("persist.sys.dalvik.vm.lib".into(), "libdvm.so".into());
    }
    if family == RomFamily::HtcSense {
        props.insert("persist.sys.shutdown.mode".into(), "normal".into());
    }
    if family == RomFamily::TouchWiz {
        for (k, v) in [
            ("ro.tvout.enable", "false"), ("ro.SecEDS.enable", "false"), ("ro.sf.lcd_density", "320"),
            ("windowsmgr.max_events_per_sec", "120"), ("persist.sys.scrollingcache", "3"),
            ("dalvik.vm.heapgrowthlimit", "96m"), ("dalvik.vm.heapsize", "256m"),
        ] {
            props.insert(k.into(), v.into());
        }
    }
}

pub fn profile_park_apks(family: RomFamily) -> &'static [&'static str] {
    match family {
        RomFamily::TouchWiz => &[
            "GmsCore.apk", "GoogleServicesFramework.apk", "GooglePartnerSetup.apk", "Velvet.apk",
            "S-Voice_Android_phone.apk", "SetupWizard.apk", "SecSetupWizard2013.apk",
            "FmmDM.apk", "FmmDS.apk", "com.qualcomm.location.apk", "AccuweatherPhone2013.apk",
            "SysScope.apk", "SecFactoryPhoneTest.apk", "SecExchange.apk",
            "KNOXAgent.apk", "KLMSAgent.apk", "ELMAgent.apk", "FixmoISA.apk", "MDMApp.apk",
            "EnterprisePermissions.apk", "EdmSimPinService.apk", "EdmVpnServices.apk", "SecurityProviderSEC.apk",
            "SyncmlDM.apk", "LocalFOTA.apk", "FotaClient.apk", "wssyncmlnps.apk", "SPPPushClient_Prod.apk",
            "SamsungApps.apk", "SSuggest_J_DeviceOnly.apk", "Samsungservice.apk", "SamsungLink18.apk",
            "SamsungContentsAgent.apk", "CloudAgent.apk", "ContextProvider_H.apk", "intelligenceservice_1.0_alpha1.apk",
            "GearManagerStub.apk", "GroupPlay_25.apk", "ChatON_MARKET.apk", "Flipboard.apk", "Dropbox.apk", "DropboxOOBE.apk",
            "AllshareControlShare.apk", "AllshareFileShare.apk", "AllshareFileShareClient.apk",
            "AllshareFileShareServer.apk", "AllshareMediaServer.apk", "AllshareMediaShare.apk",
            "sCloudBackupApp.apk", "sCloudBackupProvider.apk", "sCloudDataRelay.apk", "sCloudDataSync.apk",
            "sCloudQuotaApp.apk", "sCloudSyncCalendar.apk", "sCloudSyncContacts.apk", "sCloudSyncSBrowser.apk",
            "sCloudSyncSNote3.apk", "sCloudSyncSNote.apk",
            "AutomationTest_FB.apk", "DeviceTest.apk", "HwModuleTest.apk", "WlanTest.apk",
            "serviceModeApp_FB.apk", "ServiceModeApp_RIL.apk", "TcpdumpService.apk", "SilentLog.apk",
            "MobileTrackerEngineTwo.apk", "DSMForwarding.apk", "DSMLawmo.apk", "Nfc.apk", "Bluetooth.apk",
            "BluetoothTest.apk", "SmartcardService.apk", "SmartcardManager.apk", "PageBuddyNotiSvc2.apk",
            "SViewCoverService.apk", "SamsungTTS.apk", "GoogleTTS.apk", "Hangouts.apk", "Gmail2.apk",
            "Drive.apk", "Books.apk", "GMS_Maps.apk", "PlayGames.apk", "PlusOne.apk", "Magazines.apk",
            "Music2.apk", "Videos.apk", "Street.apk", "GoogleBackupTransport.apk", "GoogleLoginService.apk",
            "GoogleFeedback.apk", "ConfigUpdater.apk", "Phonesky.apk",
        ],
        RomFamily::HtcSense => &["SetupWizard.apk", "HTCSetupWizard.apk", "HtcLockScreen.apk", "Idlescreen_Base.apk", "IdleScreen_Stock.apk"],
        RomFamily::Xperia => &[
            "SetupWizard.apk", "SEMCSetupWizard.apk", "Initial-boot-setup.apk", "OneTimeInitializer.apk",
            "SemcAutoPowerOff.apk", "GoogleServicesFramework.apk", "GooglePartnerSetup.apk", "GmsCore.apk", "Velvet.apk",
        ],
        RomFamily::Miui => &["Provision.apk", "SetupWizard.apk"],
        RomFamily::Generic => &["SetupWizard.apk"],
    }
}
