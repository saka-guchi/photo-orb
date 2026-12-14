#pragma once

#include <cstddef>
#include <cstdint>
#include "ptp/liveview_parser.hpp"

namespace alphaview {

class LiveViewDecoder {
public:
    static constexpr int OUT_DIM = 466;
    static constexpr size_t OUT_BYTES = static_cast<size_t>(OUT_DIM) * OUT_DIM * 2;

    LiveViewDecoder(void) = default;
    ~LiveViewDecoder(void);

    LiveViewDecoder(const LiveViewDecoder &) = delete;
    LiveViewDecoder &operator=(const LiveViewDecoder &) = delete;

    bool allocBuffers(void);
    void releaseBuffers(void);

    /**
     * Decode arbitrary WxH Baseline JPEG in PSRAM, center-crop S = min(W, H),
     * scale to 466x466 RGB565_LE into inactive display slot, and map FocalFrames.
     */
    bool decodeAndCropTo466(const uint8_t *jpeg_data, size_t jpeg_len,
                            const FocalFrame *frames, uint8_t frame_cnt,
                            const uint8_t **out_slot_ptr,
                            ScreenRect *out_rects, uint8_t *out_rect_cnt,
                            uint16_t *out_src_w, uint16_t *out_src_h);

private:
    bool ensureDecBuf(size_t needed_bytes);

    uint8_t *_slots[2] = {nullptr, nullptr};
    uint8_t *_dec_buf = nullptr;
    size_t _dec_cap = 0;
    int _active_slot = 0;
    uint16_t _x_lut[OUT_DIM] = {};
};

} // namespace alphaview
