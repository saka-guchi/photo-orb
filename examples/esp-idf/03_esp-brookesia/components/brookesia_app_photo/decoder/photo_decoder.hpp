#pragma once

#include <stddef.h>
#include <stdint.h>
#include "lvgl.h"

namespace photo_app {

class PhotoDecoder {
public:
    static constexpr uint16_t LEGACY_DIM = 466;
    static constexpr uint16_t PARALLAX_DIM = 520;
    static constexpr uint16_t WIDTH = PARALLAX_DIM;
    static constexpr uint16_t HEIGHT = PARALLAX_DIM;
    static constexpr size_t FRAME_BYTES = static_cast<size_t>(WIDTH) * HEIGHT * 2;
    static constexpr size_t MAX_JPEG_BYTES = 262144;

    PhotoDecoder(void) = default;
    ~PhotoDecoder(void);

    PhotoDecoder(const PhotoDecoder &) = delete;
    PhotoDecoder &operator=(const PhotoDecoder &) = delete;

    bool allocBuffers(void);
    void releaseBuffers(void);

    bool decodeFile(const char *jpg_path, lv_image_dsc_t &out_dsc);

private:
    uint8_t *_slots[2] = {nullptr, nullptr};
    uint8_t *_jpeg_buf = nullptr;
    int _active_slot = 0;
};

} // namespace photo_app
