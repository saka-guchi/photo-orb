#include "storage/exif_parser.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "storage/photo_store.hpp"

namespace photo_app {

namespace {

uint16_t readU16(const uint8_t *p, bool le)
{
    if (le) {
        return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
    }
    return (static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]);
}

uint32_t readU32(const uint8_t *p, bool le)
{
    if (le) {
        return static_cast<uint32_t>(p[0]) |
               (static_cast<uint32_t>(p[1]) << 8) |
               (static_cast<uint32_t>(p[2]) << 16) |
               (static_cast<uint32_t>(p[3]) << 24);
    }
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

bool readRational(const uint8_t *tiff, size_t tiff_len, uint32_t ofs, bool le,
                  uint32_t &num, uint32_t &den)
{
    if (ofs > tiff_len || tiff_len - ofs < 8) {
        return false;
    }
    num = readU32(tiff + ofs, le);
    den = readU32(tiff + ofs + 4, le);
    return den != 0;
}

std::string readAsciiTag(const uint8_t *tiff, size_t tiff_len, uint32_t count,
                         const uint8_t *entry_val, bool le, size_t max_len)
{
    if (count == 0) return "";
    const uint8_t *src = nullptr;
    size_t avail = 0;
    if (count <= 4) {
        src = entry_val;
        avail = count;
    } else {
        uint32_t ofs = readU32(entry_val, le);
        if (ofs >= tiff_len) return "";
        src = tiff + ofs;
        avail = std::min<size_t>(count, tiff_len - ofs);
    }
    size_t slen = 0;
    while (slen < avail && src[slen] != '\0') {
        slen++;
    }
    std::string raw(reinterpret_cast<const char *>(src), slen);
    return PhotoStore::sanitizeAscii(raw.c_str(), max_len);
}

std::string toLowerCopy(const std::string &s)
{
    std::string r = s;
    for (char &c : r) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return r;
}

std::string formatExifDate(const std::string &raw)
{
    // "YYYY:MM:DD HH:MM:SS" -> "YYYY-MM-DD HH:MM"
    if (raw.size() >= 16 && raw[4] == ':' && raw[7] == ':') {
        std::string out = raw.substr(0, 16);
        out[4] = '-';
        out[7] = '-';
        return out;
    }
    return raw.substr(0, 24);
}

bool parseTiffBlock(const uint8_t *tiff, size_t tiff_len, ExifData &out)
{
    if (!tiff || tiff_len < 14) {
        return false;
    }
    bool le = false;
    if (tiff[0] == 'I' && tiff[1] == 'I') {
        le = true;
    } else if (tiff[0] == 'M' && tiff[1] == 'M') {
        le = false;
    } else {
        return false;
    }
    if (readU16(tiff + 2, le) != 0x002A) {
        return false;
    }

    uint32_t ifd0_ofs = readU32(tiff + 4, le);
    if (ifd0_ofs > tiff_len || tiff_len - ifd0_ofs < 2) {
        return false;
    }

    std::string make;
    std::string model;
    std::string dt_ifd0;
    uint32_t exif_ifd_ofs = 0;

    // Parse IFD0
    uint16_t n0 = readU16(tiff + ifd0_ofs, le);
    if (n0 > 128) n0 = 128;
    for (uint16_t i = 0; i < n0; ++i) {
        size_t eofs = static_cast<size_t>(ifd0_ofs) + 2 + static_cast<size_t>(i) * 12;
        if (eofs + 12 > tiff_len) break;
        const uint8_t *e = tiff + eofs;
        const uint16_t tag = readU16(e, le);
        const uint16_t type = readU16(e + 2, le);
        const uint32_t cnt = readU32(e + 4, le);

        if (tag == 0x010F && type == 2) {
            make = readAsciiTag(tiff, tiff_len, cnt, e + 8, le, 32);
        } else if (tag == 0x0110 && type == 2) {
            model = readAsciiTag(tiff, tiff_len, cnt, e + 8, le, 48);
        } else if (tag == 0x0132 && type == 2) {
            dt_ifd0 = readAsciiTag(tiff, tiff_len, cnt, e + 8, le, 24);
        } else if (tag == 0x8769 && (type == 4 || type == 3)) {
            exif_ifd_ofs = (type == 4) ? readU32(e + 8, le) : readU16(e + 8, le);
        }
    }

    // Build camera name (avoid "SONY SONY ILCE-..." duplication)
    if (!model.empty()) {
        if (!make.empty()) {
            const std::string ml = toLowerCopy(model);
            const std::string mkl = toLowerCopy(make);
            if (ml.rfind(mkl, 0) == 0) {
                out.camera = model;
            } else {
                out.camera = PhotoStore::sanitizeAscii((make + " " + model).c_str(), 48);
            }
        } else {
            out.camera = model;
        }
    } else if (!make.empty()) {
        out.camera = make;
    }

    // Parse ExifIFD
    if (exif_ifd_ofs > 0 && exif_ifd_ofs < tiff_len && tiff_len - exif_ifd_ofs >= 2) {
        uint16_t ne = readU16(tiff + exif_ifd_ofs, le);
        if (ne > 128) ne = 128;
        for (uint16_t i = 0; i < ne; ++i) {
            size_t eofs = static_cast<size_t>(exif_ifd_ofs) + 2 + static_cast<size_t>(i) * 12;
            if (eofs + 12 > tiff_len) break;
            const uint8_t *e = tiff + eofs;
            const uint16_t tag = readU16(e, le);
            const uint16_t type = readU16(e + 2, le);
            const uint32_t cnt = readU32(e + 4, le);

            if (tag == 0x9003 && type == 2) { // DateTimeOriginal
                std::string dt = readAsciiTag(tiff, tiff_len, cnt, e + 8, le, 24);
                if (!dt.empty()) {
                    out.date = formatExifDate(dt);
                }
            } else if (tag == 0xA434 && type == 2) { // LensModel
                out.lens = readAsciiTag(tiff, tiff_len, cnt, e + 8, le, 64);
            } else if (tag == 0x920A && type == 5 && cnt >= 1) { // FocalLength
                uint32_t num = 0, den = 1;
                if (readRational(tiff, tiff_len, readU32(e + 8, le), le, num, den)) {
                    double mm = static_cast<double>(num) / static_cast<double>(den);
                    char buf[24] = {};
                    if (std::fabs(mm - std::round(mm)) < 0.05) {
                        std::snprintf(buf, sizeof(buf), "%dmm", static_cast<int>(std::round(mm)));
                    } else {
                        std::snprintf(buf, sizeof(buf), "%.1fmm", mm);
                    }
                    out.focal_length = buf;
                }
            } else if (tag == 0x829D && type == 5 && cnt >= 1) { // FNumber
                uint32_t num = 0, den = 1;
                if (readRational(tiff, tiff_len, readU32(e + 8, le), le, num, den)) {
                    double fn = static_cast<double>(num) / static_cast<double>(den);
                    char buf[24] = {};
                    std::snprintf(buf, sizeof(buf), "f/%.1f", fn);
                    out.aperture = buf;
                }
            } else if (tag == 0x829A && type == 5 && cnt >= 1) { // ExposureTime
                uint32_t num = 0, den = 1;
                if (readRational(tiff, tiff_len, readU32(e + 8, le), le, num, den) && num > 0) {
                    double sec = static_cast<double>(num) / static_cast<double>(den);
                    char buf[24] = {};
                    if (sec < 1.0) {
                        int inv = static_cast<int>(std::round(1.0 / sec));
                        if (inv < 1) inv = 1;
                        std::snprintf(buf, sizeof(buf), "1/%ds", inv);
                    } else if (std::fabs(sec - std::round(sec)) < 0.05) {
                        std::snprintf(buf, sizeof(buf), "%ds", static_cast<int>(std::round(sec)));
                    } else {
                        std::snprintf(buf, sizeof(buf), "%.1fs", sec);
                    }
                    out.shutter = buf;
                }
            } else if (tag == 0x8827 && (type == 3 || type == 4) && cnt >= 1) { // ISOSpeedRatings
                uint32_t iso_val = 0;
                if (type == 3) {
                    if (cnt <= 2) {
                        iso_val = readU16(e + 8, le);
                    } else {
                        uint32_t ofs = readU32(e + 8, le);
                        if (ofs + 2 <= tiff_len) iso_val = readU16(tiff + ofs, le);
                    }
                } else {
                    if (cnt == 1) {
                        iso_val = readU32(e + 8, le);
                    } else {
                        uint32_t ofs = readU32(e + 8, le);
                        if (ofs + 4 <= tiff_len) iso_val = readU32(tiff + ofs, le);
                    }
                }
                if (iso_val > 0 && iso_val < 10000000U) {
                    char buf[24] = {};
                    std::snprintf(buf, sizeof(buf), "ISO %lu", static_cast<unsigned long>(iso_val));
                    out.iso = buf;
                }
            }
        }
    }

    if (out.date.empty() && !dt_ifd0.empty()) {
        out.date = formatExifDate(dt_ifd0);
    }
    return !out.empty();
}

} // namespace

bool parseExifFromHeaderBuffer(const uint8_t *data, size_t len, ExifData &out)
{
    out = ExifData{};
    if (!data || len < 16) {
        return false;
    }

    // 1. Standard JPEG APP1 ("Exif\0\0") segment scan
    if (data[0] == 0xFF && data[1] == 0xD8) {
        size_t idx = 2;
        while (idx + 4 <= len) {
            while (idx < len && data[idx] != 0xFF) idx++;
            while (idx < len && data[idx] == 0xFF) idx++;
            if (idx >= len) break;
            const uint8_t marker = data[idx++];
            if (marker == 0xD9 || marker == 0xDA) break;
            if (marker == 0x00 || marker == 0xD8 || (marker >= 0xD0 && marker <= 0xD7)) continue;
            if (idx + 2 > len) break;
            const uint16_t seg_len = (static_cast<uint16_t>(data[idx]) << 8) | data[idx + 1];
            if (seg_len < 2) break;
            const size_t seg_end = std::min<size_t>(len, idx + seg_len);
            if (marker == 0xE1 && seg_end >= idx + 8 &&
                std::memcmp(data + idx + 2, "Exif\0\0", 6) == 0) {
                const uint8_t *tiff = data + idx + 8;
                const size_t tiff_len = seg_end - (idx + 8);
                if (parseTiffBlock(tiff, tiff_len, out)) {
                    return true;
                }
            }
            if (idx + seg_len > len) break;
            idx += seg_len;
        }
    }

    // 2. Fallback container scan (HEIC / HEIF / WebP / truncated APP1): locate "Exif\0\0" + TIFF header
    for (size_t i = 0; i + 14 <= len; ++i) {
        if (data[i] == 'E' && data[i + 1] == 'x' && data[i + 2] == 'i' &&
            data[i + 3] == 'f' && data[i + 4] == 0 && data[i + 5] == 0) {
            const uint8_t *tiff = data + i + 6;
            const size_t tiff_len = len - (i + 6);
            if (parseTiffBlock(tiff, tiff_len, out)) {
                return true;
            }
        }
    }

    return false;
}

} // namespace photo_app
