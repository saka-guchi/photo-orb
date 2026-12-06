#include "storage/jpeg_header_check.hpp"

#include <cstdio>
#include <vector>

namespace photo_app {

namespace {

constexpr size_t MAX_JPEG_BYTES = 262144;
constexpr uint16_t LEGACY_DIM = 466;
constexpr uint16_t PARALLAX_DIM = 520;

inline bool isSupportedDim(uint16_t w, uint16_t h)
{
    return (w == h) && (w == LEGACY_DIM || w == PARALLAX_DIM);
}

} // namespace

JpegCheckResult checkBaseline466JpegBuffer(const uint8_t *data, size_t len)
{
    if (!data || len < 4) {
        return {false, "empty_or_too_short", 0, 0};
    }
    if (len > MAX_JPEG_BYTES) {
        return {false, "jpeg_too_large", 0, 0};
    }
    if (data[0] != 0xFF || data[1] != 0xD8) {
        return {false, "missing_soi", 0, 0};
    }
    if (data[len - 2] != 0xFF || data[len - 1] != 0xD9) {
        return {false, "missing_eoi", 0, 0};
    }

    size_t idx = 2;
    while (idx + 2 <= len) {
        while (idx < len && data[idx] != 0xFF) {
            idx++;
        }
        while (idx < len && data[idx] == 0xFF) {
            idx++;
        }
        if (idx >= len) {
            break;
        }
        const uint8_t marker = data[idx++];
        if (marker == 0xD8 || marker == 0xD9 || marker == 0x00 || (marker >= 0xD0 && marker <= 0xD7)) {
            continue;
        }
        if (marker == 0xDA) { // Start of Scan
            break;
        }
        if (idx + 2 > len) {
            return {false, "truncated_segment", 0, 0};
        }
        const uint16_t seg_len = (static_cast<uint16_t>(data[idx]) << 8) | data[idx + 1];
        if (seg_len < 2 || idx + seg_len > len) {
            return {false, "invalid_segment_length", 0, 0};
        }
        if (marker == 0xC2) {
            return {false, "progressive_jpeg_unsupported", 0, 0};
        }
        if (marker == 0xC0) {
            if (seg_len < 7) {
                return {false, "invalid_sof0", 0, 0};
            }
            const uint16_t h = (static_cast<uint16_t>(data[idx + 3]) << 8) | data[idx + 4];
            const uint16_t w = (static_cast<uint16_t>(data[idx + 5]) << 8) | data[idx + 6];
            if (!isSupportedDim(w, h)) {
                return {false, "invalid_dimensions", w, h};
            }
            return {true, "ok", w, h};
        }
        idx += seg_len;
    }

    return {false, "missing_sof0_baseline", 0, 0};
}

JpegCheckResult checkBaseline466JpegFile(const char *path, size_t *out_size)
{
    if (!path) {
        return {false, "invalid_path", 0, 0};
    }
    FILE *f = std::fopen(path, "rb");
    if (!f) {
        return {false, "open_failed", 0, 0};
    }
    if (std::fseek(f, 0, SEEK_END) != 0) {
        std::fclose(f);
        return {false, "seek_failed", 0, 0};
    }
    long fsize = std::ftell(f);
    if (fsize <= 0 || static_cast<size_t>(fsize) > MAX_JPEG_BYTES) {
        std::fclose(f);
        return {false, fsize <= 0 ? "empty_file" : "jpeg_too_large", 0, 0};
    }
    if (out_size) {
        *out_size = static_cast<size_t>(fsize);
    }

    // Check SOI + scan markers without reading entire file if large, or check tail EOI too
    uint8_t tail[2] = {};
    std::fseek(f, fsize - 2, SEEK_SET);
    if (std::fread(tail, 1, 2, f) != 2 || tail[0] != 0xFF || tail[1] != 0xD9) {
        std::fclose(f);
        return {false, "missing_eoi", 0, 0};
    }

    std::fseek(f, 0, SEEK_SET);
    uint8_t hdr[2] = {};
    if (std::fread(hdr, 1, 2, f) != 2 || hdr[0] != 0xFF || hdr[1] != 0xD8) {
        std::fclose(f);
        return {false, "missing_soi", 0, 0};
    }

    // Read segments sequentially until SOF0/SOF2/SOS
    while (true) {
        int c = std::fgetc(f);
        if (c == EOF) break;
        if (c != 0xFF) continue;
        while (c == 0xFF) {
            c = std::fgetc(f);
        }
        if (c == EOF) break;
        const uint8_t marker = static_cast<uint8_t>(c);
        if (marker == 0xD8 || marker == 0xD9 || marker == 0x00 || (marker >= 0xD0 && marker <= 0xD7)) {
            continue;
        }
        if (marker == 0xDA) {
            break;
        }
        uint8_t len_buf[2] = {};
        if (std::fread(len_buf, 1, 2, f) != 2) {
            std::fclose(f);
            return {false, "truncated_segment", 0, 0};
        }
        const uint16_t seg_len = (static_cast<uint16_t>(len_buf[0]) << 8) | len_buf[1];
        if (seg_len < 2) {
            std::fclose(f);
            return {false, "invalid_segment_length", 0, 0};
        }
        if (marker == 0xC2) {
            std::fclose(f);
            return {false, "progressive_jpeg_unsupported", 0, 0};
        }
        if (marker == 0xC0) {
            uint8_t sof[5] = {};
            if (seg_len < 7 || std::fread(sof, 1, 5, f) != 5) {
                std::fclose(f);
                return {false, "invalid_sof0", 0, 0};
            }
            const uint16_t h = (static_cast<uint16_t>(sof[1]) << 8) | sof[2];
            const uint16_t w = (static_cast<uint16_t>(sof[3]) << 8) | sof[4];
            std::fclose(f);
            if (!isSupportedDim(w, h)) {
                return {false, "invalid_dimensions", w, h};
            }
            return {true, "ok", w, h};
        }
        if (std::fseek(f, seg_len - 2, SEEK_CUR) != 0) {
            std::fclose(f);
            return {false, "truncated_segment", 0, 0};
        }
    }

    std::fclose(f);
    return {false, "missing_sof0_baseline", 0, 0};
}

} // namespace photo_app
