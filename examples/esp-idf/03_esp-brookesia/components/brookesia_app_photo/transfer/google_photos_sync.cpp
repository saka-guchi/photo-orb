#include "transfer/google_photos_sync.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "orb_sys.hpp"
#include "storage/exif_parser.hpp"
#include "storage/photo_store.hpp"

namespace photo_app {

namespace {

constexpr const char *TAG = "GPhotoSync";
constexpr const char *GSYNC_TMP_PATH = "/littlefs/photos/_gsync.jpg.tmp";
constexpr size_t MAX_SYNC_PHOTOS = 100;
constexpr size_t MAX_JPEG_BYTES = 262144;
constexpr size_t EXIF_HEADER_MAX_BYTES = 131072; // 128 KB in PSRAM
constexpr const char *USER_AGENT =
    "Mozilla/5.0 (Linux; Android 14) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Mobile Safari/537.36";

uint64_t fnv1a64(const std::string &s)
{
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

std::string makeUrlHashHex(const std::string &canonical_url)
{
    char buf[20] = {};
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(fnv1a64(canonical_url)));
    return buf;
}

struct AlbumParseCtx {
    std::atomic<bool> *cancel_req = nullptr;
    std::string window;
    std::vector<std::string> urls;
};

bool isUrlDelim(char c)
{
    return c == '"' || c == '\'' || c == '\\' || c == '<' || c == '>' ||
           c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
           c == ',' || c == ']' || c == ')' || c == '}';
}

void extractUrlsFromWindow(AlbumParseCtx &ctx, bool flush_end)
{
    static constexpr const char *kPrefix = "https://lh3.googleusercontent.com/";
    static constexpr size_t kPrefixLen = 34;

    size_t pos = 0;
    while (ctx.urls.size() < MAX_SYNC_PHOTOS) {
        size_t found = ctx.window.find(kPrefix, pos);
        if (found == std::string::npos) {
            break;
        }
        size_t end = found + kPrefixLen;
        while (end < ctx.window.size() && !isUrlDelim(ctx.window[end])) {
            end++;
        }
        // If we hit the end of buffer without a delimiter and not flushing, wait for next chunk
        if (end == ctx.window.size() && !flush_end) {
            pos = found;
            break;
        }

        std::string raw = ctx.window.substr(found, end - found);
        pos = end;

        // Strip existing size/query parameters (=w..., ?...)
        size_t cut = raw.find('=');
        size_t qpos = raw.find('?');
        if (qpos != std::string::npos && (cut == std::string::npos || qpos < cut)) {
            cut = qpos;
        }
        if (cut != std::string::npos) {
            raw.resize(cut);
        }

        // Filter out avatars / icons / short system URLs
        const std::string path = raw.substr(kPrefixLen);
        if (path.size() < 36) {
            continue;
        }
        if (path.rfind("a/", 0) == 0 || path.rfind("a-/", 0) == 0 ||
            path.rfind("ogw/", 0) == 0 || path.rfind("cm/", 0) == 0 ||
            path.rfind("proxy/", 0) == 0) {
            continue;
        }

        if (std::find(ctx.urls.begin(), ctx.urls.end(), raw) == ctx.urls.end()) {
            ctx.urls.push_back(std::move(raw));
        }
    }

    if (flush_end) {
        ctx.window.clear();
        return;
    }

    // Keep only enough tail to preserve any URL straddling the chunk boundary
    constexpr size_t kKeepTail = 384;
    if (pos > 0) {
        if (pos < ctx.window.size()) {
            // Keep from `pos` (an incomplete URL match)
            ctx.window.erase(0, pos);
        } else if (ctx.window.size() > kKeepTail) {
            ctx.window.erase(0, ctx.window.size() - kKeepTail);
        }
    } else if (ctx.window.size() > kKeepTail) {
        ctx.window.erase(0, ctx.window.size() - kKeepTail);
    }
}

esp_err_t onAlbumHttpEvent(esp_http_client_event_t *evt)
{
    auto *ctx = static_cast<AlbumParseCtx *>(evt->user_data);
    if (!ctx) {
        return ESP_OK;
    }
    if (ctx->cancel_req && ctx->cancel_req->load()) {
        return ESP_FAIL;
    }
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
        ctx->window.append(static_cast<const char *>(evt->data), static_cast<size_t>(evt->data_len));
        extractUrlsFromWindow(*ctx, false);
    } else if (evt->event_id == HTTP_EVENT_ON_FINISH) {
        extractUrlsFromWindow(*ctx, true);
    }
    return ESP_OK;
}

struct JpegDlCtx {
    std::atomic<bool> *cancel_req = nullptr;
    FILE *fp = nullptr;
    size_t written = 0;
    bool overflow = false;
    bool io_err = false;
};

esp_err_t onJpegHttpEvent(esp_http_client_event_t *evt)
{
    auto *ctx = static_cast<JpegDlCtx *>(evt->user_data);
    if (!ctx) {
        return ESP_OK;
    }
    if (ctx->cancel_req && ctx->cancel_req->load()) {
        return ESP_FAIL;
    }
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
        if (!ctx->fp || ctx->overflow || ctx->io_err) {
            return ESP_FAIL;
        }
        const size_t n = static_cast<size_t>(evt->data_len);
        if (ctx->written + n > MAX_JPEG_BYTES) {
            ctx->overflow = true;
            return ESP_FAIL;
        }
        if (std::fwrite(evt->data, 1, n, ctx->fp) != n) {
            ctx->io_err = true;
            return ESP_FAIL;
        }
        ctx->written += n;
    }
    return ESP_OK;
}

bool fetchExifForBaseUrl(const std::string &base_url, uint8_t *buf, size_t cap,
                         std::atomic<bool> *cancel_req, ExifData &out_exif)
{
    out_exif = ExifData{};
    if (!buf || cap < 1024) return false;

    const std::string exif_url = base_url + "=d";
    esp_http_client_config_t cfg = {};
    cfg.url = exif_url.c_str();
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.timeout_ms = 12000;
    cfg.buffer_size = 4096;
    cfg.buffer_size_tx = 512;
    cfg.max_redirection_count = 6;
    cfg.disable_auto_redirect = true; // Handle redirects manually so we only read the final body
    cfg.user_agent = USER_AGENT;

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return false;

    esp_http_client_set_header(client, "Range", "bytes=0-131071");
    esp_http_client_set_header(client, "Accept-Encoding", "identity");

    int status = 0;
    size_t total_read = 0;
    bool ok = false;

    for (int redir = 0; redir < 6; ++redir) {
        if (cancel_req && cancel_req->load()) break;

        esp_err_t err = esp_http_client_open(client, 0);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "EXIF open failed: %s", esp_err_to_name(err));
            break;
        }

        esp_http_client_fetch_headers(client);
        status = esp_http_client_get_status_code(client);

        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            esp_http_client_close(client);
            if (esp_http_client_set_redirection(client) != ESP_OK) {
                ESP_LOGW(TAG, "EXIF redirect failed (status=%d)", status);
                break;
            }
            continue;
        }

        if (status == 200 || status == 206) {
            total_read = 0;
            while (total_read < cap) {
                if (cancel_req && cancel_req->load()) break;
                int want = static_cast<int>(std::min<size_t>(4096, cap - total_read));
                int r = esp_http_client_read(client, reinterpret_cast<char *>(buf + total_read), want);
                if (r > 0) {
                    total_read += static_cast<size_t>(r);
                    // Early-exit only once full camera + exposure + date EXIF is already parsed
                    if (total_read >= 16384 &&
                        parseExifFromHeaderBuffer(buf, total_read, out_exif) &&
                        !out_exif.camera.empty() && !out_exif.aperture.empty() &&
                        !out_exif.shutter.empty() && !out_exif.iso.empty() &&
                        !out_exif.date.empty()) {
                        ok = true;
                        break;
                    }
                } else {
                    break;
                }
            }
            esp_http_client_close(client);
            if (!ok && total_read >= 64) {
                ok = parseExifFromHeaderBuffer(buf, total_read, out_exif);
            }
        } else {
            esp_http_client_close(client);
        }
        break;
    }

    esp_http_client_cleanup(client);

    if (!ok) {
        ESP_LOGW(TAG, "EXIF not found (status=%d, read=%u B, head=%02x %02x %02x %02x)",
                 status, static_cast<unsigned>(total_read),
                 total_read > 0 ? buf[0] : 0, total_read > 1 ? buf[1] : 0,
                 total_read > 2 ? buf[2] : 0, total_read > 3 ? buf[3] : 0);
    }
    return ok;
}

std::string buildMetaJson(const ExifData &exif, const std::string &source_hash)
{
    cJSON *obj = cJSON_CreateObject();
    if (!exif.camera.empty())       cJSON_AddStringToObject(obj, "camera", exif.camera.c_str());
    if (!exif.lens.empty())         cJSON_AddStringToObject(obj, "lens", exif.lens.c_str());
    if (!exif.focal_length.empty()) cJSON_AddStringToObject(obj, "focal_length", exif.focal_length.c_str());
    if (!exif.aperture.empty())     cJSON_AddStringToObject(obj, "aperture", exif.aperture.c_str());
    if (!exif.shutter.empty())      cJSON_AddStringToObject(obj, "shutter", exif.shutter.c_str());
    if (!exif.iso.empty())          cJSON_AddStringToObject(obj, "iso", exif.iso.c_str());
    if (!exif.date.empty())         cJSON_AddStringToObject(obj, "date", exif.date.c_str());
    cJSON_AddStringToObject(obj, "memo", "Google Photos");
    if (!source_hash.empty())       cJSON_AddStringToObject(obj, "source_hash", source_hash.c_str());
    char *printed = cJSON_PrintUnformatted(obj);
    std::string res = printed ? printed : "{}";
    if (printed) cJSON_free(printed);
    cJSON_Delete(obj);
    return res;
}

} // namespace

GooglePhotosSync::GooglePhotosSync(void)
{
    _mutex = xSemaphoreCreateMutex();
}

GooglePhotosSync::~GooglePhotosSync(void)
{
    requestCancel();
    waitStopped(5000);
    if (_mutex) {
        vSemaphoreDelete(_mutex);
        _mutex = nullptr;
    }
}

SyncProgress GooglePhotosSync::getProgress(void)
{
    SyncProgress copy;
    if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        copy = _progress;
        xSemaphoreGive(_mutex);
    }
    return copy;
}

void GooglePhotosSync::updateProgress(const SyncProgress &p)
{
    if (_mutex && xSemaphoreTake(_mutex, portMAX_DELAY) == pdTRUE) {
        _progress = p;
        xSemaphoreGive(_mutex);
    }
}

bool GooglePhotosSync::start(void)
{
    if (_running.load()) {
        return false;
    }
    _cancel_req.store(false);
    _running.store(true);

    SyncProgress init_p;
    init_p.state = SyncState::CONNECTING_WIFI;
    updateProgress(init_p);

    if (xTaskCreate(syncTask, "orb_gphoto_sync", 10240, this, 3, &_task) != pdPASS) {
        _running.store(false);
        _task = nullptr;
        init_p.state = SyncState::ERROR;
        init_p.error_code = "task_fail";
        updateProgress(init_p);
        return false;
    }
    return true;
}

void GooglePhotosSync::requestCancel(void)
{
    _cancel_req.store(true);
}

void GooglePhotosSync::waitStopped(uint32_t max_wait_ms)
{
    uint32_t waited = 0;
    while (_running.load() && waited < max_wait_ms) {
        vTaskDelay(pdMS_TO_TICKS(25));
        waited += 25;
    }
}

void GooglePhotosSync::syncTask(void *arg)
{
    auto *self = static_cast<GooglePhotosSync *>(arg);
    if (self) {
        self->runSync();
        self->_task = nullptr;
        self->_running.store(false);
    }
    vTaskDelete(nullptr);
}

void GooglePhotosSync::runSync(void)
{
    SyncProgress prog;
    PhotoStore::instance().mount();

    // 1. Validate Wi-Fi credentials & Album URL
    const orb_sys::WifiStaInfo wst = orb_sys::getWifiStaInfo();
    if (!wst.connected && !wst.has_saved) {
        prog.state = SyncState::ERROR;
        prog.error_code = "no_wifi";
        updateProgress(prog);
        return;
    }

    char album_url[260] = {};
    if (!orb_sys::getGooglePhotosUrl(album_url, sizeof(album_url)) || album_url[0] == '\0') {
        prog.state = SyncState::ERROR;
        prog.error_code = "no_url";
        updateProgress(prog);
        return;
    }

    orb_sys::setPowerSaveInhibit(true);
    const bool was_connected = wst.connected;

    // 2. Connect Wi-Fi STA if not already connected
    if (!was_connected) {
        prog.state = SyncState::CONNECTING_WIFI;
        updateProgress(prog);

        char err_buf[48] = {};
        if (!orb_sys::wifiStaConnectSaved(15000, err_buf, sizeof(err_buf))) {
            orb_sys::setPowerSaveInhibit(false);
            prog.state = _cancel_req.load() ? SyncState::CANCELLED : SyncState::ERROR;
            prog.error_code = "wifi_fail";
            prog.detail = err_buf;
            updateProgress(prog);
            return;
        }
    }

    if (_cancel_req.load()) {
        if (!was_connected) orb_sys::wifiStaDisconnect();
        orb_sys::setPowerSaveInhibit(false);
        prog.state = SyncState::CANCELLED;
        updateProgress(prog);
        return;
    }

    // 3. Stream-fetch shared album HTML & extract lh3.googleusercontent.com URLs
    prog.state = SyncState::FETCHING_ALBUM;
    updateProgress(prog);

    AlbumParseCtx parse_ctx;
    parse_ctx.cancel_req = &_cancel_req;
    parse_ctx.window.reserve(4608);

    esp_http_client_config_t hcfg = {};
    hcfg.url = album_url;
    hcfg.crt_bundle_attach = esp_crt_bundle_attach;
    hcfg.timeout_ms = 20000;
    hcfg.buffer_size = 4096;
    hcfg.buffer_size_tx = 1024;
    hcfg.max_redirection_count = 6;
    hcfg.disable_auto_redirect = false;
    hcfg.user_agent = USER_AGENT;
    hcfg.event_handler = onAlbumHttpEvent;
    hcfg.user_data = &parse_ctx;

    esp_http_client_handle_t client = esp_http_client_init(&hcfg);
    if (!client) {
        if (!was_connected) orb_sys::wifiStaDisconnect();
        orb_sys::setPowerSaveInhibit(false);
        prog.state = SyncState::ERROR;
        prog.error_code = "http_init";
        updateProgress(prog);
        return;
    }

    esp_http_client_set_header(client, "Accept-Encoding", "identity");
    esp_http_client_set_header(client, "Accept", "text/html");

    esp_err_t err = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (_cancel_req.load()) {
        if (!was_connected) orb_sys::wifiStaDisconnect();
        orb_sys::setPowerSaveInhibit(false);
        prog.state = SyncState::CANCELLED;
        updateProgress(prog);
        return;
    }

    if (err != ESP_OK || status < 200 || status >= 300) {
        ESP_LOGW(TAG, "Album fetch failed: err=%s status=%d", esp_err_to_name(err), status);
        if (!was_connected) orb_sys::wifiStaDisconnect();
        orb_sys::setPowerSaveInhibit(false);
        prog.state = SyncState::ERROR;
        prog.error_code = "fetch_fail";
        char d[32] = {};
        std::snprintf(d, sizeof(d), "HTTP %d", status);
        prog.detail = d;
        updateProgress(prog);
        return;
    }

    ESP_LOGI(TAG, "Extracted %u photo URL(s) from shared album", static_cast<unsigned>(parse_ctx.urls.size()));

    if (parse_ctx.urls.empty()) {
        if (!was_connected) orb_sys::wifiStaDisconnect();
        orb_sys::setPowerSaveInhibit(false);
        prog.state = SyncState::ERROR;
        prog.error_code = "no_photos";
        updateProgress(prog);
        return;
    }

    // 4. Download each new 520x520 cropped JPEG + EXIF header (=d Range) and save to LittleFS
    prog.state = SyncState::DOWNLOADING;
    prog.total = static_cast<uint32_t>(parse_ctx.urls.size());
    prog.current = 0;
    updateProgress(prog);

    uint8_t *exif_buf = static_cast<uint8_t *>(
        heap_caps_malloc(EXIF_HEADER_MAX_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));

    for (size_t i = 0; i < parse_ctx.urls.size(); ++i) {
        if (_cancel_req.load()) {
            break;
        }
        prog.current = static_cast<uint32_t>(i + 1);
        updateProgress(prog);

        const std::string &base_url = parse_ctx.urls[i];
        const std::string hash = makeUrlHashHex(base_url);
        PhotoMeta existing;
        if (PhotoStore::instance().findBySourceHash(hash, existing)) {
            // Backfill EXIF for previously synced photos that lack EXIF fields
            const bool missing_exif = existing.camera.empty() && existing.date.empty() &&
                                      existing.focal_length.empty() && existing.aperture.empty() &&
                                      existing.iso.empty();
            if (missing_exif && exif_buf) {
                ExifData exif;
                if (fetchExifForBaseUrl(base_url, exif_buf, EXIF_HEADER_MAX_BYTES, &_cancel_req, exif)) {
                    std::string patch = buildMetaJson(exif, "");
                    PhotoMeta updated;
                    int http_st = 200;
                    PhotoStore::instance().updateMeta(existing.id, patch.data(), patch.size(), updated, http_st);
                    ESP_LOGI(TAG, "Backfilled EXIF for %s: cam='%s' date='%s'",
                             existing.id.c_str(), exif.camera.c_str(), exif.date.c_str());
                }
            }
            prog.skipped++;
            updateProgress(prog);
            continue;
        }

        const std::string dl_url = base_url + "=w520-h520-c";
        if (exif_buf) {
        heap_caps_free(exif_buf);
        exif_buf = nullptr;
    }
    std::remove(GSYNC_TMP_PATH);
        FILE *tf = std::fopen(GSYNC_TMP_PATH, "wb");
        if (!tf) {
            prog.failed++;
            continue;
        }

        JpegDlCtx dl_ctx;
        dl_ctx.cancel_req = &_cancel_req;
        dl_ctx.fp = tf;

        esp_http_client_config_t jcfg = {};
        jcfg.url = dl_url.c_str();
        jcfg.crt_bundle_attach = esp_crt_bundle_attach;
        jcfg.timeout_ms = 20000;
        jcfg.buffer_size = 4096;
        jcfg.buffer_size_tx = 512;
        jcfg.max_redirection_count = 4;
        jcfg.user_agent = USER_AGENT;
        jcfg.event_handler = onJpegHttpEvent;
        jcfg.user_data = &dl_ctx;

        esp_http_client_handle_t jclient = esp_http_client_init(&jcfg);
        if (!jclient) {
            std::fclose(tf);
            if (exif_buf) {
        heap_caps_free(exif_buf);
        exif_buf = nullptr;
    }
    std::remove(GSYNC_TMP_PATH);
            prog.failed++;
            continue;
        }

        esp_http_client_set_header(jclient, "Accept", "image/jpeg");
        esp_http_client_set_header(jclient, "Accept-Encoding", "identity");

        esp_err_t jerr = esp_http_client_perform(jclient);
        const int jstatus = esp_http_client_get_status_code(jclient);
        esp_http_client_cleanup(jclient);
        std::fclose(tf);

        if (_cancel_req.load()) {
            if (exif_buf) {
        heap_caps_free(exif_buf);
        exif_buf = nullptr;
    }
    std::remove(GSYNC_TMP_PATH);
            break;
        }

        if (jerr != ESP_OK || jstatus != 200 || dl_ctx.written == 0 || dl_ctx.overflow || dl_ctx.io_err) {
            ESP_LOGW(TAG, "Photo %u download failed (err=%s, status=%d, bytes=%u)",
                     static_cast<unsigned>(i + 1), esp_err_to_name(jerr), jstatus,
                     static_cast<unsigned>(dl_ctx.written));
            if (exif_buf) {
        heap_caps_free(exif_buf);
        exif_buf = nullptr;
    }
    std::remove(GSYNC_TMP_PATH);
            prog.failed++;
            updateProgress(prog);
            continue;
        }

        // Auto-rotate oldest photos if at max count or low free space
        for (int rot = 0; rot < 5; ++rot) {
            StorageInfo st = PhotoStore::instance().getStorageInfo();
            if (st.photo_count == 0) break;
            if (st.photo_count >= PhotoStore::MAX_PHOTOS ||
                st.free_bytes < dl_ctx.written + 65536 + PhotoStore::RESERVE_BYTES) {
                if (!PhotoStore::instance().deleteOldestPhoto()) {
                    break;
                }
            } else {
                break;
            }
        }

        ExifData exif;
        if (exif_buf && !_cancel_req.load()) {
            if (fetchExifForBaseUrl(base_url, exif_buf, EXIF_HEADER_MAX_BYTES, &_cancel_req, exif)) {
                ESP_LOGI(TAG, "Photo %u EXIF: cam='%s' lens='%s' %s %s %s %s %s",
                         static_cast<unsigned>(i + 1), exif.camera.c_str(), exif.lens.c_str(),
                         exif.focal_length.c_str(), exif.aperture.c_str(), exif.shutter.c_str(),
                         exif.iso.c_str(), exif.date.c_str());
            }
        }
        if (_cancel_req.load()) {
            std::remove(GSYNC_TMP_PATH);
            break;
        }

        std::string meta_json = buildMetaJson(exif, hash);

        PhotoMeta saved;
        int http_st = 500;
        std::string save_err;
        if (PhotoStore::instance().saveFromTmpJpeg(
                GSYNC_TMP_PATH, meta_json.data(), meta_json.size(), saved, http_st, save_err)) {
            prog.added++;
            prog.last_saved_id = saved.id;
            ESP_LOGI(TAG, "Synced photo %u/%u -> id=%s (%u B)",
                     static_cast<unsigned>(i + 1), static_cast<unsigned>(parse_ctx.urls.size()),
                     saved.id.c_str(), static_cast<unsigned>(saved.jpeg_bytes));
        } else {
            ESP_LOGW(TAG, "Photo %u save rejected: %s (http=%d)",
                     static_cast<unsigned>(i + 1), save_err.c_str(), http_st);
            if (exif_buf) {
        heap_caps_free(exif_buf);
        exif_buf = nullptr;
    }
    std::remove(GSYNC_TMP_PATH);
            prog.failed++;
        }
        updateProgress(prog);
    }

    if (exif_buf) {
        heap_caps_free(exif_buf);
        exif_buf = nullptr;
    }
    std::remove(GSYNC_TMP_PATH);
    if (!was_connected) {
        orb_sys::wifiStaDisconnect();
    }
    orb_sys::setPowerSaveInhibit(false);

    prog.state = _cancel_req.load() ? SyncState::CANCELLED : SyncState::DONE;
    updateProgress(prog);
    ESP_LOGI(TAG, "Sync finished: added=%u skipped=%u failed=%u",
             static_cast<unsigned>(prog.added), static_cast<unsigned>(prog.skipped),
             static_cast<unsigned>(prog.failed));
}

} // namespace photo_app
