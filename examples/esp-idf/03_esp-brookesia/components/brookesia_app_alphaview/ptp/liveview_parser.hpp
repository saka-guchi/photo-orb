#pragma once

#include <cstddef>
#include <cstdint>

namespace alphaview {

constexpr size_t MAX_FOCAL_FRAMES = 16;

enum class FrameKind : uint8_t {
    FOCUS = 0,
    FACE = 1,
    TRACKING = 2,
};

enum class FrameState : uint8_t {
    NORMAL = 0,
    FOCUSED = 1,
    SELECTED = 2,
    TARGET = 3,
};

struct FocalFrame {
    FrameKind kind;
    FrameState state;
    uint32_t x_num;
    uint32_t y_num;
    uint32_t w_num;
    uint32_t h_num;
    uint32_t x_den;
    uint32_t y_den;
    bool center_origin;
};

struct LiveViewFrameView {
    const uint8_t *jpeg_ptr;
    size_t jpeg_len;
    FocalFrame frames[MAX_FOCAL_FRAMES];
    uint8_t frame_count;
};

struct ScreenRect {
    int16_t x;
    int16_t y;
    int16_t w;
    int16_t h;
    FrameKind kind;
    FrameState state;
    bool visible;
};

/**
 * Parse Sony LiveView Dataset returned by GetObject(0xFFFFC002).
 * Extracts JPEG pointer/length and up to MAX_FOCAL_FRAMES FocalFrame entries.
 * Never reads out of bounds; returns false only if no valid JPEG SOI is found.
 */
bool parseLiveViewDataset(const uint8_t *buf, size_t len, LiveViewFrameView &out);

/**
 * Map a FocalFrame from full-frame (src_w x src_h) coordinates into the
 * 1:1 center-cropped 466x466 circular display coordinate space.
 * Returns true if the resulting clipped box is visible (>= 4x4 px inside [0, 466]).
 */
bool mapFrameToSquare466(const FocalFrame &f, int src_w, int src_h, ScreenRect &out);

} // namespace alphaview
