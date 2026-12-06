#pragma once

#include <stddef.h>
#include <stdint.h>

namespace photo_app {

struct JpegCheckResult {
    bool ok;
    const char *error;
    uint16_t width;
    uint16_t height;
};

JpegCheckResult checkBaseline466JpegBuffer(const uint8_t *data, size_t len);
JpegCheckResult checkBaseline466JpegFile(const char *path, size_t *out_size = nullptr);

} // namespace photo_app
