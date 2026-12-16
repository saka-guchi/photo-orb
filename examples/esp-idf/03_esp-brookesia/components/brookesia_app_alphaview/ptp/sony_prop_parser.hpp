#pragma once

#include <cstddef>
#include <cstdint>

namespace alphaview {

struct CameraOsdState {
    bool has_shutter;
    uint32_t shutter_raw;     // 0xD20D: 0=BULB, 0xFFFFFFFF=hidden, hi16=num / lo16=den

    bool has_aperture;
    uint16_t aperture_x100;   // 0x5007: F2.8 -> 280

    bool has_iso;
    uint32_t iso_raw;         // 0xD21E / 0xD023: 0x00FFFFFF=AUTO, +0x10000000=ext

    bool has_ev;
    int16_t ev_x1000;         // 0x5010: -5000 -> -5.0EV

    bool has_battery_pct;
    int8_t battery_pct;       // 0xD218: 0..100, -1/0xFF=unknown

    bool has_battery_lvl;
    uint16_t battery_lvl;     // 0xD20E

    bool has_remain_shots;
    uint32_t remain_shots;    // 0xD249

    bool has_af_status;
    uint8_t af_status;        // 0xD213

    bool has_focus_mode;
    uint16_t focus_mode;      // 0x500A

    bool has_focus_area;
    uint16_t focus_area;      // 0xD22C

    bool has_exp_mode;
    uint16_t exp_mode;        // 0x500E

    bool has_wb;
    uint16_t wb;              // 0x5005

    bool has_drive_mode;
    uint32_t drive_mode;      // 0x5013: StillCaptureMode / DriveMode

    bool has_lv_status;
    uint8_t lv_status;        // 0xD221 (1 = Enabled)

    bool has_obj_in_mem;
    uint16_t obj_in_mem;      // 0xD215 (> 0x8000 = image ready)

    bool has_lv_quality;
    uint8_t lv_quality;       // 0xD26A

    bool has_dro;
    uint8_t dro;              // 0xD201: D-Range Optimizer (0x01=Off, 0x1F=Auto, 0x11..0x15=Lv1..5)
};

/**
 * Parse Sony SDIO_GetAllExtDevicePropInfo (0x9209) binary dataset.
 * Updates only properties present in the payload (safe for diff updates).
 * Returns true if header was valid and at least 0..N entries parsed cleanly.
 */
bool parseSonyExtDeviceProps(const uint8_t *buf, size_t len, CameraOsdState &state);

void formatShutter(const CameraOsdState &s, char *out, size_t out_len);
void formatAperture(const CameraOsdState &s, char *out, size_t out_len);
void formatIso(const CameraOsdState &s, char *out, size_t out_len);
void formatEv(const CameraOsdState &s, char *out, size_t out_len);
const char *formatFocusMode(const CameraOsdState &s);
const char *formatExpMode(const CameraOsdState &s);
const char *formatWb(const CameraOsdState &s);
const char *formatFocusArea(const CameraOsdState &s);
enum class DriveCategory : uint8_t {
    UNKNOWN = 0,
    SINGLE,
    CONT,
    TIMER,
    BRACKET,
};

struct DriveModeDisplay {
    DriveCategory cat;
    const char *suffix;
    bool highlight;
};

const char *formatDriveModeShort(const CameraOsdState &s);
DriveModeDisplay getDriveModeDisplay(const CameraOsdState &s);
const char *formatWbShort(const CameraOsdState &s);
const char *formatFocusAreaShort(const CameraOsdState &s);
void formatDroShort(const CameraOsdState &s, char *out, size_t out_len);

} // namespace alphaview
