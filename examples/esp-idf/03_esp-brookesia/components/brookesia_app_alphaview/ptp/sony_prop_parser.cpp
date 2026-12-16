#include "ptp/sony_prop_parser.hpp"

#include <cstdio>
#include <cstring>
#include "esp_log.h"

namespace alphaview {

namespace {

constexpr const char *TAG = "AvPropParse";

uint16_t readU16LE(const uint8_t *p)
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readU32LE(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

size_t scalarSize(uint16_t dt)
{
    switch (dt & 0x00FF) {
    case 0x01:
    case 0x02: return 1;
    case 0x03:
    case 0x04: return 2;
    case 0x05:
    case 0x06: return 4;
    case 0x07:
    case 0x08: return 8;
    case 0x09:
    case 0x0A: return 16;
    default: return 0;
    }
}

bool skipPtpValue(const uint8_t *buf, size_t len, size_t &pos, uint16_t dt)
{
    if (dt == 0xFFFF) {
        // PTP String: u8 num_chars + num_chars * u16 UTF-16LE
        if (pos + 1 > len) return false;
        const size_t n = buf[pos++];
        const size_t bytes = n * 2;
        if (bytes > len - pos) return false;
        pos += bytes;
        return true;
    }
    if ((dt & 0xF000) == 0x4000) {
        // PTP Array: u32 count + count * scalar
        const size_t esz = scalarSize(dt);
        if (esz == 0 || pos + 4 > len) return false;
        const uint32_t cnt = readU32LE(buf + pos);
        pos += 4;
        if (cnt > 4096 || static_cast<size_t>(cnt) * esz > len - pos) return false;
        pos += static_cast<size_t>(cnt) * esz;
        return true;
    }
    if ((dt & 0xF000) == 0x0000) {
        const size_t esz = scalarSize(dt);
        if (esz == 0 || esz > len - pos) return false;
        pos += esz;
        return true;
    }
    return false;
}

bool readScalarU32(const uint8_t *p, uint16_t dt, uint32_t &out)
{
    switch (dt) {
    case 0x0001:
    case 0x0002:
        out = p[0];
        return true;
    case 0x0003:
    case 0x0004:
        out = readU16LE(p);
        return true;
    case 0x0005:
    case 0x0006:
        out = readU32LE(p);
        return true;
    default:
        return false;
    }
}

void applyProp(uint16_t code, uint16_t dt, const uint8_t *cur_ptr, CameraOsdState &s)
{
    uint32_t val = 0;
    if (!readScalarU32(cur_ptr, dt, val)) {
        return;
    }

    switch (code) {
    case 0xD20D: // Shutter Speed
        s.has_shutter = true;
        s.shutter_raw = val;
        break;
    case 0x5007: // F-Number (x100)
        s.has_aperture = true;
        s.aperture_x100 = static_cast<uint16_t>(val);
        break;
    case 0xD21E: // ISO setting
        if (!s.has_iso || (val & 0x00FFFFFF) != 0x00FFFFFF) {
            s.has_iso = true;
            s.iso_raw = val;
        }
        break;
    case 0xD023: // ISO current live value (only overwrite when non-zero)
        if ((val & 0x00FFFFFFU) != 0) {
            s.has_iso = true;
            s.iso_raw = val;
        }
        break;
    case 0x5010: // Exposure Bias Compensation (INT16 x1000)
        s.has_ev = true;
        s.ev_x1000 = static_cast<int16_t>(val & 0xFFFF);
        break;
    case 0xD218: // Battery % (INT8, 0xFF = unknown)
        if ((val & 0xFF) <= 100) {
            s.has_battery_pct = true;
            s.battery_pct = static_cast<int8_t>(val & 0xFF);
        }
        break;
    case 0xD20E: // Battery level step
        s.has_battery_lvl = true;
        s.battery_lvl = static_cast<uint16_t>(val);
        break;
    case 0xD249: // Remaining shots
        s.has_remain_shots = true;
        s.remain_shots = val;
        break;
    case 0xD213: // AF status
        s.has_af_status = true;
        s.af_status = static_cast<uint8_t>(val & 0xFF);
        break;
    case 0x500A: // Focus mode
        s.has_focus_mode = true;
        s.focus_mode = static_cast<uint16_t>(val);
        break;
    case 0xD22C: // Focus area
        s.has_focus_area = true;
        s.focus_area = static_cast<uint16_t>(val);
        break;
    case 0x500E: // Exposure program mode
        s.has_exp_mode = true;
        s.exp_mode = static_cast<uint16_t>(val);
        break;
    case 0x5005: // White balance
        s.has_wb = true;
        s.wb = static_cast<uint16_t>(val);
        break;
    case 0x5013: // StillCaptureMode / DriveMode
        if (!s.has_drive_mode || s.drive_mode != val) {
            ESP_LOGI(TAG, "DriveMode (0x5013) = 0x%08X", static_cast<unsigned>(val));
        }
        s.has_drive_mode = true;
        s.drive_mode = val;
        break;
    case 0xD221: // Live View Status
        s.has_lv_status = true;
        s.lv_status = static_cast<uint8_t>(val & 0xFF);
        break;
    case 0xD215: // ObjectInMemory
        s.has_obj_in_mem = true;
        s.obj_in_mem = static_cast<uint16_t>(val);
        break;
    case 0xD26A: // Live View Image Quality
        s.has_lv_quality = true;
        s.lv_quality = static_cast<uint8_t>(val & 0xFF);
        break;
    case 0xD201: // D-Range Optimizer (DRO)
        s.has_dro = true;
        s.dro = static_cast<uint8_t>(val & 0xFF);
        break;
    default:
        break;
    }
}

} // namespace

bool parseSonyExtDeviceProps(const uint8_t *buf, size_t len, CameraOsdState &state)
{
    if (!buf || len < 8) {
        return false;
    }

    // Sony 0x9209 header: uint64_t property count (LE)
    const uint32_t count_lo = readU32LE(buf + 0);
    const uint32_t count_hi = readU32LE(buf + 4);
    if (count_hi != 0 || count_lo > 2048) {
        return false;
    }

    size_t pos = 8;
    for (uint32_t i = 0; i < count_lo; ++i) {
        if (pos + 6 > len) {
            return true; // Truncated tail; keep already parsed props
        }
        const uint16_t prop_code = readU16LE(buf + pos);
        const uint16_t data_type = readU16LE(buf + pos + 2);
        // buf[pos + 4] = GetSet, buf[pos + 5] = Sony IsEnable
        pos += 6;

        // FactoryDefaultValue
        if (!skipPtpValue(buf, len, pos, data_type)) {
            return true;
        }
        // CurrentValue
        const size_t cur_pos = pos;
        if (!skipPtpValue(buf, len, pos, data_type)) {
            return true;
        }
        applyProp(prop_code, data_type, buf + cur_pos, state);

        // FormFlag
        if (pos + 1 > len) {
            return true;
        }
        const uint8_t form_flag = buf[pos++];
        if (form_flag == 0x00) {
            continue;
        } else if (form_flag == 0x01) {
            // Range: min, max, step
            if (!skipPtpValue(buf, len, pos, data_type) ||
                !skipPtpValue(buf, len, pos, data_type) ||
                !skipPtpValue(buf, len, pos, data_type)) {
                return true;
            }
        } else if (form_flag == 0x02) {
            // Sony PTP 3 Enum: TWO consecutive (u16 count + count * value) lists
            // List 1 = Supported values, List 2 = Currently available values
            for (int list_idx = 0; list_idx < 2; ++list_idx) {
                if (pos + 2 > len) return true;
                const uint16_t ecnt = readU16LE(buf + pos);
                pos += 2;
                for (uint16_t j = 0; j < ecnt; ++j) {
                    if (!skipPtpValue(buf, len, pos, data_type)) {
                        return true;
                    }
                }
            }
        } else {
            // Unknown form flag; stop cleanly without corrupting state
            ESP_LOGW(TAG, "Unknown form_flag=0x%02X at prop %u/%u (code=0x%04X dt=0x%04X pos=%u/%u)",
                     form_flag, static_cast<unsigned>(i), static_cast<unsigned>(count_lo),
                     prop_code, data_type, static_cast<unsigned>(pos), static_cast<unsigned>(len));
            return true;
        }
    }
    static bool s_logged_ok = false;
    if (!s_logged_ok && count_lo > 10) {
        s_logged_ok = true;
        ESP_LOGI(TAG, "Parsed all %u props (%u/%u B): SS=%d F=%u ISO=%u Bat=%d%% Rem=%u LV=%u",
                 static_cast<unsigned>(count_lo), static_cast<unsigned>(pos), static_cast<unsigned>(len),
                 state.has_shutter ? 1 : 0, static_cast<unsigned>(state.aperture_x100),
                 static_cast<unsigned>(state.iso_raw & 0xFFFFFFU), static_cast<int>(state.battery_pct),
                 static_cast<unsigned>(state.remain_shots), static_cast<unsigned>(state.lv_status));
    }
    return true;
}

void formatShutter(const CameraOsdState &s, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    if (!s.has_shutter || s.shutter_raw == 0xFFFFFFFFU) {
        std::snprintf(out, out_len, "--");
        return;
    }
    if (s.shutter_raw == 0) {
        std::snprintf(out, out_len, "BULB");
        return;
    }
    const uint16_t num = static_cast<uint16_t>((s.shutter_raw >> 16) & 0xFFFFU);
    const uint16_t den = static_cast<uint16_t>(s.shutter_raw & 0xFFFFU);
    if (den == 0) {
        std::snprintf(out, out_len, "--");
    } else if (num == 1 && den > 1) {
        std::snprintf(out, out_len, "1/%u", static_cast<unsigned>(den));
    } else if (den == 1) {
        std::snprintf(out, out_len, "%u\"", static_cast<unsigned>(num));
    } else if (num >= den) {
        std::snprintf(out, out_len, "%.1f\"", static_cast<double>(num) / static_cast<double>(den));
    } else {
        std::snprintf(out, out_len, "%u/%u", static_cast<unsigned>(num), static_cast<unsigned>(den));
    }
}

void formatAperture(const CameraOsdState &s, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    if (!s.has_aperture || s.aperture_x100 == 0 || s.aperture_x100 == 0xFFFF) {
        std::snprintf(out, out_len, "F--");
        return;
    }
    const unsigned whole = s.aperture_x100 / 100U;
    const unsigned frac = (s.aperture_x100 % 100U) / 10U;
    if (frac == 0 && whole >= 10) {
        std::snprintf(out, out_len, "F%u", whole);
    } else {
        std::snprintf(out, out_len, "F%u.%u", whole, frac);
    }
}

void formatIso(const CameraOsdState &s, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    if (!s.has_iso) {
        std::snprintf(out, out_len, "ISO --");
        return;
    }
    const uint32_t v = s.iso_raw & 0x00FFFFFFU;
    if (v == 0x00FFFFFFU) {
        std::snprintf(out, out_len, "ISO AUTO");
    } else {
        std::snprintf(out, out_len, "ISO %u", static_cast<unsigned>(v));
    }
}

void formatEv(const CameraOsdState &s, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    if (!s.has_ev) {
        std::snprintf(out, out_len, "0.0");
        return;
    }
    const double ev = static_cast<double>(s.ev_x1000) / 1000.0;
    if (s.ev_x1000 > 0) {
        std::snprintf(out, out_len, "+%.1f", ev);
    } else {
        std::snprintf(out, out_len, "%.1f", ev);
    }
}

const char *formatFocusMode(const CameraOsdState &s)
{
    if (!s.has_focus_mode) return "AF";
    switch (s.focus_mode) {
    case 0x0001: return "MF";
    case 0x0002: return "AF-S";
    case 0x8004: return "AF-C";
    case 0x8005: return "AF-A";
    case 0x8006: return "DMF";
    default: return "AF";
    }
}

const char *formatExpMode(const CameraOsdState &s)
{
    if (!s.has_exp_mode) return "";
    switch (s.exp_mode) {
    case 0x0001: return "M";
    case 0x0002: return "P";
    case 0x0003: return "A";
    case 0x0004: return "S";
    case 0x8000: return "iA";
    case 0x8050: return "MR";
    default: return "";
    }
}

const char *formatWb(const CameraOsdState &s)
{
    if (!s.has_wb) return "--";
    switch (s.wb) {
    case 0x0002: return "AWB";
    case 0x0004: return "Daylight";
    case 0x0006: return "Tungsten";
    case 0x0007: return "Flash";
    case 0x8011: return "Shade";
    case 0x8010: return "Cloudy";
    case 0x8012: return "C.Temp";
    default: return "Custom";
    }
}

const char *formatFocusArea(const CameraOsdState &s)
{
    if (!s.has_focus_area) return "--";
    switch (s.focus_area) {
    case 0x0001: return "Wide";
    case 0x0002: return "Zone";
    case 0x0003: return "Center";
    case 0x0101: return "Spot S";
    case 0x0102: return "Spot M";
    case 0x0103: return "Spot L";
    case 0x0104: return "Exp Spot";
    case 0x0201: return "Trk Wide";
    case 0x0202: return "Trk Zone";
    case 0x0203: return "Trk Ctr";
    case 0x0204: return "Trk Spot";
    default: return "Multi";
    }
}

DriveModeDisplay getDriveModeDisplay(const CameraOsdState &s)
{
    if (!s.has_drive_mode) {
        return {DriveCategory::UNKNOWN, "--", false};
    }
    const uint32_t v = s.drive_mode;
    const uint32_t lo = v & 0xFFFFU;
    const uint32_t hi16 = (v >> 16) & 0xFFFFU;

    // Single shot (0x00000001)
    if (v == 0x00000001U) {
        return {DriveCategory::SINGLE, "", false};
    }
    // Continuous shooting (a9 III PTP 3: hi16 == 0x0001, plus legacy PTP 2)
    if (v == 0x00018010U || v == 0x8010U) {
        return {DriveCategory::CONT, "Hi+", true};
    }
    if (v == 0x00010002U || v == 0x0002U) {
        return {DriveCategory::CONT, "Hi", true};
    }
    if (v == 0x00018015U || v == 0x8015U) {
        return {DriveCategory::CONT, "Mid", false};
    }
    if (v == 0x00018012U || v == 0x8012U) {
        return {DriveCategory::CONT, "Lo", false};
    }
    if (hi16 == 0x0001U || (hi16 == 0x0000U && lo >= 0x8010U && lo <= 0x801FU)) {
        return {DriveCategory::CONT, "", true};
    }
    // Self-timer (a9 III PTP 3: hi16 == 0x0003, plus legacy PTP 2)
    if (hi16 == 0x0003U || (hi16 == 0x0000U && lo >= 0x8001U && lo <= 0x800FU)) {
        if (lo == 0x8005U || lo == 0x8009U) return {DriveCategory::TIMER, "2", false};
        if (lo == 0x8003U || lo == 0x8008U) return {DriveCategory::TIMER, "5", false};
        if (lo == 0x8004U || lo == 0x8007U) return {DriveCategory::TIMER, "10", false};
        return {DriveCategory::TIMER, "", false};
    }
    // Bracket (a9 III PTP 3: 0x0004=Cont BRK, 0x0005=Single BRK, 0x0006=WB/Focus BRK, 0x0007=DRO BRK)
    if (hi16 == 0x0004U) {
        return {DriveCategory::BRACKET, "C", false};
    }
    if (hi16 == 0x0005U) {
        return {DriveCategory::BRACKET, "S", false};
    }
    if (hi16 == 0x0006U) {
        return {DriveCategory::BRACKET, "BRK", false};
    }
    if (hi16 == 0x0007U) {
        return {DriveCategory::BRACKET, "DRO", false};
    }
    const uint32_t hi8 = lo & 0xFF00U;
    if (hi8 == 0x8300U || hi8 == 0x8400U || hi8 == 0x8500U || hi8 == 0x8600U) {
        return {DriveCategory::BRACKET, "BRK", false};
    }
    return {DriveCategory::UNKNOWN, "--", false};
}

const char *formatDriveModeShort(const CameraOsdState &s)
{
    const DriveModeDisplay d = getDriveModeDisplay(s);
    switch (d.cat) {
    case DriveCategory::SINGLE:  return "S";
    case DriveCategory::CONT:    return (d.suffix[0] != '\0') ? d.suffix : "CONT";
    case DriveCategory::TIMER:   return (d.suffix[0] != '\0') ? d.suffix : "TMR";
    case DriveCategory::BRACKET: return "BRK";
    default:                     return "--";
    }
}

const char *formatWbShort(const CameraOsdState &s)
{
    if (!s.has_wb) return "--";
    switch (s.wb) {
    case 0x0002: return "AWB";
    case 0x0004: return "DAY";
    case 0x0006: return "TUNG";
    case 0x0007: return "FLSH";
    case 0x8011: return "SHD";
    case 0x8010: return "CLD";
    case 0x8012: return "C.TMP";
    default: return "CST";
    }
}

const char *formatFocusAreaShort(const CameraOsdState &s)
{
    if (!s.has_focus_area) return "--";
    switch (s.focus_area) {
    case 0x0001: return "WIDE";
    case 0x0002: return "ZONE";
    case 0x0003: return "CTR";
    case 0x0101: return "SPT-S";
    case 0x0102: return "SPT-M";
    case 0x0103: return "SPT-L";
    case 0x0104: return "EX-SP";
    case 0x0201:
    case 0x0202:
    case 0x0203:
    case 0x0204: return "TRK";
    default: return "MULTI";
    }
}

void formatDroShort(const CameraOsdState &s, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    if (!s.has_dro) {
        std::snprintf(out, out_len, "DRO --");
        return;
    }
    switch (s.dro) {
    case 0x00:
    case 0x01: std::snprintf(out, out_len, "DRO OFF"); break;
    case 0x1F: std::snprintf(out, out_len, "DRO AUTO"); break;
    case 0x11: std::snprintf(out, out_len, "DRO Lv1"); break;
    case 0x12: std::snprintf(out, out_len, "DRO Lv2"); break;
    case 0x13: std::snprintf(out, out_len, "DRO Lv3"); break;
    case 0x14: std::snprintf(out, out_len, "DRO Lv4"); break;
    case 0x15: std::snprintf(out, out_len, "DRO Lv5"); break;
    case 0x20: std::snprintf(out, out_len, "HDR AUTO"); break;
    case 0x21: std::snprintf(out, out_len, "HDR 1EV"); break;
    case 0x22: std::snprintf(out, out_len, "HDR 2EV"); break;
    case 0x23: std::snprintf(out, out_len, "HDR 3EV"); break;
    case 0x24: std::snprintf(out, out_len, "HDR 4EV"); break;
    case 0x25: std::snprintf(out, out_len, "HDR 5EV"); break;
    case 0x26: std::snprintf(out, out_len, "HDR 6EV"); break;
    default:   std::snprintf(out, out_len, "DRO 0x%02X", static_cast<unsigned>(s.dro)); break;
    }
}

} // namespace alphaview
