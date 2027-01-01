//! Virtual SIM card status, EF records (`SIM_IO`), signal strength, and operator responses.

use super::ril_pdu::{put_i32, put_str};

pub const CARRIER_NAME: &str = "WayClassic";
pub const MCC_MNC: &str = "25001";
pub const IMSI: &str = "250010000000001";
pub const IMEI: &str = "358240051111110";

pub fn write_sim_status(out: &mut Vec<u8>, legacy: bool) {
    put_i32(out, 1); // CARDSTATE_PRESENT
    put_i32(out, 0); // PINSTATE_UNKNOWN
    put_i32(out, 0); // gsm_umts_subscription_app_index = 0
    put_i32(out, -1); // cdma_subscription_app_index = -1
    if !legacy { put_i32(out, -1); } // IMS index was added after Gingerbread
    put_i32(out, 1); // num_applications = 1
    put_i32(out, 2); // APPTYPE_USIM
    put_i32(out, 5); // APPSTATE_READY
    put_i32(out, 0); // PERSOSUBSTATE_UNKNOWN
    put_str(out, Some("A0000000871002")); // aid
    put_str(out, Some("WayClassic USIM")); // app_label
    put_i32(out, 0); // pin1_replaced
    put_i32(out, 3); // pin1 = DISABLED
    put_i32(out, 3); // pin2 = DISABLED
}

pub fn write_signal_strength(out: &mut Vec<u8>) {
    // GSM(2), CDMA(2), EVDO(3), LTE(5) — Android 4.4 RIL_SignalStrength_v6 (12 ints)
    for v in [28, 0, -1, -1, -1, -1, -1, 99, 0x7FFF_FFFF, 0x7FFF_FFFF, 0x7FFF_FFFF, 0x7FFF_FFFF] {
        put_i32(out, v);
    }
}

pub fn write_operator(out: &mut Vec<u8>) {
    put_i32(out, 3);
    put_str(out, Some(CARRIER_NAME));
    put_str(out, Some(CARRIER_NAME));
    put_str(out, Some(MCC_MNC));
}

pub fn write_voice_reg(out: &mut Vec<u8>) {
    let f = ["1", "0001", "00000001", "11", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0"];
    put_i32(out, f.len() as i32);
    for s in f { put_str(out, Some(s)); }
}

pub fn write_data_reg(out: &mut Vec<u8>) {
    let f = ["1", "0001", "00000001", "11", "0", "1"];
    put_i32(out, f.len() as i32);
    for s in f { put_str(out, Some(s)); }
}

pub fn write_sim_io(out: &mut Vec<u8>, cmd: i32, file_id: i32) {
    put_i32(out, 0x90); // sw1 = OK
    put_i32(out, 0x00); // sw2 = OK
    if cmd == 0xC0 { // GET_RESPONSE (FCP/size header)
        let sz = match file_id { 0x2FE2 => 10, 0x6F46 => 17, 0x6FAD => 4, _ => 16 };
        put_str(out, Some(&format!("000000{sz:02X}0000040000000000000000")));
        return;
    }
    let hex = match file_id {
        0x2FE2 => "987001000000001337F1".to_string(), // EF_ICCID
        0x6FAD => "00000002".to_string(),             // EF_AD (MNC len = 2)
        0x6F46 => {                                   // EF_SPN: display cond + "WayClassic" + FF pad
            let mut v = vec![0x01u8];
            v.extend_from_slice(CARRIER_NAME.as_bytes());
            v.resize(17, 0xFF);
            v.iter().map(|b| format!("{b:02X}")).collect()
        }
        0x6F40 => "FFFFFFFFFFFFFFFFFFFFFFFFFFFF07919799001033F7FFFF".to_string(), // EF_MSISDN +79990001337
        _ => "FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF".to_string(),
    };
    put_str(out, Some(&hex));
}
