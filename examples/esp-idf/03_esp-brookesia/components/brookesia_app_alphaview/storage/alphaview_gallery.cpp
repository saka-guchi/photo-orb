#include "storage/alphaview_gallery.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace alphaview {

namespace {

constexpr const char *TAG = "AvGallery";

SemaphoreHandle_t getGalleryMutex(void)
{
    static SemaphoreHandle_t s_mux = nullptr;
    if (!s_mux) {
        s_mux = xSemaphoreCreateMutex();
    }
    return s_mux;
}

uint32_t parseSeqNumber(const std::string &name)
{
    // Format: av_XXXXXXXX.jpg (length 15)
    if (name.size() != 15) return 0;
    uint32_t v = 0;
    for (size_t i = 3; i < 11; ++i) {
        char c = name[i];
        if (!std::isdigit(static_cast<unsigned char>(c))) return 0;
        v = v * 10U + static_cast<uint32_t>(c - '0');
    }
    return v;
}

std::vector<std::string> listPhotosLocked(void)
{
    std::vector<std::string> files;
    DIR *dir = opendir(AlphaViewGallery::DIR_PATH);
    if (!dir) {
        return files;
    }
    while (struct dirent *ent = readdir(dir)) {
        if (ent->d_name[0] == '.') continue;
        std::string nm(ent->d_name);
        if (nm.size() == 15 && nm.compare(0, 3, "av_") == 0 && nm.compare(11, 4, ".jpg") == 0) {
            files.push_back(std::move(nm));
        }
    }
    closedir(dir);
    // Newest first (descending lexicographical order on zero-padded sequence)
    std::sort(files.begin(), files.end(), std::greater<std::string>());
    return files;
}

} // namespace

bool AlphaViewGallery::isValidFilename(const std::string &name)
{
    if (name.size() != 15) return false;
    if (name.compare(0, 3, "av_") != 0 || name.compare(11, 4, ".jpg") != 0) return false;
    for (size_t i = 3; i < 11; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(name[i]))) return false;
    }
    return true;
}

std::string AlphaViewGallery::makePath(const std::string &name)
{
    return std::string(DIR_PATH) + "/" + name;
}

bool AlphaViewGallery::ensureMounted(void)
{
    SemaphoreHandle_t mux = getGalleryMutex();
    if (!mux || xSemaphoreTake(mux, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return false;
    }

    bool ok = true;
    if (!esp_littlefs_mounted(PARTITION_LABEL)) {
        esp_vfs_littlefs_conf_t conf = {};
        conf.base_path = MOUNT_POINT;
        conf.partition_label = PARTITION_LABEL;
        conf.format_if_mount_failed = true;
        conf.dont_mount = false;
        esp_err_t err = esp_vfs_littlefs_register(&conf);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "LittleFS mount failed: %s", esp_err_to_name(err));
            ok = false;
        }
    }

    if (ok) {
        struct stat st = {};
        if (stat(DIR_PATH, &st) != 0) {
            if (mkdir(DIR_PATH, 0755) != 0) {
                ESP_LOGE(TAG, "Failed to create %s", DIR_PATH);
                ok = false;
            }
        }
    }

    xSemaphoreGive(mux);
    return ok;
}

std::vector<std::string> AlphaViewGallery::listPhotos(void)
{
    if (!ensureMounted()) {
        return {};
    }
    SemaphoreHandle_t mux = getGalleryMutex();
    if (!mux || xSemaphoreTake(mux, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return {};
    }
    std::vector<std::string> out = listPhotosLocked();
    xSemaphoreGive(mux);
    return out;
}

bool AlphaViewGallery::saveJpeg(const uint8_t *jpeg_data, size_t jpeg_len, std::string *out_name)
{
    if (!jpeg_data || jpeg_len < 16 || jpeg_len > MAX_JPEG_BYTES) {
        return false;
    }
    if (!(jpeg_data[0] == 0xFF && jpeg_data[1] == 0xD8)) {
        return false;
    }
    if (!ensureMounted()) {
        return false;
    }

    SemaphoreHandle_t mux = getGalleryMutex();
    if (!mux || xSemaphoreTake(mux, pdMS_TO_TICKS(2000)) != pdTRUE) {
        return false;
    }

    std::vector<std::string> existing = listPhotosLocked();

    // Evict oldest captures if exceeding MAX_PHOTOS or low free space
    size_t total_b = 0, used_b = 0;
    while (!existing.empty()) {
        bool need_evict = (existing.size() >= MAX_PHOTOS);
        if (!need_evict && esp_littlefs_info(PARTITION_LABEL, &total_b, &used_b) == ESP_OK) {
            const size_t free_b = (total_b > used_b) ? (total_b - used_b) : 0;
            if (free_b < RESERVE_BYTES + jpeg_len) {
                need_evict = true;
            }
        }
        if (!need_evict) break;
        const std::string oldest = existing.back();
        existing.pop_back();
        unlink(makePath(oldest).c_str());
        ESP_LOGI(TAG, "Evicted oldest capture: %s", oldest.c_str());
    }

    uint32_t next_seq = 1;
    if (!existing.empty()) {
        next_seq = parseSeqNumber(existing.front()) + 1;
        if (next_seq == 0) next_seq = 1;
    }

    char fname[24];
    std::snprintf(fname, sizeof(fname), "av_%08u.jpg", static_cast<unsigned>(next_seq));
    const std::string final_path = makePath(fname);
    const std::string tmp_path = final_path + ".tmp";

    FILE *fp = std::fopen(tmp_path.c_str(), "wb");
    if (!fp) {
        ESP_LOGE(TAG, "Failed to open tmp file %s", tmp_path.c_str());
        xSemaphoreGive(mux);
        return false;
    }

    const size_t written = std::fwrite(jpeg_data, 1, jpeg_len, fp);
    std::fflush(fp);
    std::fclose(fp);

    if (written != jpeg_len) {
        unlink(tmp_path.c_str());
        ESP_LOGE(TAG, "Short write (%u/%u B)", static_cast<unsigned>(written), static_cast<unsigned>(jpeg_len));
        xSemaphoreGive(mux);
        return false;
    }

    if (std::rename(tmp_path.c_str(), final_path.c_str()) != 0) {
        unlink(tmp_path.c_str());
        ESP_LOGE(TAG, "Rename failed for %s", final_path.c_str());
        xSemaphoreGive(mux);
        return false;
    }

    ESP_LOGI(TAG, "Saved capture: %s (%u B)", fname, static_cast<unsigned>(jpeg_len));
    if (out_name) {
        *out_name = fname;
    }
    xSemaphoreGive(mux);
    return true;
}

bool AlphaViewGallery::readJpeg(const std::string &name, uint8_t *out_buf, size_t cap, size_t *out_len)
{
    if (!out_buf || cap == 0 || !isValidFilename(name) || !ensureMounted()) {
        return false;
    }
    SemaphoreHandle_t mux = getGalleryMutex();
    if (!mux || xSemaphoreTake(mux, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return false;
    }

    const std::string path = makePath(name);
    FILE *fp = std::fopen(path.c_str(), "rb");
    if (!fp) {
        xSemaphoreGive(mux);
        return false;
    }
    std::fseek(fp, 0, SEEK_END);
    long sz = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);
    if (sz <= 16 || static_cast<size_t>(sz) > cap) {
        std::fclose(fp);
        xSemaphoreGive(mux);
        return false;
    }
    const size_t rd = std::fread(out_buf, 1, static_cast<size_t>(sz), fp);
    std::fclose(fp);
    xSemaphoreGive(mux);

    if (rd != static_cast<size_t>(sz)) {
        return false;
    }
    if (out_len) {
        *out_len = rd;
    }
    return true;
}

bool AlphaViewGallery::readJpegAllocPsram(const std::string &name, uint8_t **out_buf, size_t *out_len)
{
    if (!out_buf || !isValidFilename(name) || !ensureMounted()) {
        return false;
    }
    *out_buf = nullptr;
    if (out_len) *out_len = 0;

    SemaphoreHandle_t mux = getGalleryMutex();
    if (!mux || xSemaphoreTake(mux, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return false;
    }

    const std::string path = makePath(name);
    FILE *fp = std::fopen(path.c_str(), "rb");
    if (!fp) {
        xSemaphoreGive(mux);
        return false;
    }
    std::fseek(fp, 0, SEEK_END);
    long sz = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);
    if (sz <= 16 || static_cast<size_t>(sz) > MAX_JPEG_BYTES) {
        std::fclose(fp);
        xSemaphoreGive(mux);
        return false;
    }
    uint8_t *buf = static_cast<uint8_t *>(
        heap_caps_malloc(static_cast<size_t>(sz), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (!buf) {
        std::fclose(fp);
        xSemaphoreGive(mux);
        return false;
    }
    const size_t rd = std::fread(buf, 1, static_cast<size_t>(sz), fp);
    std::fclose(fp);
    xSemaphoreGive(mux);

    if (rd != static_cast<size_t>(sz)) {
        heap_caps_free(buf);
        return false;
    }
    *out_buf = buf;
    if (out_len) *out_len = rd;
    return true;
}

bool AlphaViewGallery::deletePhoto(const std::string &name)
{
    if (!isValidFilename(name) || !ensureMounted()) {
        return false;
    }
    SemaphoreHandle_t mux = getGalleryMutex();
    if (!mux || xSemaphoreTake(mux, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return false;
    }
    const int rc = unlink(makePath(name).c_str());
    xSemaphoreGive(mux);
    if (rc == 0) {
        ESP_LOGI(TAG, "Deleted capture: %s", name.c_str());
        return true;
    }
    return false;
}

} // namespace alphaview
