#include "pipeline/liveview_decoder.hpp"

#include <cstdlib>
#include <cstring>
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"

namespace alphaview {

namespace {

constexpr const char *TAG = "AvDecoder";
constexpr size_t MAX_DEC_BUF_BYTES = 2 * 1024 * 1024; // 2 MB cap in PSRAM

constexpr uint8_t EDGE_THRESH_LUT[3] = {32, 64, 104}; // Low / Mid / High
constexpr uint16_t EDGE_COLOR_LUT[4] = {
    0xFE62, // Yellow (#FACC15)
    0xEA28, // Red    (#EF4444)
    0x3DFF, // Cyan   (#38BDF8)
    0xFFFF, // White  (#FFFFFF)
};

inline uint16_t blend50(uint16_t a, uint16_t b)
{
    return static_cast<uint16_t>(((a & 0xF7DEU) >> 1) + ((b & 0xF7DEU) >> 1));
}

inline uint8_t rgb565ToLuma(uint16_t px)
{
    const uint32_t r = ((px >> 11) & 0x1FU) << 3;
    const uint32_t g = ((px >> 5) & 0x3FU) << 2;
    const uint32_t b = (px & 0x1FU) << 3;
    return static_cast<uint8_t>((r * 77U + g * 150U + b * 29U) >> 8);
}

void computeSobelEdgeMap(const uint16_t *src_rgb565, uint8_t *dst_edge)
{
    constexpr int W = LiveViewDecoder::OUT_DIM;
    constexpr int H = LiveViewDecoder::OUT_DIM;

    std::memset(dst_edge, 0, LiveViewDecoder::OUT_PIXELS);

    uint8_t *luma_rows = static_cast<uint8_t *>(
        heap_caps_malloc(static_cast<size_t>(W) * 3, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (!luma_rows) {
        return;
    }

    auto fillLumaRow = [&](int y, uint8_t *out) {
        const uint16_t *row = src_rgb565 + static_cast<size_t>(y) * W;
        for (int x = 0; x < W; ++x) {
            out[x] = rgb565ToLuma(row[x]);
        }
    };

    uint8_t *r0 = luma_rows;
    uint8_t *r1 = luma_rows + W;
    uint8_t *r2 = luma_rows + W * 2;

    fillLumaRow(0, r0);
    fillLumaRow(1, r1);

    for (int y = 1; y < H - 1; ++y) {
        fillLumaRow(y + 1, r2);
        uint8_t *out_row = dst_edge + static_cast<size_t>(y) * W;
        for (int x = 1; x < W - 1; ++x) {
            const int gx = -static_cast<int>(r0[x - 1]) + static_cast<int>(r0[x + 1])
                           - 2 * static_cast<int>(r1[x - 1]) + 2 * static_cast<int>(r1[x + 1])
                           - static_cast<int>(r2[x - 1]) + static_cast<int>(r2[x + 1]);
            const int gy = -static_cast<int>(r0[x - 1]) - 2 * static_cast<int>(r0[x]) - static_cast<int>(r0[x + 1])
                           + static_cast<int>(r2[x - 1]) + 2 * static_cast<int>(r2[x]) + static_cast<int>(r2[x + 1]);
            int mag = (std::abs(gx) + std::abs(gy)) >> 2;
            if (mag > 255) mag = 255;
            out_row[x] = static_cast<uint8_t>(mag);
        }
        // Rotate row pointers
        uint8_t *tmp = r0;
        r0 = r1;
        r1 = r2;
        r2 = tmp;
    }

    heap_caps_free(luma_rows);
}

} // namespace

LiveViewDecoder::~LiveViewDecoder(void)
{
    releaseBuffers();
    if (_dec_mux) {
        vSemaphoreDelete(_dec_mux);
        _dec_mux = nullptr;
    }
    if (_ref_mux) {
        vSemaphoreDelete(_ref_mux);
        _ref_mux = nullptr;
    }
}

void LiveViewDecoder::ensureRefMutex(void)
{
    if (!_dec_mux) {
        _dec_mux = xSemaphoreCreateMutex();
    }
    if (!_ref_mux) {
        _ref_mux = xSemaphoreCreateMutex();
    }
}

bool LiveViewDecoder::allocBuffers(void)
{
    ensureRefMutex();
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
    clearReference();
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

bool LiveViewDecoder::decodeJpegIntoDecBufLocked(const uint8_t *jpeg_data, size_t jpeg_len,
                                                 int &dec_w, int &dec_h,
                                                 uint16_t *orig_w, uint16_t *orig_h)
{
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    cfg.scale = {.width = 0, .height = 0};
    cfg.clipper = {.width = 0, .height = 0};
    cfg.rotate = JPEG_ROTATE_0D;
    cfg.block_enable = false;

    jpeg_dec_handle_t dec = nullptr;
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK || !dec) {
        ESP_LOGW(TAG, "jpeg_dec_open failed");
        return false;
    }

    jpeg_dec_io_t io = {};
    io.inbuf = const_cast<uint8_t *>(jpeg_data);
    io.inbuf_len = static_cast<int>(jpeg_len);

    jpeg_dec_header_info_t hdr = {};
    int out_len = 0;
    if (jpeg_dec_parse_header(dec, &io, &hdr) != JPEG_ERR_OK ||
        hdr.width < 16 || hdr.height < 16 || hdr.width > 4096 || hdr.height > 4096 ||
        jpeg_dec_get_outbuf_len(dec, &out_len) != JPEG_ERR_OK || out_len <= 0) {
        ESP_LOGW(TAG, "JPEG header invalid (len=%u, %ux%u, out=%d)",
                 static_cast<unsigned>(jpeg_len),
                 static_cast<unsigned>(hdr.width), static_cast<unsigned>(hdr.height), out_len);
        jpeg_dec_close(dec);
        return false;
    }

    const int raw_w = hdr.width;
    const int raw_h = hdr.height;
    int target_w = raw_w;
    int target_h = raw_h;

    // Auto-downscale large JPEGs (e.g. Sony HIGH 1616x1080 = 3.49 MB, or 1024x680 = 1.39 MB)
    // to ~472px short side (multiples of 8) so _dec_buf stays <= ~700 KB in PSRAM.
    constexpr int SCALE_TRIGGER_BYTES = 900 * 1024;
    const int min_side = (raw_w < raw_h) ? raw_w : raw_h;
    if (out_len > SCALE_TRIGGER_BYTES && min_side > 480) {
        constexpr int TARGET_SHORT = 472; // multiple of 8, >= 466
        int sw = 0;
        int sh = 0;
        if (raw_w >= raw_h) {
            sh = TARGET_SHORT;
            sw = static_cast<int>((static_cast<uint32_t>(raw_w) * sh + static_cast<uint32_t>(raw_h) / 2U) /
                                  static_cast<uint32_t>(raw_h));
            sw = (sw + 4) & ~7;
            const int max_w = raw_w & ~7;
            if (sw < TARGET_SHORT) sw = TARGET_SHORT;
            if (sw > max_w) sw = max_w;
        } else {
            sw = TARGET_SHORT;
            sh = static_cast<int>((static_cast<uint32_t>(raw_h) * sw + static_cast<uint32_t>(raw_w) / 2U) /
                                  static_cast<uint32_t>(raw_w));
            sh = (sh + 4) & ~7;
            const int max_h = raw_h & ~7;
            if (sh < TARGET_SHORT) sh = TARGET_SHORT;
            if (sh > max_h) sh = max_h;
        }

        if (sw >= 16 && sh >= 16 && (sw * 8 >= raw_w) && (sh * 8 >= raw_h)) {
            jpeg_dec_config_t scfg = cfg;
            scfg.scale.width = static_cast<uint16_t>(sw);
            scfg.scale.height = static_cast<uint16_t>(sh);
            jpeg_dec_handle_t sdec = nullptr;
            if (jpeg_dec_open(&scfg, &sdec) == JPEG_ERR_OK && sdec) {
                jpeg_dec_io_t sio = {};
                sio.inbuf = const_cast<uint8_t *>(jpeg_data);
                sio.inbuf_len = static_cast<int>(jpeg_len);
                jpeg_dec_header_info_t shdr = {};
                int sout_len = 0;
                if (jpeg_dec_parse_header(sdec, &sio, &shdr) == JPEG_ERR_OK &&
                    jpeg_dec_get_outbuf_len(sdec, &sout_len) == JPEG_ERR_OK &&
                    sout_len == sw * sh * 2) {
                    jpeg_dec_close(dec);
                    dec = sdec;
                    io = sio;
                    out_len = sout_len;
                    target_w = sw;
                    target_h = sh;
                } else {
                    ESP_LOGW(TAG, "Scaled JPEG setup fallback (%dx%d -> %dx%d, sout=%d)",
                             raw_w, raw_h, sw, sh, sout_len);
                    jpeg_dec_close(sdec);
                }
            }
        }
    }

    static int s_last_raw_w = 0, s_last_raw_h = 0, s_last_tgt_w = 0, s_last_tgt_h = 0;
    if (raw_w != s_last_raw_w || raw_h != s_last_raw_h || target_w != s_last_tgt_w || target_h != s_last_tgt_h) {
        s_last_raw_w = raw_w;
        s_last_raw_h = raw_h;
        s_last_tgt_w = target_w;
        s_last_tgt_h = target_h;
        ESP_LOGI(TAG, "LV decode geometry: raw=%dx%d -> dec=%dx%d (out=%d B, jpg=%u B)",
                 raw_w, raw_h, target_w, target_h, out_len, static_cast<unsigned>(jpeg_len));
    }

    if (!ensureDecBuf(static_cast<size_t>(out_len))) {
        ESP_LOGW(TAG, "ensureDecBuf(%d B) failed for %dx%d", out_len, target_w, target_h);
        jpeg_dec_close(dec);
        return false;
    }

    io.outbuf = _dec_buf;
    const jpeg_error_t derr = jpeg_dec_process(dec, &io);
    jpeg_dec_close(dec);
    if (derr != JPEG_ERR_OK) {
        ESP_LOGW(TAG, "jpeg_dec_process failed (err=%d, jpg=%u B, %dx%d->%dx%d)",
                 static_cast<int>(derr), static_cast<unsigned>(jpeg_len), raw_w, raw_h, target_w, target_h);
        return false;
    }

    dec_w = target_w;
    dec_h = target_h;
    if (orig_w) *orig_w = static_cast<uint16_t>(raw_w);
    if (orig_h) *orig_h = static_cast<uint16_t>(raw_h);
    return true;
}

bool LiveViewDecoder::isDecodableJpeg(const uint8_t *jpeg_data, size_t jpeg_len)
{
    if (!jpeg_data || jpeg_len < 16 || !(jpeg_data[0] == 0xFF && jpeg_data[1] == 0xD8)) {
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
    int out_len = 0;
    bool ok = (jpeg_dec_parse_header(dec, &io, &hdr) == JPEG_ERR_OK) &&
              (hdr.width >= 16 && hdr.height >= 16 && hdr.width <= 4096 && hdr.height <= 4096) &&
              (jpeg_dec_get_outbuf_len(dec, &out_len) == JPEG_ERR_OK) &&
              (out_len > 0);
    jpeg_dec_close(dec);
    return ok;
}

bool LiveViewDecoder::decodeGalleryIntoSlot0(const uint8_t *jpeg_data, size_t jpeg_len, const uint16_t **out_rgb565)
{
    if (!allocBuffers() || !_slots[0]) {
        return false;
    }
    uint16_t *dst = reinterpret_cast<uint16_t *>(_slots[0]);
    if (!decodeJpegToSquare466ReuseBuf(jpeg_data, jpeg_len, dst)) {
        return false;
    }
    if (out_rgb565) {
        *out_rgb565 = dst;
    }
    return true;
}

bool LiveViewDecoder::decodeJpegToSquare466ReuseBuf(const uint8_t *jpeg_data, size_t jpeg_len, uint16_t *dst_rgb565)
{
    if (!jpeg_data || jpeg_len < 16 || !dst_rgb565) {
        return false;
    }
    ensureRefMutex();
    if (!_dec_mux || xSemaphoreTake(_dec_mux, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return false;
    }

    bool ok = false;
    int src_w = 0;
    int src_h = 0;
    if (decodeJpegIntoDecBufLocked(jpeg_data, jpeg_len, src_w, src_h)) {
        const int side = (src_w < src_h) ? src_w : src_h;
        const int crop_x = (src_w - side) / 2;
        const int crop_y = (src_h - side) / 2;
        const uint32_t step_fp = (static_cast<uint32_t>(side) << 16) / OUT_DIM;

        for (int x = 0; x < OUT_DIM; ++x) {
            int sx = crop_x + static_cast<int>((static_cast<uint32_t>(x) * step_fp) >> 16);
            if (sx >= src_w) sx = src_w - 1;
            _x_lut[x] = static_cast<uint16_t>(sx);
        }
        const uint16_t *src_px = reinterpret_cast<const uint16_t *>(_dec_buf);
        for (int y = 0; y < OUT_DIM; ++y) {
            int sy = crop_y + static_cast<int>((static_cast<uint32_t>(y) * step_fp) >> 16);
            if (sy >= src_h) sy = src_h - 1;
            const uint16_t *src_row = src_px + static_cast<size_t>(sy) * src_w;
            uint16_t *dst_row = dst_rgb565 + static_cast<size_t>(y) * OUT_DIM;
            for (int x = 0; x < OUT_DIM; ++x) {
                dst_row[x] = src_row[_x_lut[x]];
            }
        }
        ok = true;
    }

    xSemaphoreGive(_dec_mux);
    return ok;
}

bool LiveViewDecoder::decodeJpegToSquare466(const uint8_t *jpeg_data, size_t jpeg_len, uint16_t *dst_rgb565)
{
    if (!jpeg_data || jpeg_len < 16 || !dst_rgb565) {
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
        static_cast<size_t>(out_len) > MAX_DEC_BUF_BYTES) {
        jpeg_dec_close(dec);
        return false;
    }

    const size_t alloc_sz = (static_cast<size_t>(out_len) + 15U) & ~static_cast<size_t>(15U);
    uint8_t *tmp_dec = static_cast<uint8_t *>(
        heap_caps_aligned_alloc(16, alloc_sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (!tmp_dec) {
        jpeg_dec_close(dec);
        return false;
    }

    io.outbuf = tmp_dec;
    if (jpeg_dec_process(dec, &io) != JPEG_ERR_OK) {
        heap_caps_free(tmp_dec);
        jpeg_dec_close(dec);
        return false;
    }
    jpeg_dec_close(dec);

    const int src_w = hdr.width;
    const int src_h = hdr.height;
    const int side = (src_w < src_h) ? src_w : src_h;
    const int crop_x = (src_w - side) / 2;
    const int crop_y = (src_h - side) / 2;
    const uint32_t step_fp = (static_cast<uint32_t>(side) << 16) / OUT_DIM;

    uint16_t *x_lut = static_cast<uint16_t *>(
        heap_caps_malloc(sizeof(uint16_t) * OUT_DIM, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (!x_lut) {
        heap_caps_free(tmp_dec);
        return false;
    }
    for (int x = 0; x < OUT_DIM; ++x) {
        int sx = crop_x + static_cast<int>((static_cast<uint32_t>(x) * step_fp) >> 16);
        if (sx >= src_w) sx = src_w - 1;
        x_lut[x] = static_cast<uint16_t>(sx);
    }

    const uint16_t *src_px = reinterpret_cast<const uint16_t *>(tmp_dec);
    for (int y = 0; y < OUT_DIM; ++y) {
        int sy = crop_y + static_cast<int>((static_cast<uint32_t>(y) * step_fp) >> 16);
        if (sy >= src_h) sy = src_h - 1;
        const uint16_t *src_row = src_px + static_cast<size_t>(sy) * src_w;
        uint16_t *dst_row = dst_rgb565 + static_cast<size_t>(y) * OUT_DIM;
        for (int x = 0; x < OUT_DIM; ++x) {
            dst_row[x] = src_row[x_lut[x]];
        }
    }

    heap_caps_free(x_lut);
    heap_caps_free(tmp_dec);
    return true;
}

bool LiveViewDecoder::setReferenceRgb565(const uint16_t *src_rgb565)
{
    if (!src_rgb565) return false;
    ensureRefMutex();
    uint16_t *new_rgb = static_cast<uint16_t *>(
        heap_caps_aligned_alloc(16, OUT_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    uint8_t *new_edge = static_cast<uint8_t *>(
        heap_caps_aligned_alloc(16, OUT_PIXELS, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (!new_rgb || !new_edge) {
        if (new_rgb) heap_caps_free(new_rgb);
        if (new_edge) heap_caps_free(new_edge);
        ESP_LOGE(TAG, "PSRAM alloc failed for reference overlay buffers");
        return false;
    }

    std::memcpy(new_rgb, src_rgb565, OUT_BYTES);
    computeSobelEdgeMap(new_rgb, new_edge);

    if (_ref_mux && xSemaphoreTake(_ref_mux, pdMS_TO_TICKS(500)) == pdTRUE) {
        if (_ref_rgb565) heap_caps_free(_ref_rgb565);
        if (_ref_edge) heap_caps_free(_ref_edge);
        _ref_rgb565 = new_rgb;
        _ref_edge = new_edge;
        _has_ref = true;
        xSemaphoreGive(_ref_mux);
        ESP_LOGI(TAG, "Reference overlay prepared from RGB565 (466x466 + Sobel edge)");
        return true;
    }

    heap_caps_free(new_rgb);
    heap_caps_free(new_edge);
    return false;
}

bool LiveViewDecoder::setReferenceJpeg(const uint8_t *jpeg_data, size_t jpeg_len)
{
    ensureRefMutex();
    uint16_t *new_rgb = static_cast<uint16_t *>(
        heap_caps_aligned_alloc(16, OUT_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    uint8_t *new_edge = static_cast<uint8_t *>(
        heap_caps_aligned_alloc(16, OUT_PIXELS, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (!new_rgb || !new_edge) {
        if (new_rgb) heap_caps_free(new_rgb);
        if (new_edge) heap_caps_free(new_edge);
        ESP_LOGE(TAG, "PSRAM alloc failed for reference overlay buffers");
        return false;
    }

    if (!decodeJpegToSquare466(jpeg_data, jpeg_len, new_rgb)) {
        heap_caps_free(new_rgb);
        heap_caps_free(new_edge);
        return false;
    }

    computeSobelEdgeMap(new_rgb, new_edge);

    if (_ref_mux && xSemaphoreTake(_ref_mux, pdMS_TO_TICKS(500)) == pdTRUE) {
        if (_ref_rgb565) heap_caps_free(_ref_rgb565);
        if (_ref_edge) heap_caps_free(_ref_edge);
        _ref_rgb565 = new_rgb;
        _ref_edge = new_edge;
        _has_ref = true;
        xSemaphoreGive(_ref_mux);
        ESP_LOGI(TAG, "Reference overlay prepared (466x466 RGB565 + Sobel edge)");
        return true;
    }

    heap_caps_free(new_rgb);
    heap_caps_free(new_edge);
    return false;
}

void LiveViewDecoder::clearReference(void)
{
    if (_ref_mux && xSemaphoreTake(_ref_mux, pdMS_TO_TICKS(500)) == pdTRUE) {
        if (_ref_rgb565) {
            heap_caps_free(_ref_rgb565);
            _ref_rgb565 = nullptr;
        }
        if (_ref_edge) {
            heap_caps_free(_ref_edge);
            _ref_edge = nullptr;
        }
        _has_ref = false;
        xSemaphoreGive(_ref_mux);
    } else if (!_ref_mux) {
        if (_ref_rgb565) {
            heap_caps_free(_ref_rgb565);
            _ref_rgb565 = nullptr;
        }
        if (_ref_edge) {
            heap_caps_free(_ref_edge);
            _ref_edge = nullptr;
        }
        _has_ref = false;
    }
}

bool LiveViewDecoder::hasReference(void) const
{
    return _has_ref;
}

void LiveViewDecoder::setOverlayConfig(const OverlayConfig &cfg)
{
    ensureRefMutex();
    if (_ref_mux && xSemaphoreTake(_ref_mux, pdMS_TO_TICKS(100)) == pdTRUE) {
        _ovl_cfg = cfg;
        xSemaphoreGive(_ref_mux);
    } else {
        _ovl_cfg = cfg;
    }
}

bool LiveViewDecoder::decodeAndCropTo466(const uint8_t *jpeg_data, size_t jpeg_len,
                                         const FocalFrame *frames, uint8_t frame_cnt,
                                         bool apply_overlay,
                                         const uint8_t **out_slot_ptr,
                                         ScreenRect *out_rects, uint8_t *out_rect_cnt,
                                         uint16_t *out_src_w, uint16_t *out_src_h)
{
    if (!jpeg_data || jpeg_len < 16 || !allocBuffers()) {
        return false;
    }
    if (!_dec_mux || xSemaphoreTake(_dec_mux, pdMS_TO_TICKS(100)) != pdTRUE) {
        return false;
    }

    int src_w = 0;
    int src_h = 0;
    uint16_t orig_w = 0;
    uint16_t orig_h = 0;
    if (!decodeJpegIntoDecBufLocked(jpeg_data, jpeg_len, src_w, src_h, &orig_w, &orig_h)) {
        xSemaphoreGive(_dec_mux);
        return false;
    }

    const int side = (src_w < src_h) ? src_w : src_h;
    const int crop_x = (src_w - side) / 2;
    const int crop_y = (src_h - side) / 2;

    const uint32_t step_fp = (static_cast<uint32_t>(side) << 16) / OUT_DIM;
    for (int x = 0; x < OUT_DIM; ++x) {
        int sx = crop_x + static_cast<int>((static_cast<uint32_t>(x) * step_fp) >> 16);
        if (sx >= src_w) sx = src_w - 1;
        _x_lut[x] = static_cast<uint16_t>(sx);
    }

    const int next_slot = 1 - _active_slot;
    const uint16_t *src_px = reinterpret_cast<const uint16_t *>(_dec_buf);
    uint16_t *dst_px = reinterpret_cast<uint16_t *>(_slots[next_slot]);

    bool ref_locked = false;
    OverlayConfig ovl = {};
    if (apply_overlay && _ref_mux && xSemaphoreTake(_ref_mux, pdMS_TO_TICKS(10)) == pdTRUE) {
        ref_locked = true;
        ovl = _ovl_cfg;
    }

    const bool do_ghost = ref_locked && ovl.enabled && _has_ref && _ref_rgb565 && (ovl.mode == OverlayMode::GHOST);
    const bool do_edge = ref_locked && ovl.enabled && _has_ref && _ref_edge && (ovl.mode == OverlayMode::EDGE);

    if (do_ghost) {
        const uint8_t opa = (ovl.opacity_idx <= 2) ? ovl.opacity_idx : 1;
        for (int y = 0; y < OUT_DIM; ++y) {
            int sy = crop_y + static_cast<int>((static_cast<uint32_t>(y) * step_fp) >> 16);
            if (sy >= src_h) sy = src_h - 1;
            const uint16_t *src_row = src_px + static_cast<size_t>(sy) * src_w;
            const uint16_t *ref_row = _ref_rgb565 + static_cast<size_t>(y) * OUT_DIM;
            uint16_t *dst_row = dst_px + static_cast<size_t>(y) * OUT_DIM;
            if (opa == 0) {
                // 25% ref + 75% live
                for (int x = 0; x < OUT_DIM; ++x) {
                    const uint16_t lv = src_row[_x_lut[x]];
                    dst_row[x] = blend50(lv, blend50(lv, ref_row[x]));
                }
            } else if (opa == 2) {
                // 75% ref + 25% live
                for (int x = 0; x < OUT_DIM; ++x) {
                    const uint16_t lv = src_row[_x_lut[x]];
                    const uint16_t rf = ref_row[x];
                    dst_row[x] = blend50(rf, blend50(lv, rf));
                }
            } else {
                // 50% ref + 50% live
                for (int x = 0; x < OUT_DIM; ++x) {
                    dst_row[x] = blend50(src_row[_x_lut[x]], ref_row[x]);
                }
            }
        }
    } else if (do_edge) {
        const uint8_t th = EDGE_THRESH_LUT[(ovl.edge_thresh_idx <= 2) ? ovl.edge_thresh_idx : 1];
        const uint16_t col = EDGE_COLOR_LUT[(ovl.edge_color_idx <= 3) ? ovl.edge_color_idx : 0];
        for (int y = 0; y < OUT_DIM; ++y) {
            int sy = crop_y + static_cast<int>((static_cast<uint32_t>(y) * step_fp) >> 16);
            if (sy >= src_h) sy = src_h - 1;
            const uint16_t *src_row = src_px + static_cast<size_t>(sy) * src_w;
            const uint8_t *edge_row = _ref_edge + static_cast<size_t>(y) * OUT_DIM;
            uint16_t *dst_row = dst_px + static_cast<size_t>(y) * OUT_DIM;
            for (int x = 0; x < OUT_DIM; ++x) {
                dst_row[x] = (edge_row[x] >= th) ? col : src_row[_x_lut[x]];
            }
        }
    } else {
        for (int y = 0; y < OUT_DIM; ++y) {
            int sy = crop_y + static_cast<int>((static_cast<uint32_t>(y) * step_fp) >> 16);
            if (sy >= src_h) sy = src_h - 1;
            const uint16_t *src_row = src_px + static_cast<size_t>(sy) * src_w;
            uint16_t *dst_row = dst_px + static_cast<size_t>(y) * OUT_DIM;
            for (int x = 0; x < OUT_DIM; ++x) {
                dst_row[x] = src_row[_x_lut[x]];
            }
        }
    }

    if (ref_locked) {
        xSemaphoreGive(_ref_mux);
    }
    xSemaphoreGive(_dec_mux);

    _active_slot = next_slot;
    if (out_slot_ptr) *out_slot_ptr = _slots[_active_slot];
    if (out_src_w) *out_src_w = orig_w;
    if (out_src_h) *out_src_h = orig_h;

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
