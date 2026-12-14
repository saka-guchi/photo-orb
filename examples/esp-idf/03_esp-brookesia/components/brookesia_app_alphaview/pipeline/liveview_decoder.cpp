#include "pipeline/liveview_decoder.hpp"

#include <cstring>
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"

namespace alphaview {

namespace {

constexpr const char *TAG = "AvDecoder";
constexpr size_t MAX_DEC_BUF_BYTES = 2 * 1024 * 1024; // 2 MB cap in PSRAM

} // namespace

LiveViewDecoder::~LiveViewDecoder(void)
{
    releaseBuffers();
}

bool LiveViewDecoder::allocBuffers(void)
{
    for (int i = 0; i < 2; ++i) {
        if (!_slots[i]) {
            _slots[i] = static_cast<uint8_t *>(
                heap_caps_aligned_alloc(16, OUT_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
            );
            if (!_slots[i]) {
                ESP_LOGE(TAG, "Failed to alloc PSRAM display slot %d", i);
                releaseBuffers();
                return false;
            }
            std::memset(_slots[i], 0, OUT_BYTES);
        }
    }
    return true;
}

void LiveViewDecoder::releaseBuffers(void)
{
    for (int i = 0; i < 2; ++i) {
        if (_slots[i]) {
            heap_caps_free(_slots[i]);
            _slots[i] = nullptr;
        }
    }
    if (_dec_buf) {
        heap_caps_free(_dec_buf);
        _dec_buf = nullptr;
        _dec_cap = 0;
    }
    _active_slot = 0;
}

bool LiveViewDecoder::ensureDecBuf(size_t needed_bytes)
{
    if (needed_bytes == 0 || needed_bytes > MAX_DEC_BUF_BYTES) {
        return false;
    }
    if (_dec_buf && _dec_cap >= needed_bytes) {
        return true;
    }
    if (_dec_buf) {
        heap_caps_free(_dec_buf);
        _dec_buf = nullptr;
        _dec_cap = 0;
    }
    // Round up to 16-byte multiple
    const size_t alloc_sz = (needed_bytes + 15U) & ~static_cast<size_t>(15U);
    _dec_buf = static_cast<uint8_t *>(
        heap_caps_aligned_alloc(16, alloc_sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (!_dec_buf) {
        ESP_LOGE(TAG, "Failed to alloc PSRAM decode buf (%u B)", static_cast<unsigned>(alloc_sz));
        return false;
    }
    _dec_cap = alloc_sz;
    return true;
}

bool LiveViewDecoder::decodeAndCropTo466(const uint8_t *jpeg_data, size_t jpeg_len,
                                         const FocalFrame *frames, uint8_t frame_cnt,
                                         const uint8_t **out_slot_ptr,
                                         ScreenRect *out_rects, uint8_t *out_rect_cnt,
                                         uint16_t *out_src_w, uint16_t *out_src_h)
{
    if (!jpeg_data || jpeg_len < 16 || !allocBuffers()) {
        return false;
    }

    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    cfg.scale = {.width = 0, .height = 0};
    cfg.clipper = {.width = 0, .height = 0};
    cfg.rotate = JPEG_ROTATE_0D;
    cfg.block_enable = false;

    jpeg_dec_handle_t dec = nullptr;
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK || !dec) {
        return false;
    }

    jpeg_dec_io_t io = {};
    io.inbuf = const_cast<uint8_t *>(jpeg_data);
    io.inbuf_len = static_cast<int>(jpeg_len);

    jpeg_dec_header_info_t hdr = {};
    if (jpeg_dec_parse_header(dec, &io, &hdr) != JPEG_ERR_OK ||
        hdr.width < 16 || hdr.height < 16 || hdr.width > 2048 || hdr.height > 2048) {
        jpeg_dec_close(dec);
        return false;
    }

    int out_len = 0;
    if (jpeg_dec_get_outbuf_len(dec, &out_len) != JPEG_ERR_OK || out_len <= 0 ||
        !ensureDecBuf(static_cast<size_t>(out_len))) {
        jpeg_dec_close(dec);
        return false;
    }

    io.outbuf = _dec_buf;
    if (jpeg_dec_process(dec, &io) != JPEG_ERR_OK) {
        jpeg_dec_close(dec);
        return false;
    }
    jpeg_dec_close(dec);

    const int src_w = hdr.width;
    const int src_h = hdr.height;
    const int side = (src_w < src_h) ? src_w : src_h;
    const int crop_x = (src_w - side) / 2;
    const int crop_y = (src_h - side) / 2;

    // Precompute X source column LUT in member buffer (avoid large stack array)
    const uint32_t step_fp = (static_cast<uint32_t>(side) << 16) / OUT_DIM;
    for (int x = 0; x < OUT_DIM; ++x) {
        int sx = crop_x + static_cast<int>((static_cast<uint32_t>(x) * step_fp) >> 16);
        if (sx >= src_w) sx = src_w - 1;
        _x_lut[x] = static_cast<uint16_t>(sx);
    }

    const int next_slot = 1 - _active_slot;
    const uint16_t *src_px = reinterpret_cast<const uint16_t *>(_dec_buf);
    uint16_t *dst_px = reinterpret_cast<uint16_t *>(_slots[next_slot]);

    for (int y = 0; y < OUT_DIM; ++y) {
        int sy = crop_y + static_cast<int>((static_cast<uint32_t>(y) * step_fp) >> 16);
        if (sy >= src_h) sy = src_h - 1;
        const uint16_t *src_row = src_px + static_cast<size_t>(sy) * src_w;
        uint16_t *dst_row = dst_px + static_cast<size_t>(y) * OUT_DIM;
        for (int x = 0; x < OUT_DIM; ++x) {
            dst_row[x] = src_row[_x_lut[x]];
        }
    }

    _active_slot = next_slot;
    if (out_slot_ptr) *out_slot_ptr = _slots[_active_slot];
    if (out_src_w) *out_src_w = static_cast<uint16_t>(src_w);
    if (out_src_h) *out_src_h = static_cast<uint16_t>(src_h);

    if (out_rects && out_rect_cnt) {
        uint8_t n = 0;
        const uint8_t lim = (frame_cnt < MAX_FOCAL_FRAMES) ? frame_cnt : MAX_FOCAL_FRAMES;
        for (uint8_t i = 0; i < lim; ++i) {
            ScreenRect r = {};
            if (mapFrameToSquare466(frames[i], src_w, src_h, r)) {
                out_rects[n++] = r;
            }
        }
        *out_rect_cnt = n;
    }

    return true;
}

} // namespace alphaview
