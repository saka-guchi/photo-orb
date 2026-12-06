#include "decoder/photo_decoder.hpp"

#include <cstdio>
#include <cstring>
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"
#include "storage/jpeg_header_check.hpp"

namespace photo_app {

namespace {
constexpr const char *TAG = "PhotoDecoder";
} // namespace

PhotoDecoder::~PhotoDecoder(void)
{
    releaseBuffers();
}

bool PhotoDecoder::allocBuffers(void)
{
    for (int i = 0; i < 2; ++i) {
        if (!_slots[i]) {
            _slots[i] = static_cast<uint8_t *>(
                heap_caps_aligned_alloc(16, FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
            );
            if (!_slots[i]) {
                ESP_LOGE(TAG, "Failed to alloc PSRAM slot %d (%u B)", i, static_cast<unsigned>(FRAME_BYTES));
                releaseBuffers();
                return false;
            }
            std::memset(_slots[i], 0, FRAME_BYTES);
        }
    }
    if (!_jpeg_buf) {
        _jpeg_buf = static_cast<uint8_t *>(
            heap_caps_malloc(MAX_JPEG_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        );
        if (!_jpeg_buf) {
            ESP_LOGE(TAG, "Failed to alloc PSRAM JPEG scratch (%u B)", static_cast<unsigned>(MAX_JPEG_BYTES));
            releaseBuffers();
            return false;
        }
    }
    return true;
}

void PhotoDecoder::releaseBuffers(void)
{
    for (int i = 0; i < 2; ++i) {
        if (_slots[i]) {
            heap_caps_free(_slots[i]);
            _slots[i] = nullptr;
        }
    }
    if (_jpeg_buf) {
        heap_caps_free(_jpeg_buf);
        _jpeg_buf = nullptr;
    }
    _active_slot = 0;
}

bool PhotoDecoder::decodeFile(const char *jpg_path, lv_image_dsc_t &out_dsc)
{
    if (!jpg_path || !allocBuffers()) {
        return false;
    }

    size_t fsize = 0;
    JpegCheckResult chk = checkBaseline466JpegFile(jpg_path, &fsize);
    if (!chk.ok || fsize == 0 || fsize > MAX_JPEG_BYTES) {
        ESP_LOGW(TAG, "JPEG precheck failed for %s: %s", jpg_path, chk.error);
        return false;
    }

    FILE *f = std::fopen(jpg_path, "rb");
    if (!f) {
        return false;
    }
    size_t rd = std::fread(_jpeg_buf, 1, fsize, f);
    std::fclose(f);
    if (rd != fsize) {
        ESP_LOGW(TAG, "Short read on %s (%u/%u)", jpg_path, static_cast<unsigned>(rd), static_cast<unsigned>(fsize));
        return false;
    }

    const int next_slot = 1 - _active_slot;
    uint8_t *dst = _slots[next_slot];

    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    cfg.scale = {.width = 0, .height = 0};
    cfg.clipper = {.width = 0, .height = 0};
    cfg.rotate = JPEG_ROTATE_0D;
    cfg.block_enable = false;

    jpeg_dec_handle_t dec = nullptr;
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK || !dec) {
        ESP_LOGE(TAG, "jpeg_dec_open failed");
        return false;
    }

    jpeg_dec_io_t io = {};
    io.inbuf = _jpeg_buf;
    io.inbuf_len = static_cast<int>(fsize);
    io.outbuf = dst;

    jpeg_dec_header_info_t hdr = {};
    jpeg_error_t err = jpeg_dec_parse_header(dec, &io, &hdr);
    const bool valid_dim = (hdr.width == hdr.height) &&
                           (hdr.width == LEGACY_DIM || hdr.width == PARALLAX_DIM);
    if (err != JPEG_ERR_OK || !valid_dim) {
        ESP_LOGW(TAG, "Header parse failed or bad dim (%ux%u, err=%d)", hdr.width, hdr.height, static_cast<int>(err));
        jpeg_dec_close(dec);
        return false;
    }

    int out_len = 0;
    if (jpeg_dec_get_outbuf_len(dec, &out_len) != JPEG_ERR_OK ||
        out_len <= 0 || static_cast<size_t>(out_len) > FRAME_BYTES) {
        ESP_LOGW(TAG, "Unexpected outbuf_len: %d", out_len);
        jpeg_dec_close(dec);
        return false;
    }

    err = jpeg_dec_process(dec, &io);
    jpeg_dec_close(dec);
    if (err != JPEG_ERR_OK) {
        ESP_LOGW(TAG, "jpeg_dec_process failed (%d) for %s", static_cast<int>(err), jpg_path);
        return false;
    }

    const size_t img_bytes = static_cast<size_t>(hdr.width) * static_cast<size_t>(hdr.height) * 2;
    _active_slot = next_slot;
    out_dsc = {};
    out_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    out_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    out_dsc.header.flags = 0;
    out_dsc.header.w = hdr.width;
    out_dsc.header.h = hdr.height;
    out_dsc.header.stride = hdr.width * 2;
    out_dsc.data_size = img_bytes;
    out_dsc.data = dst;
    return true;
}

} // namespace photo_app
