#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace photo_app {

struct PhotoMeta {
    int schema_version = 1;
    std::string id;
    int64_t created_at = 0;
    std::string camera;
    std::string lens;
    std::string focal_length;
    std::string aperture;
    std::string shutter;
    std::string iso;
    std::string date;
    std::string memo;
    int fade_percent = 0;
    size_t jpeg_bytes = 0;
    bool has_exif_json = false;
    std::string source_hash;
};

struct StorageInfo {
    bool mounted = false;
    size_t total_bytes = 0;
    size_t used_bytes = 0;
    size_t free_bytes = 0;
    size_t photo_count = 0;
    size_t max_photos = 500;
};

enum class MotionMode : uint8_t {
    OFF = 0,
    PARALLAX = 1,
    PORTAL = 2,
    AUTO = 3,
};

struct AppPrefs {
    bool slideshow = false;
    uint16_t slide_sec = 10;
    std::string last_id;
    MotionMode motion_mode = MotionMode::AUTO;
};

class PhotoStore {
public:
    static constexpr const char *MOUNT_POINT = "/littlefs";
    static constexpr const char *PARTITION_LABEL = "storage";
    static constexpr const char *PHOTOS_DIR = "/littlefs/photos";
    static constexpr size_t MAX_PHOTOS = 500;
    static constexpr size_t RESERVE_BYTES = 512 * 1024;
    static constexpr size_t MAX_META_BYTES = 2048;

    static PhotoStore &instance(void);

    bool mount(void);
    bool scan(void);

    std::vector<PhotoMeta> listPhotos(void);
    bool getPhotoById(const std::string &id, PhotoMeta &out_meta);
    size_t count(void);

    StorageInfo getStorageInfo(void);

    // Atomic save from an already written .jpg.tmp file
    bool saveFromTmpJpeg(const std::string &tmp_jpg_path,
                         const char *raw_meta_json,
                         size_t raw_meta_len,
                         PhotoMeta &out_meta,
                         int &out_http_status,
                         std::string &out_err);

    bool updateMeta(const std::string &id, const char *patch_json, size_t patch_len, PhotoMeta &out_meta, int &out_http_status);
    bool deletePhoto(const std::string &id);
    bool deleteOldestPhoto(void);
    bool hasSourceHash(const std::string &hash);
    bool findBySourceHash(const std::string &hash, PhotoMeta &out_meta);
    size_t deleteAllPhotos(void);

    void sweepTmpFiles(void);
    static bool isValidPhotoId(const std::string &id);
    static std::string sanitizeAscii(const char *s, size_t max_len);
    static std::string makeJpegPath(const std::string &id);
    static std::string makeJsonPath(const std::string &id);
    static std::string serializeMetaJson(const PhotoMeta &m);

    AppPrefs loadPrefs(void);
    void savePrefs(const AppPrefs &prefs);

private:
    PhotoStore(void);
    uint32_t allocNextIdLocked(void);
    void syncNextIdMinLocked(uint32_t min_next);
    bool loadMetaFileLocked(const std::string &id, size_t jpg_bytes, PhotoMeta &out_meta);

    SemaphoreHandle_t _mutex = nullptr;
    bool _mounted = false;
    uint32_t _next_id = 1;
    std::vector<PhotoMeta> _photos;
};

} // namespace photo_app
