#include "storage/photo_store.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cJSON.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "nvs.h"
#include "orb_sys.hpp"
#include "storage/jpeg_header_check.hpp"

namespace photo_app {

namespace {

constexpr const char *TAG = "PhotoStore";
constexpr const char *NVS_NS = "photo_orb";
constexpr const char *KEY_SLIDESHOW = "slideshow";
constexpr const char *KEY_SLIDE_SEC = "slide_sec";
constexpr const char *KEY_LAST_ID = "last_id";
constexpr const char *KEY_NEXT_ID = "next_id";
constexpr const char *KEY_MOTION_MODE = "mot_mode";

orb_sys::StorageStats provideStatsToSys(void)
{
    StorageInfo st = PhotoStore::instance().getStorageInfo();
    return {
        .mounted = st.mounted,
        .total_bytes = st.total_bytes,
        .used_bytes = st.used_bytes,
        .photo_count = st.photo_count,
    };
}

void setJsonStrField(cJSON *root, const char *key, std::string &dst, size_t max_len)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (cJSON_IsString(item) && item->valuestring) {
        dst = PhotoStore::sanitizeAscii(item->valuestring, max_len);
    }
}

} // namespace

PhotoStore &PhotoStore::instance(void)
{
    static PhotoStore inst;
    return inst;
}

PhotoStore::PhotoStore(void)
{
    _mutex = xSemaphoreCreateMutex();
}

bool PhotoStore::isValidPhotoId(const std::string &id)
{
    if (id.size() != 8) {
        return false;
    }
    for (unsigned char ch : id) {
        if (!std::isxdigit(ch)) {
            return false;
        }
    }
    return true;
}

std::string PhotoStore::sanitizeAscii(const char *s, size_t max_len)
{
    if (!s) {
        return "";
    }
    std::string out;
    out.reserve(std::min<size_t>(std::strlen(s), max_len));
    for (size_t i = 0; s[i] != '\0'; ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c >= 0x20 && c <= 0x7E) {
            out.push_back(static_cast<char>(c));
        } else if (c >= 0x80) {
            // Skip UTF-8 continuation bytes so each non-ASCII codepoint becomes one '?'
            if ((c & 0xC0) != 0x80) {
                out.push_back('?');
            }
        }
        if (out.size() >= max_len) {
            break;
        }
    }
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::string PhotoStore::makeJpegPath(const std::string &id)
{
    return std::string(PHOTOS_DIR) + "/" + id + ".jpg";
}

std::string PhotoStore::makeJsonPath(const std::string &id)
{
    return std::string(PHOTOS_DIR) + "/" + id + ".json";
}

std::string PhotoStore::serializeMetaJson(const PhotoMeta &m)
{
    cJSON *obj = cJSON_CreateObject();
    cJSON_AddNumberToObject(obj, "schema_version", m.schema_version);
    cJSON_AddStringToObject(obj, "id", m.id.c_str());
    cJSON_AddNumberToObject(obj, "created_at", static_cast<double>(m.created_at));
    cJSON_AddStringToObject(obj, "camera", m.camera.c_str());
    cJSON_AddStringToObject(obj, "lens", m.lens.c_str());
    cJSON_AddStringToObject(obj, "focal_length", m.focal_length.c_str());
    cJSON_AddStringToObject(obj, "aperture", m.aperture.c_str());
    cJSON_AddStringToObject(obj, "shutter", m.shutter.c_str());
    cJSON_AddStringToObject(obj, "iso", m.iso.c_str());
    cJSON_AddStringToObject(obj, "date", m.date.c_str());
    cJSON_AddStringToObject(obj, "memo", m.memo.c_str());
    cJSON_AddNumberToObject(obj, "fade_percent", m.fade_percent);
    cJSON_AddNumberToObject(obj, "jpeg_bytes", static_cast<double>(m.jpeg_bytes));
    if (!m.source_hash.empty()) {
        cJSON_AddStringToObject(obj, "source_hash", m.source_hash.c_str());
    }
    char *printed = cJSON_PrintUnformatted(obj);
    std::string res = printed ? printed : "{}";
    if (printed) {
        cJSON_free(printed);
    }
    cJSON_Delete(obj);
    return res;
}

bool PhotoStore::mount(void)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    if (_mounted) {
        xSemaphoreGive(_mutex);
        return true;
    }

    orb_sys::initNvsOnce();

    esp_vfs_littlefs_conf_t conf = {
        .base_path = MOUNT_POINT,
        .partition_label = PARTITION_LABEL,
        .partition = nullptr,
        .format_if_mount_failed = true,
        .read_only = false,
        .dont_mount = false,
        .grow_on_mount = false,
    };

    esp_err_t ret = esp_vfs_littlefs_register(&conf);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "LittleFS mount failed: %s", esp_err_to_name(ret));
        xSemaphoreGive(_mutex);
        return false;
    }

    struct stat st = {};
    if (stat(PHOTOS_DIR, &st) != 0) {
        if (mkdir(PHOTOS_DIR, 0755) != 0) {
            ESP_LOGE(TAG, "Failed to create %s", PHOTOS_DIR);
            xSemaphoreGive(_mutex);
            return false;
        }
    }

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint32_t nid = 1;
        if (nvs_get_u32(h, KEY_NEXT_ID, &nid) == ESP_OK && nid >= 1) {
            _next_id = nid;
        }
        nvs_close(h);
    }

    _mounted = true;
    xSemaphoreGive(_mutex);

    orb_sys::registerStorageStatsProvider(provideStatsToSys);
    scan();
    return true;
}

void PhotoStore::sweepTmpFiles(void)
{
    DIR *dir = opendir(PHOTOS_DIR);
    if (!dir) {
        return;
    }
    struct dirent *ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        std::string name(ent->d_name);
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".tmp") == 0) {
            std::string full = std::string(PHOTOS_DIR) + "/" + name;
            std::remove(full.c_str());
            ESP_LOGW(TAG, "Removed leftover temp file: %s", full.c_str());
        }
    }
    closedir(dir);
}

bool PhotoStore::loadMetaFileLocked(const std::string &id, size_t jpg_bytes, PhotoMeta &out_meta)
{
    out_meta = PhotoMeta{};
    out_meta.id = id;
    out_meta.jpeg_bytes = jpg_bytes;

    std::string jpath = makeJsonPath(id);
    FILE *f = std::fopen(jpath.c_str(), "rb");
    if (!f) {
        return false;
    }
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    if (sz <= 0 || static_cast<size_t>(sz) > MAX_META_BYTES) {
        std::fclose(f);
        return false;
    }
    std::fseek(f, 0, SEEK_SET);
    std::string buf(static_cast<size_t>(sz), '\0');
    size_t rd = std::fread(&buf[0], 1, static_cast<size_t>(sz), f);
    std::fclose(f);
    buf.resize(rd);

    cJSON *root = cJSON_ParseWithLength(buf.data(), buf.size());
    if (!root || !cJSON_IsObject(root)) {
        if (root) cJSON_Delete(root);
        return false;
    }

    cJSON *sv = cJSON_GetObjectItemCaseSensitive(root, "schema_version");
    if (cJSON_IsNumber(sv)) out_meta.schema_version = sv->valueint;
    cJSON *ca = cJSON_GetObjectItemCaseSensitive(root, "created_at");
    if (cJSON_IsNumber(ca)) out_meta.created_at = static_cast<int64_t>(ca->valuedouble);
    cJSON *fp = cJSON_GetObjectItemCaseSensitive(root, "fade_percent");
    if (cJSON_IsNumber(fp)) out_meta.fade_percent = std::max(0, std::min(100, fp->valueint));

    setJsonStrField(root, "camera", out_meta.camera, 48);
    setJsonStrField(root, "lens", out_meta.lens, 64);
    setJsonStrField(root, "focal_length", out_meta.focal_length, 16);
    setJsonStrField(root, "aperture", out_meta.aperture, 16);
    setJsonStrField(root, "shutter", out_meta.shutter, 16);
    setJsonStrField(root, "iso", out_meta.iso, 16);
    setJsonStrField(root, "date", out_meta.date, 24);
    setJsonStrField(root, "memo", out_meta.memo, 80);
    setJsonStrField(root, "source_hash", out_meta.source_hash, 24);

    out_meta.has_exif_json = !out_meta.camera.empty() || !out_meta.lens.empty() ||
                             !out_meta.focal_length.empty() || !out_meta.aperture.empty() ||
                             !out_meta.shutter.empty() || !out_meta.iso.empty() ||
                             !out_meta.date.empty() || !out_meta.memo.empty();
    cJSON_Delete(root);
    return true;
}

bool PhotoStore::scan(void)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    if (!_mounted) {
        xSemaphoreGive(_mutex);
        return false;
    }

    sweepTmpFiles();
    _photos.clear();

    DIR *dir = opendir(PHOTOS_DIR);
    if (!dir) {
        xSemaphoreGive(_mutex);
        return false;
    }

    uint32_t max_seen = 0;
    struct dirent *ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        std::string name(ent->d_name);
        if (name.size() != 12 || name.compare(8, 4, ".jpg") != 0) {
            continue;
        }
        std::string id = name.substr(0, 8);
        if (!isValidPhotoId(id)) {
            continue;
        }
        for (char &c : id) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        struct stat st = {};
        std::string jpg_path = makeJpegPath(id);
        size_t jpg_bytes = (stat(jpg_path.c_str(), &st) == 0 && st.st_size > 0) ? static_cast<size_t>(st.st_size) : 0;

        PhotoMeta meta;
        loadMetaFileLocked(id, jpg_bytes, meta);
        _photos.push_back(std::move(meta));

        uint32_t numeric_id = static_cast<uint32_t>(std::strtoul(id.c_str(), nullptr, 16));
        if (numeric_id > max_seen) {
            max_seen = numeric_id;
        }
    }
    closedir(dir);

    std::sort(_photos.begin(), _photos.end(), [](const PhotoMeta &a, const PhotoMeta &b) {
        return a.id < b.id;
    });
    syncNextIdMinLocked(max_seen + 1);

    ESP_LOGI(TAG, "Scanned %u photo(s), next_id=%08lx", static_cast<unsigned>(_photos.size()), static_cast<unsigned long>(_next_id));
    xSemaphoreGive(_mutex);
    return true;
}

void PhotoStore::syncNextIdMinLocked(uint32_t min_next)
{
    if (min_next > _next_id) {
        _next_id = min_next;
        nvs_handle_t h;
        if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
            nvs_set_u32(h, KEY_NEXT_ID, _next_id);
            nvs_commit(h);
            nvs_close(h);
        }
    }
}

uint32_t PhotoStore::allocNextIdLocked(void)
{
    uint32_t id = _next_id++;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, KEY_NEXT_ID, _next_id);
        nvs_commit(h);
        nvs_close(h);
    }
    return id;
}

std::vector<PhotoMeta> PhotoStore::listPhotos(void)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    std::vector<PhotoMeta> copy = _photos;
    xSemaphoreGive(_mutex);
    return copy;
}

bool PhotoStore::getPhotoById(const std::string &id, PhotoMeta &out_meta)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    for (const auto &p : _photos) {
        if (p.id == id) {
            out_meta = p;
            xSemaphoreGive(_mutex);
            return true;
        }
    }
    xSemaphoreGive(_mutex);
    return false;
}

size_t PhotoStore::count(void)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    size_t n = _photos.size();
    xSemaphoreGive(_mutex);
    return n;
}

StorageInfo PhotoStore::getStorageInfo(void)
{
    StorageInfo info;
    xSemaphoreTake(_mutex, portMAX_DELAY);
    info.mounted = _mounted;
    info.photo_count = _photos.size();
    info.max_photos = MAX_PHOTOS;
    if (_mounted) {
        size_t total = 0, used = 0;
        if (esp_littlefs_info(PARTITION_LABEL, &total, &used) == ESP_OK) {
            info.total_bytes = total;
            info.used_bytes = used;
            info.free_bytes = (total > used) ? (total - used) : 0;
        }
    }
    xSemaphoreGive(_mutex);
    return info;
}

bool PhotoStore::saveFromTmpJpeg(const std::string &tmp_jpg_path,
                                 const char *raw_meta_json,
                                 size_t raw_meta_len,
                                 PhotoMeta &out_meta,
                                 int &out_http_status,
                                 std::string &out_err)
{
    size_t jpg_size = 0;
    JpegCheckResult chk = checkBaseline466JpegFile(tmp_jpg_path.c_str(), &jpg_size);
    if (!chk.ok) {
        std::remove(tmp_jpg_path.c_str());
        out_http_status = 400;
        out_err = chk.error;
        return false;
    }

    cJSON *root = cJSON_ParseWithLength(raw_meta_json, raw_meta_len);
    if (!root || !cJSON_IsObject(root)) {
        if (root) cJSON_Delete(root);
        std::remove(tmp_jpg_path.c_str());
        out_http_status = 400;
        out_err = "invalid_meta_json";
        return false;
    }

    PhotoMeta m;
    m.schema_version = 1;
    m.created_at = static_cast<int64_t>(std::time(nullptr));
    m.jpeg_bytes = jpg_size;
    setJsonStrField(root, "camera", m.camera, 48);
    setJsonStrField(root, "lens", m.lens, 64);
    setJsonStrField(root, "focal_length", m.focal_length, 16);
    setJsonStrField(root, "aperture", m.aperture, 16);
    setJsonStrField(root, "shutter", m.shutter, 16);
    setJsonStrField(root, "iso", m.iso, 16);
    setJsonStrField(root, "date", m.date, 24);
    setJsonStrField(root, "memo", m.memo, 80);
    setJsonStrField(root, "source_hash", m.source_hash, 24);
    cJSON *fp = cJSON_GetObjectItemCaseSensitive(root, "fade_percent");
    if (cJSON_IsNumber(fp)) {
        m.fade_percent = std::max(0, std::min(100, fp->valueint));
    }
    m.has_exif_json = !m.camera.empty() || !m.lens.empty() || !m.focal_length.empty() ||
                      !m.aperture.empty() || !m.shutter.empty() || !m.iso.empty() ||
                      !m.date.empty() || !m.memo.empty();
    cJSON_Delete(root);

    xSemaphoreTake(_mutex, portMAX_DELAY);
    if (!_mounted) {
        xSemaphoreGive(_mutex);
        std::remove(tmp_jpg_path.c_str());
        out_http_status = 500;
        out_err = "storage_not_mounted";
        return false;
    }
    if (_photos.size() >= MAX_PHOTOS) {
        xSemaphoreGive(_mutex);
        std::remove(tmp_jpg_path.c_str());
        out_http_status = 507;
        out_err = "photo_limit_reached";
        return false;
    }

    size_t total = 0, used = 0;
    if (esp_littlefs_info(PARTITION_LABEL, &total, &used) == ESP_OK) {
        size_t free_b = (total > used) ? (total - used) : 0;
        if (free_b < raw_meta_len + RESERVE_BYTES) {
            xSemaphoreGive(_mutex);
            std::remove(tmp_jpg_path.c_str());
            out_http_status = 507;
            out_err = "insufficient_storage";
            return false;
        }
    }

    char id_buf[16] = {};
    uint32_t nid = allocNextIdLocked();
    std::snprintf(id_buf, sizeof(id_buf), "%08lx", static_cast<unsigned long>(nid));
    m.id = id_buf;

    std::string final_jpg = makeJpegPath(m.id);
    std::string final_json = makeJsonPath(m.id);
    std::string tmp_json = final_json + ".tmp";
    std::string json_str = serializeMetaJson(m);

    FILE *jf = std::fopen(tmp_json.c_str(), "wb");
    if (!jf) {
        xSemaphoreGive(_mutex);
        std::remove(tmp_jpg_path.c_str());
        out_http_status = 500;
        out_err = "json_write_failed";
        return false;
    }
    size_t written = std::fwrite(json_str.data(), 1, json_str.size(), jf);
    std::fclose(jf);
    if (written != json_str.size()) {
        std::remove(tmp_json.c_str());
        std::remove(tmp_jpg_path.c_str());
        xSemaphoreGive(_mutex);
        out_http_status = 500;
        out_err = "json_write_short";
        return false;
    }

    if (std::rename(tmp_jpg_path.c_str(), final_jpg.c_str()) != 0 ||
        std::rename(tmp_json.c_str(), final_json.c_str()) != 0) {
        std::remove(tmp_jpg_path.c_str());
        std::remove(tmp_json.c_str());
        std::remove(final_jpg.c_str());
        std::remove(final_json.c_str());
        xSemaphoreGive(_mutex);
        out_http_status = 500;
        out_err = "atomic_rename_failed";
        return false;
    }

    _photos.push_back(m);
    out_meta = m;
    xSemaphoreGive(_mutex);

    out_http_status = 201;
    out_err = "ok";
    return true;
}

bool PhotoStore::updateMeta(const std::string &id, const char *patch_json, size_t patch_len, PhotoMeta &out_meta, int &out_http_status)
{
    if (!isValidPhotoId(id)) {
        out_http_status = 400;
        return false;
    }
    cJSON *root = cJSON_ParseWithLength(patch_json, patch_len);
    if (!root || !cJSON_IsObject(root)) {
        if (root) cJSON_Delete(root);
        out_http_status = 400;
        return false;
    }

    xSemaphoreTake(_mutex, portMAX_DELAY);
    auto it = std::find_if(_photos.begin(), _photos.end(), [&](const PhotoMeta &p) { return p.id == id; });
    if (it == _photos.end()) {
        xSemaphoreGive(_mutex);
        cJSON_Delete(root);
        out_http_status = 404;
        return false;
    }

    setJsonStrField(root, "camera", it->camera, 48);
    setJsonStrField(root, "lens", it->lens, 64);
    setJsonStrField(root, "focal_length", it->focal_length, 16);
    setJsonStrField(root, "aperture", it->aperture, 16);
    setJsonStrField(root, "shutter", it->shutter, 16);
    setJsonStrField(root, "iso", it->iso, 16);
    setJsonStrField(root, "date", it->date, 24);
    setJsonStrField(root, "memo", it->memo, 80);
    it->has_exif_json = !it->camera.empty() || !it->lens.empty() || !it->focal_length.empty() ||
                        !it->aperture.empty() || !it->shutter.empty() || !it->iso.empty() ||
                        !it->date.empty() || !it->memo.empty();
    cJSON_Delete(root);

    std::string final_json = makeJsonPath(id);
    std::string tmp_json = final_json + ".tmp";
    std::string json_str = serializeMetaJson(*it);
    FILE *jf = std::fopen(tmp_json.c_str(), "wb");
    if (!jf) {
        xSemaphoreGive(_mutex);
        out_http_status = 500;
        return false;
    }
    size_t wr = std::fwrite(json_str.data(), 1, json_str.size(), jf);
    std::fclose(jf);
    if (wr != json_str.size() || std::rename(tmp_json.c_str(), final_json.c_str()) != 0) {
        std::remove(tmp_json.c_str());
        xSemaphoreGive(_mutex);
        out_http_status = 500;
        return false;
    }

    out_meta = *it;
    xSemaphoreGive(_mutex);
    out_http_status = 200;
    return true;
}

bool PhotoStore::deletePhoto(const std::string &id)
{
    if (!isValidPhotoId(id)) {
        return false;
    }
    xSemaphoreTake(_mutex, portMAX_DELAY);
    auto it = std::find_if(_photos.begin(), _photos.end(), [&](const PhotoMeta &p) { return p.id == id; });
    if (it == _photos.end()) {
        xSemaphoreGive(_mutex);
        return false;
    }
    std::remove(makeJpegPath(id).c_str());
    std::remove(makeJsonPath(id).c_str());
    _photos.erase(it);
    xSemaphoreGive(_mutex);
    return true;
}

bool PhotoStore::deleteOldestPhoto(void)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    if (_photos.empty()) {
        xSemaphoreGive(_mutex);
        return false;
    }
    std::string id = _photos.front().id;
    std::remove(makeJpegPath(id).c_str());
    std::remove(makeJsonPath(id).c_str());
    _photos.erase(_photos.begin());
    xSemaphoreGive(_mutex);
    ESP_LOGI(TAG, "Auto-rotated oldest photo %s", id.c_str());
    return true;
}

bool PhotoStore::hasSourceHash(const std::string &hash)
{
    PhotoMeta dummy;
    return findBySourceHash(hash, dummy);
}

bool PhotoStore::findBySourceHash(const std::string &hash, PhotoMeta &out_meta)
{
    if (hash.empty()) {
        return false;
    }
    xSemaphoreTake(_mutex, portMAX_DELAY);
    for (const auto &p : _photos) {
        if (p.source_hash == hash) {
            out_meta = p;
            xSemaphoreGive(_mutex);
            return true;
        }
    }
    xSemaphoreGive(_mutex);
    return false;
}

size_t PhotoStore::deleteAllPhotos(void)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    const size_t removed = _photos.size();
    for (const auto &p : _photos) {
        std::remove(makeJpegPath(p.id).c_str());
        std::remove(makeJsonPath(p.id).c_str());
    }
    _photos.clear();

    if (_mounted) {
        DIR *dir = opendir(PHOTOS_DIR);
        if (dir) {
            struct dirent *ent = nullptr;
            while ((ent = readdir(dir)) != nullptr) {
                if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) {
                    continue;
                }
                std::string full = std::string(PHOTOS_DIR) + "/" + ent->d_name;
                std::remove(full.c_str());
            }
            closedir(dir);
        }
    }
    xSemaphoreGive(_mutex);
    return removed;
}

AppPrefs PhotoStore::loadPrefs(void)
{
    AppPrefs p;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return p;
    }
    uint8_t ss = 0;
    if (nvs_get_u8(h, KEY_SLIDESHOW, &ss) == ESP_OK) {
        p.slideshow = (ss != 0);
    }
    uint16_t sec = 10;
    if (nvs_get_u16(h, KEY_SLIDE_SEC, &sec) == ESP_OK) {
        if (sec == 5 || sec == 10 || sec == 30 || sec == 60) {
            p.slide_sec = sec;
        }
    }
    char id_buf[16] = {};
    size_t len = sizeof(id_buf);
    if (nvs_get_str(h, KEY_LAST_ID, id_buf, &len) == ESP_OK) {
        p.last_id = id_buf;
    }
    uint8_t mm = static_cast<uint8_t>(MotionMode::AUTO);
    if (nvs_get_u8(h, KEY_MOTION_MODE, &mm) == ESP_OK && mm <= static_cast<uint8_t>(MotionMode::AUTO)) {
        p.motion_mode = static_cast<MotionMode>(mm);
    }
    nvs_close(h);
    return p;
}

void PhotoStore::savePrefs(const AppPrefs &prefs)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_u8(h, KEY_SLIDESHOW, prefs.slideshow ? 1 : 0);
    nvs_set_u16(h, KEY_SLIDE_SEC, prefs.slide_sec);
    nvs_set_str(h, KEY_LAST_ID, prefs.last_id.c_str());
    nvs_set_u8(h, KEY_MOTION_MODE, static_cast<uint8_t>(prefs.motion_mode));
    nvs_commit(h);
    nvs_close(h);
}

} // namespace photo_app
