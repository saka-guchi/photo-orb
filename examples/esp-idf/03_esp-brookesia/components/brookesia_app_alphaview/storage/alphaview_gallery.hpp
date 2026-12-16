#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace alphaview {

/**
 * Standalone LittleFS storage manager for AlphaView captures (/littlefs/alphaview/).
 * Completely isolated from the Photo app's /littlefs/photos/ directory.
 */
class AlphaViewGallery {
public:
    static constexpr const char *MOUNT_POINT = "/littlefs";
    static constexpr const char *PARTITION_LABEL = "storage";
    static constexpr const char *DIR_PATH = "/littlefs/alphaview";
    static constexpr size_t MAX_PHOTOS = 200;
    static constexpr size_t RESERVE_BYTES = 512 * 1024;
    static constexpr size_t MAX_JPEG_BYTES = 256 * 1024;

    static bool ensureMounted(void);
    static std::vector<std::string> listPhotos(void);
    static bool saveJpeg(const uint8_t *jpeg_data, size_t jpeg_len, std::string *out_name = nullptr);
    static bool readJpeg(const std::string &name, uint8_t *out_buf, size_t cap, size_t *out_len);
    static bool readJpegAllocPsram(const std::string &name, uint8_t **out_buf, size_t *out_len);
    static bool deletePhoto(const std::string &name);

private:
    static bool isValidFilename(const std::string &name);
    static std::string makePath(const std::string &name);
};

} // namespace alphaview
