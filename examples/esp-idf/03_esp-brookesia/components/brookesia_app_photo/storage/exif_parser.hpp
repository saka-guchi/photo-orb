#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string>

namespace photo_app {

struct ExifData {
    std::string camera;
    std::string lens;
    std::string focal_length;
    std::string aperture;
    std::string shutter;
    std::string iso;
    std::string date;

    bool empty(void) const
    {
        return camera.empty() && lens.empty() && focal_length.empty() &&
               aperture.empty() && shutter.empty() && iso.empty() && date.empty();
    }
};

// Parse EXIF (Make, Model, LensModel, FocalLength, FNumber, ExposureTime, ISO, DateTimeOriginal)
// from a JPEG (APP1) or HEIC/container header buffer (typically first 64 KB).
bool parseExifFromHeaderBuffer(const uint8_t *data, size_t len, ExifData &out);

} // namespace photo_app
