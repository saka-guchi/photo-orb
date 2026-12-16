#pragma once

#include <cstddef>
#include <cstdint>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "ptp/liveview_parser.hpp"

namespace alphaview {

enum class OverlayMode : uint8_t {
    GHOST = 0,
    EDGE = 1,
};

struct OverlayConfig {
    bool enabled = false;
    OverlayMode mode = OverlayMode::GHOST;
    uint8_t opacity_idx = 1;     // 0=25%, 1=50%, 2=75%
    uint8_t edge_thresh_idx = 1; // 0=Low, 1=Mid, 2=High
    uint8_t edge_color_idx = 0;  // 0=Yellow, 1=Red, 2=Cyan, 3=White
};

class LiveViewDecoder {
public:
    static constexpr int OUT_DIM = 466;
    static constexpr size_t OUT_PIXELS = static_cast<size_t>(OUT_DIM) * OUT_DIM;
    static constexpr size_t OUT_BYTES = OUT_PIXELS * 2;

    LiveViewDecoder(void) = default;
    ~LiveViewDecoder(void);

    LiveViewDecoder(const LiveViewDecoder &) = delete;
    LiveViewDecoder &operator=(const LiveViewDecoder &) = delete;

    bool allocBuffers(void);
    void releaseBuffers(void);

    /**
     * Validate that a JPEG buffer is complete and decodable within PSRAM limits
     * (16 <= W,H <= 2048, outbuf <= 2 MB) without allocating pixel buffers.
     */
    static bool isDecodableJpeg(const uint8_t *jpeg_data, size_t jpeg_len);

    /**
     * Thread-safe helper: decode arbitrary WxH Baseline JPEG, 1:1 center-crop and
     * scale to 466x466 RGB565_LE into dst_rgb565, reusing the decoder's existing
     * PSRAM intermediate buffer (_dec_buf) under mutex so no extra ~1.4 MB PSRAM
     * allocation is needed while an overlay reference is loaded.
     */
    /**
     * Decode JPEG into _slots[0] (reusing both _dec_buf and _slots[0] so zero
     * extra 424 KB / 1.4 MB PSRAM buffers are needed while VIEW_GALLERY is open).
     */
    bool decodeGalleryIntoSlot0(const uint8_t *jpeg_data, size_t jpeg_len, const uint16_t **out_rgb565);

    bool decodeJpegToSquare466ReuseBuf(const uint8_t *jpeg_data, size_t jpeg_len, uint16_t *dst_rgb565);

    /**
     * Thread-safe standalone helper: decode arbitrary WxH Baseline JPEG,
     * 1:1 center-crop and scale to 466x466 RGB565_LE into dst_rgb565 (OUT_BYTES).
     */
    static bool decodeJpegToSquare466(const uint8_t *jpeg_data, size_t jpeg_len, uint16_t *dst_rgb565);

    /**
     * Load a reference JPEG into PSRAM (_ref_rgb565 + 8-bit Sobel _ref_edge).
     * Safe to call from UI thread while Core 1 is streaming.
     */
    bool setReferenceJpeg(const uint8_t *jpeg_data, size_t jpeg_len);
    bool setReferenceRgb565(const uint16_t *src_rgb565);
    void clearReference(void);
    bool hasReference(void) const;
    void setOverlayConfig(const OverlayConfig &cfg);

    /**
     * Decode arbitrary WxH Baseline JPEG in PSRAM, center-crop S = min(W, H),
     * scale to 466x466 RGB565_LE into inactive display slot, apply optional overlay,
     * and map FocalFrames.
     */
    bool decodeAndCropTo466(const uint8_t *jpeg_data, size_t jpeg_len,
                            const FocalFrame *frames, uint8_t frame_cnt,
                            bool apply_overlay,
                            const uint8_t **out_slot_ptr,
                            ScreenRect *out_rects, uint8_t *out_rect_cnt,
                            uint16_t *out_src_w, uint16_t *out_src_h);

private:
    bool ensureDecBuf(size_t needed_bytes);
    bool decodeJpegIntoDecBufLocked(const uint8_t *jpeg_data, size_t jpeg_len,
                                    int &dec_w, int &dec_h,
                                    uint16_t *orig_w = nullptr, uint16_t *orig_h = nullptr);
    void ensureRefMutex(void);

    uint8_t *_slots[2] = {nullptr, nullptr};
    uint8_t *_dec_buf = nullptr;
    size_t _dec_cap = 0;
    int _active_slot = 0;
    uint16_t _x_lut[OUT_DIM] = {};

    SemaphoreHandle_t _dec_mux = nullptr;
    SemaphoreHandle_t _ref_mux = nullptr;
    uint16_t *_ref_rgb565 = nullptr;
    uint8_t *_ref_edge = nullptr;
    bool _has_ref = false;
    OverlayConfig _ovl_cfg = {};
};

} // namespace alphaview
