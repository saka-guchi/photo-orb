#include "ptp/liveview_parser.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "esp_log.h"

namespace alphaview {

namespace {

constexpr const char *TAG = "AvLvParse";
constexpr float SCREEN_DIM = 466.0f;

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

FrameState mapFocusState(uint16_t st)
{
    // Sony FocusFrame State: 0x0002 = Focused, 0x0003 = Selected/Moving
    if (st == 0x0002) {
        return FrameState::FOCUSED;
    }
    if (st == 0x0003) {
        return FrameState::SELECTED;
    }
    return FrameState::NORMAL;
}

FrameState mapFaceState(uint16_t type, uint16_t state, uint8_t selection)
{
    // State: 0x0002 = Focused; Type: 0x0002 = AF_TargetFace; Selection: 1 = Selected
    if (state == 0x0002) {
        return FrameState::FOCUSED;
    }
    if (type == 0x0002 || selection != 0) {
        return FrameState::TARGET;
    }
    return FrameState::NORMAL;
}

FrameState mapTrackingState(uint16_t state)
{
    if (state == 0x0002) {
        return FrameState::FOCUSED;
    }
    return FrameState::SELECTED;
}

void parseFocalFrameInfo(const uint8_t *ff, size_t ff_len, LiveViewFrameView &out)
{
    if (!ff || ff_len < 12) {
        return;
    }

    static bool s_logged_once = false;
    if (!s_logged_once) {
        s_logged_once = true;
        const size_t dump = (ff_len < 48) ? ff_len : 48;
        char hex[48 * 3 + 1] = {};
        for (size_t i = 0; i < dump; ++i) {
            std::snprintf(hex + i * 3, 4, "%02X ", ff[i]);
        }
        ESP_LOGI(TAG, "FocalFrameInfo len=%u hex[0..%u]: %s",
                 static_cast<unsigned>(ff_len), static_cast<unsigned>(dump), hex);
    }

    size_t pos = 0;
    const uint16_t ver = readU16LE(ff + pos);
    pos += 2;
    (void)ver;

    // 1) FocusFrame block: u16 count, u32 x_den, u32 y_den, count * (u16 type, u16 state, u8 prio, u32 x, u32 y, u32 h, u32 w)
    if (pos + 10 > ff_len) {
        return;
    }
    const uint16_t focus_cnt = readU16LE(ff + pos);
    pos += 2;
    const uint32_t focus_x_den = readU32LE(ff + pos);
    pos += 4;
    const uint32_t focus_y_den = readU32LE(ff + pos);
    pos += 4;

    constexpr size_t FOCUS_ENTRY_SZ = 21;
    if (focus_cnt > 128 || pos + static_cast<size_t>(focus_cnt) * FOCUS_ENTRY_SZ > ff_len) {
        return;
    }
    for (uint16_t i = 0; i < focus_cnt; ++i) {
        const uint8_t *e = ff + pos;
        pos += FOCUS_ENTRY_SZ;
        if (out.frame_count >= MAX_FOCAL_FRAMES || focus_x_den == 0 || focus_y_den == 0) {
            continue;
        }
        const uint16_t state = readU16LE(e + 2);
        const uint32_t x_num = readU32LE(e + 5);
        const uint32_t y_num = readU32LE(e + 9);
        const uint32_t h_num = readU32LE(e + 13);
        const uint32_t w_num = readU32LE(e + 17);
        if (w_num == 0 || h_num == 0) {
            continue;
        }
        FocalFrame &dst = out.frames[out.frame_count++];
        dst = {
            .kind = FrameKind::FOCUS,
            .state = mapFocusState(state),
            .x_num = x_num,
            .y_num = y_num,
            .w_num = w_num,
            .h_num = h_num,
            .x_den = focus_x_den,
            .y_den = focus_y_den,
            .center_origin = true,
        };
    }

    // 2) FaceFrame block: u16 count, u32 x_den, u32 y_den, count * (u16 type, u16 state, u8 sel, u8 prio, u32 x, u32 y, u32 h, u32 w)
    if (pos + 10 > ff_len) {
        return;
    }
    const uint16_t face_cnt = readU16LE(ff + pos);
    pos += 2;
    const uint32_t face_x_den = readU32LE(ff + pos);
    pos += 4;
    const uint32_t face_y_den = readU32LE(ff + pos);
    pos += 4;

    constexpr size_t FACE_ENTRY_SZ = 22;
    if (face_cnt > 128 || pos + static_cast<size_t>(face_cnt) * FACE_ENTRY_SZ > ff_len) {
        return;
    }
    for (uint16_t i = 0; i < face_cnt; ++i) {
        const uint8_t *e = ff + pos;
        pos += FACE_ENTRY_SZ;
        if (out.frame_count >= MAX_FOCAL_FRAMES || face_x_den == 0 || face_y_den == 0) {
            continue;
        }
        const uint16_t type = readU16LE(e + 0);
        const uint16_t state = readU16LE(e + 2);
        const uint8_t sel = e[4];
        const uint32_t x_num = readU32LE(e + 6);
        const uint32_t y_num = readU32LE(e + 10);
        const uint32_t h_num = readU32LE(e + 14);
        const uint32_t w_num = readU32LE(e + 18);
        if (w_num == 0 || h_num == 0) {
            continue;
        }
        FocalFrame &dst = out.frames[out.frame_count++];
        dst = {
            .kind = FrameKind::FACE,
            .state = mapFaceState(type, state, sel),
            .x_num = x_num,
            .y_num = y_num,
            .w_num = w_num,
            .h_num = h_num,
            .x_den = face_x_den,
            .y_den = face_y_den,
            .center_origin = true,
        };
    }

    // 3) TrackingFrame block: u16 count, u32 x_den, u32 y_den, count * (u16 type, u16 state, u8 prio, u32 x, u32 y, u32 h, u32 w)
    if (pos + 10 > ff_len) {
        return;
    }
    const uint16_t trk_cnt = readU16LE(ff + pos);
    pos += 2;
    const uint32_t trk_x_den = readU32LE(ff + pos);
    pos += 4;
    const uint32_t trk_y_den = readU32LE(ff + pos);
    pos += 4;

    constexpr size_t TRK_ENTRY_SZ = 21;
    if (trk_cnt > 64 || pos + static_cast<size_t>(trk_cnt) * TRK_ENTRY_SZ > ff_len) {
        return;
    }
    for (uint16_t i = 0; i < trk_cnt; ++i) {
        const uint8_t *e = ff + pos;
        pos += TRK_ENTRY_SZ;
        if (out.frame_count >= MAX_FOCAL_FRAMES || trk_x_den == 0 || trk_y_den == 0) {
            continue;
        }
        const uint16_t state = readU16LE(e + 2);
        const uint32_t x_num = readU32LE(e + 5);
        const uint32_t y_num = readU32LE(e + 9);
        const uint32_t h_num = readU32LE(e + 13);
        const uint32_t w_num = readU32LE(e + 17);
        if (w_num == 0 || h_num == 0) {
            continue;
        }
        FocalFrame &dst = out.frames[out.frame_count++];
        dst = {
            .kind = FrameKind::TRACKING,
            .state = mapTrackingState(state),
            .x_num = x_num,
            .y_num = y_num,
            .w_num = w_num,
            .h_num = h_num,
            .x_den = trk_x_den,
            .y_den = trk_y_den,
            .center_origin = true,
        };
    }
}

} // namespace

bool parseLiveViewDataset(const uint8_t *buf, size_t len, LiveViewFrameView &out)
{
    std::memset(&out, 0, sizeof(out));
    if (!buf || len < 8) {
        return false;
    }

    // Fallback: raw JPEG stream without Sony header
    if (buf[0] == 0xFF && buf[1] == 0xD8) {
        out.jpeg_ptr = buf;
        out.jpeg_len = len;
        return true;
    }

    const uint32_t lv_offset = readU32LE(buf + 0);
    const uint32_t lv_size = readU32LE(buf + 4);
    if (lv_offset < 8 || lv_size < 4 || static_cast<size_t>(lv_offset) > len ||
        static_cast<size_t>(lv_size) > len - static_cast<size_t>(lv_offset)) {
        return false;
    }

    const uint8_t *jpg = buf + lv_offset;
    if (jpg[0] != 0xFF || jpg[1] != 0xD8) {
        return false;
    }
    out.jpeg_ptr = jpg;
    out.jpeg_len = lv_size;

    if (lv_offset >= 16) {
        const uint32_t ff_offset = readU32LE(buf + 8);
        const uint32_t ff_size = readU32LE(buf + 12);
        if (ff_offset >= 16 && ff_size >= 12 &&
            static_cast<size_t>(ff_offset) <= len &&
            static_cast<size_t>(ff_size) <= len - static_cast<size_t>(ff_offset)) {
            parseFocalFrameInfo(buf + ff_offset, ff_size, out);
        }
    }

    return true;
}

bool mapFrameToSquare466(const FocalFrame &f, int src_w, int src_h, ScreenRect &out)
{
    out = {0, 0, 0, 0, f.kind, f.state, false};
    if (src_w <= 0 || src_h <= 0 || f.x_den == 0 || f.y_den == 0 || f.w_num == 0 || f.h_num == 0) {
        return false;
    }

    const float nx = static_cast<float>(f.x_num) / static_cast<float>(f.x_den);
    const float ny = static_cast<float>(f.y_num) / static_cast<float>(f.y_den);
    const float nw = static_cast<float>(f.w_num) / static_cast<float>(f.x_den);
    const float nh = static_cast<float>(f.h_num) / static_cast<float>(f.y_den);

    const float fw = static_cast<float>(src_w);
    const float fh = static_cast<float>(src_h);
    const float side = (fw < fh) ? fw : fh;
    const float crop_x = (fw - side) * 0.5f;
    const float crop_y = (fh - side) * 0.5f;
    const float scale = SCREEN_DIM / side;

    float px = nx * fw;
    float py = ny * fh;
    const float pw = nw * fw;
    const float ph = nh * fh;
    if (f.center_origin) {
        px -= pw * 0.5f;
        py -= ph * 0.5f;
    }

    float x0 = (px - crop_x) * scale;
    float y0 = (py - crop_y) * scale;
    float x1 = x0 + pw * scale;
    float y1 = y0 + ph * scale;

    if (x1 <= 0.0f || y1 <= 0.0f || x0 >= SCREEN_DIM || y0 >= SCREEN_DIM) {
        return false;
    }

    x0 = std::max(0.0f, std::min(SCREEN_DIM, x0));
    y0 = std::max(0.0f, std::min(SCREEN_DIM, y0));
    x1 = std::max(0.0f, std::min(SCREEN_DIM, x1));
    y1 = std::max(0.0f, std::min(SCREEN_DIM, y1));

    const int16_t rw = static_cast<int16_t>(std::lround(x1 - x0));
    const int16_t rh = static_cast<int16_t>(std::lround(y1 - y0));
    if (rw < 4 || rh < 4) {
        return false;
    }

    out.x = static_cast<int16_t>(std::lround(x0));
    out.y = static_cast<int16_t>(std::lround(y0));
    out.w = rw;
    out.h = rh;
    out.visible = true;
    return true;
}

} // namespace alphaview
