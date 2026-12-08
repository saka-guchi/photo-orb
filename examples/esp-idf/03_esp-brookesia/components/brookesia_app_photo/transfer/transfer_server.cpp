#include "transfer/transfer_server.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sys/time.h>
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_wifi.h"
#include "lwip/sockets.h"
#include "lvgl.h"
#include "orb_sys.hpp"
#include "storage/photo_store.hpp"

extern const uint8_t _binary_uploader_html_gz_start[] asm("_binary_uploader_html_gz_start");
extern const uint8_t _binary_uploader_html_gz_end[] asm("_binary_uploader_html_gz_end");

namespace photo_app {

namespace {

constexpr const char *TAG = "TransferSrv";
constexpr const char *UPLOAD_TMP_PATH = "/littlefs/photos/_upload.jpg.tmp";
constexpr size_t MAX_JPEG_BYTES = 262144;
constexpr size_t MAX_META_BYTES = 2048;
constexpr size_t MAX_PORB_FRAME = 8 + MAX_META_BYTES + MAX_JPEG_BYTES;

void asyncNotifyTrampoline(void *arg)
{
    auto *fn_pair = static_cast<std::pair<TransferServer::NotifyCb, void *> *>(arg);
    if (fn_pair) {
        if (fn_pair->first) {
            fn_pair->first(fn_pair->second);
        }
        delete fn_pair;
    }
}

} // namespace

TransferServer::TransferServer(void)
{
    _state_mutex = xSemaphoreCreateMutex();
    _upload_mutex = xSemaphoreCreateMutex();
}

TransferServer::~TransferServer(void)
{
    stop();
    if (_state_mutex) {
        vSemaphoreDelete(_state_mutex);
        _state_mutex = nullptr;
    }
    if (_upload_mutex) {
        vSemaphoreDelete(_upload_mutex);
        _upload_mutex = nullptr;
    }
}

void TransferServer::notifyUiAsync(bool stop_req)
{
    NotifyCb cb = stop_req ? _on_stop_requested : _on_state_changed;
    if (!cb) {
        return;
    }
    auto *ctx = new (std::nothrow) std::pair<NotifyCb, void *>(cb, _user_data);
    if (ctx) {
        if (lv_async_call(asyncNotifyTrampoline, ctx) != LV_RES_OK) {
            delete ctx;
        }
    }
}

void TransferServer::setLiveState(const char *status_text)
{
    xSemaphoreTake(_state_mutex, portMAX_DELAY);
    _status_text = status_text ? status_text : "";
    xSemaphoreGive(_state_mutex);
    notifyUiAsync(false);
}

void TransferServer::onWifiEvent(void *arg, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)base;
    (void)event_data;
    auto *self = static_cast<TransferServer *>(arg);
    if (!self || !self->_running) {
        return;
    }
    if (event_id == WIFI_EVENT_AP_STACONNECTED) {
        xSemaphoreTake(self->_state_mutex, portMAX_DELAY);
        self->_sta_count++;
        if (!self->_receiving && !self->_auth.isAuthenticated()) {
            self->_status_text = "Device Connected - Enter Code";
        }
        xSemaphoreGive(self->_state_mutex);
        self->notifyUiAsync(false);
    } else if (event_id == WIFI_EVENT_AP_STADISCONNECTED) {
        xSemaphoreTake(self->_state_mutex, portMAX_DELAY);
        if (self->_sta_count > 0) {
            self->_sta_count--;
        }
        if (self->_sta_count == 0 && !self->_receiving) {
            self->_status_text = self->_auth.isAuthenticated() ? "Authenticated" : "Waiting for Wi-Fi...";
        }
        xSemaphoreGive(self->_state_mutex);
        self->notifyUiAsync(false);
    }
}

bool TransferServer::start(NotifyCb on_state_changed, NotifyCb on_stop_requested, void *user_data)
{
    if (_running) {
        return true;
    }

    _on_state_changed = on_state_changed;
    _on_stop_requested = on_stop_requested;
    _user_data = user_data;
    _sta_count = 0;
    _receiving = false;
    _stop_requested = false;
    _last_error.clear();

    orb_sys::initNvsOnce();
    PhotoStore::instance().mount();

    // Ensure any active Wi-Fi STA session is cleanly released before starting SoftAP
    orb_sys::wifiStaDisconnect();

    ESP_LOGI(TAG, "Heap before Wi-Fi start: INT=%u (max %u) DMA=%u (max %u)",
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DMA)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)));

    esp_err_t ret = esp_netif_init();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_netif_init failed: %s", esp_err_to_name(ret));
        _last_error = "Netif init error";
        return false;
    }
    ret = esp_event_loop_create_default();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_event_loop_create_default failed: %s", esp_err_to_name(ret));
        _last_error = "Event loop error";
        return false;
    }

    uint8_t mac[6] = {};
    if (esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP) != ESP_OK) {
        esp_efuse_mac_get_default(mac);
    }
    char ssid_buf[24] = {};
    std::snprintf(ssid_buf, sizeof(ssid_buf), "PhotoOrb-%02X%02X", mac[4], mac[5]);
    _ssid = ssid_buf;

    _ap_netif = esp_netif_create_default_wifi_ap();
    if (!_ap_netif) {
        ESP_LOGE(TAG, "esp_netif_create_default_wifi_ap failed");
        _last_error = "AP netif error";
        stop();
        return false;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ret = esp_wifi_init(&cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_init failed: %s", esp_err_to_name(ret));
        _last_error = (ret == ESP_ERR_NO_MEM) ? "Wi-Fi out of RAM" : "Wi-Fi init error";
        stop();
        return false;
    }
    _wifi_inited = true;

    ret = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &TransferServer::onWifiEvent, this, &_wifi_evt_inst);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Register Wi-Fi event failed: %s", esp_err_to_name(ret));
        _last_error = "Wi-Fi event error";
        stop();
        return false;
    }

    wifi_config_t ap_cfg = {};
    std::snprintf(reinterpret_cast<char *>(ap_cfg.ap.ssid), sizeof(ap_cfg.ap.ssid), "%s", _ssid.c_str());
    ap_cfg.ap.ssid_len = static_cast<uint8_t>(_ssid.size());
    ap_cfg.ap.channel = 1;
    ap_cfg.ap.authmode = WIFI_AUTH_OPEN;
    ap_cfg.ap.max_connection = 2;
    ap_cfg.ap.pmf_cfg.required = false;

    ret = esp_wifi_set_mode(WIFI_MODE_AP);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_set_mode(AP) failed: %s", esp_err_to_name(ret));
        _last_error = "SoftAP mode error";
        stop();
        return false;
    }
    ret = esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_set_config(AP) failed: %s", esp_err_to_name(ret));
        _last_error = "SoftAP config error";
        stop();
        return false;
    }
    ret = esp_wifi_start();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_start failed: %s", esp_err_to_name(ret));
        _last_error = (ret == ESP_ERR_NO_MEM) ? "SoftAP out of RAM" : "SoftAP start error";
        stop();
        return false;
    }

    // Advertise RFC 8910 DHCP Option 114 (Captive Portal API URI) so iOS 14+ immediately opens CNA
    {
        static char s_capport_uri[] = "http://192.168.4.1/capport";
        esp_netif_dhcps_stop(_ap_netif);
        esp_err_t opt_ret = esp_netif_dhcps_option(
            _ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_CAPTIVEPORTAL_URI,
            s_capport_uri, std::strlen(s_capport_uri));
        if (opt_ret != ESP_OK) {
            ESP_LOGW(TAG, "DHCP Option 114 set failed: %s", esp_err_to_name(opt_ret));
        }
        esp_netif_dhcps_start(_ap_netif);
    }

    _auth.resetAndStart();

    httpd_config_t hcfg = HTTPD_DEFAULT_CONFIG();
    hcfg.uri_match_fn = httpd_uri_match_wildcard;
    hcfg.max_uri_handlers = 20;
    hcfg.stack_size = 8192;
    hcfg.lru_purge_enable = true;

    ret = httpd_start(&_httpd, &hcfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(ret));
        _last_error = (ret == ESP_ERR_NO_MEM) ? "HTTP out of RAM" : "HTTP server error";
        stop();
        return false;
    }

    const httpd_uri_t uris[] = {
        { .uri = "/", .method = HTTP_GET, .handler = handleRoot, .user_ctx = this },
        { .uri = "/capport", .method = HTTP_GET, .handler = handleCapportApi, .user_ctx = this },
        { .uri = "/hotspot-detect.html", .method = HTTP_GET, .handler = handleCaptiveProbe, .user_ctx = this },
        { .uri = "/library/test/success.html", .method = HTTP_GET, .handler = handleCaptiveProbe, .user_ctx = this },
        { .uri = "/generate_204", .method = HTTP_GET, .handler = handleCaptiveProbe, .user_ctx = this },
        { .uri = "/gen_204", .method = HTTP_GET, .handler = handleCaptiveProbe, .user_ctx = this },
        { .uri = "/connecttest.txt", .method = HTTP_GET, .handler = handleCaptiveProbe, .user_ctx = this },
        { .uri = "/ncsi.txt", .method = HTTP_GET, .handler = handleCaptiveProbe, .user_ctx = this },
        { .uri = "/api/status", .method = HTTP_GET, .handler = handleStatus, .user_ctx = this },
        { .uri = "/api/auth", .method = HTTP_POST, .handler = handleAuth, .user_ctx = this },
        { .uri = "/api/photos", .method = HTTP_GET, .handler = handleListPhotos, .user_ctx = this },
        { .uri = "/api/photos", .method = HTTP_POST, .handler = handleUploadPhoto, .user_ctx = this },
        { .uri = "/api/photos/*", .method = HTTP_GET, .handler = handlePhotoGetWildcard, .user_ctx = this },
        { .uri = "/api/photos/*", .method = HTTP_PUT, .handler = handlePhotoPutWildcard, .user_ctx = this },
        { .uri = "/api/photos/*", .method = HTTP_DELETE, .handler = handlePhotoDeleteWildcard, .user_ctx = this },
        { .uri = "/api/album-url", .method = HTTP_GET, .handler = handleGetAlbumUrl, .user_ctx = this },
        { .uri = "/api/album-url", .method = HTTP_POST, .handler = handlePostAlbumUrl, .user_ctx = this },
        { .uri = "/api/transfer/stop", .method = HTTP_POST, .handler = handleStopTransfer, .user_ctx = this },
    };
    for (const auto &u : uris) {
        httpd_register_uri_handler(_httpd, &u);
    }
    httpd_register_err_handler(_httpd, HTTPD_404_NOT_FOUND, handleCaptiveRedirect);

    _dns_stop = false;
    if (xTaskCreate(dnsServerTask, "orb_dns_srv", 3072, this, 3, &_dns_task) != pdPASS) {
        ESP_LOGW(TAG, "dnsServerTask create failed (continuing without captive DNS)");
        _dns_task = nullptr;
    }

    _running = true;
    xSemaphoreTake(_state_mutex, portMAX_DELAY);
    _status_text = "Waiting for Wi-Fi...";
    xSemaphoreGive(_state_mutex);

    std::string wifi_desc = "AP: " + _ssid;
    orb_sys::setPowerSaveInhibit(true);
    orb_sys::setWifiStatus(esp_brookesia::systems::phone::StatusBar::WifiState::SIGNAL_3, wifi_desc.c_str());

    ESP_LOGI(TAG, "TransferServer started: SSID=%s, code=%s (Heap after: INT=%u DMA=%u)",
             _ssid.c_str(), _auth.getCode().c_str(),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DMA)));
    return true;
}

void TransferServer::stop(void)
{
    _running = false;
    _dns_stop = true;
    for (int i = 0; i < 30 && _dns_task != nullptr; ++i) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    if (_httpd) {
        httpd_stop(_httpd);
        _httpd = nullptr;
    }

    _auth.clear();

    if (_wifi_inited) {
        esp_wifi_stop();
    }
    if (_wifi_evt_inst) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, _wifi_evt_inst);
        _wifi_evt_inst = nullptr;
    }
    if (_wifi_inited) {
        esp_wifi_deinit();
        _wifi_inited = false;
    }
    if (_ap_netif) {
        esp_netif_destroy_default_wifi(_ap_netif);
        _ap_netif = nullptr;
    }

    std::remove(UPLOAD_TMP_PATH);
    PhotoStore::instance().sweepTmpFiles();

    orb_sys::setPowerSaveInhibit(false);
    orb_sys::setWifiStatus(esp_brookesia::systems::phone::StatusBar::WifiState::DISCONNECTED, "Off (Idle)");
    ESP_LOGI(TAG, "TransferServer stopped cleanly");
}

TransferUiState TransferServer::getUiState(void)
{
    TransferUiState st;
    st.active = _running;
    if (!_running) {
        return st;
    }
    int retry = 0;
    bool locked = _auth.isLocked(retry);
    xSemaphoreTake(_state_mutex, portMAX_DELAY);
    st.sta_connected = (_sta_count > 0);
    st.ssid = _ssid;
    st.code = _auth.getCode();
    st.stop_requested = _stop_requested;
    if (locked) {
        char buf[32] = {};
        std::snprintf(buf, sizeof(buf), "Locked (%ds)", retry);
        st.status_text = buf;
    } else {
        st.status_text = _status_text;
    }
    xSemaphoreGive(_state_mutex);
    return st;
}

bool TransferServer::tick(void)
{
    if (!_running) {
        return false;
    }
    bool inactivity_expired = false;
    bool code_regen = _auth.tick(inactivity_expired);
    if (code_regen) {
        setLiveState(_sta_count > 0 ? "Device Connected - Enter Code" : "Waiting for Wi-Fi...");
    }
    return inactivity_expired;
}

esp_err_t TransferServer::sendJson(httpd_req_t *req, const char *status, const std::string &json)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json.data(), static_cast<ssize_t>(json.size()));
}

bool TransferServer::recvExact(httpd_req_t *req, void *buf, size_t len)
{
    uint8_t *p = static_cast<uint8_t *>(buf);
    size_t got = 0;
    while (got < len) {
        int r = httpd_req_recv(req, reinterpret_cast<char *>(p + got), len - got);
        if (r > 0) {
            got += static_cast<size_t>(r);
        } else if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        } else {
            return false;
        }
    }
    return true;
}

bool TransferServer::checkAuthHeader(httpd_req_t *req)
{
    char tok[64] = {};
    if (httpd_req_get_hdr_value_str(req, "X-Auth-Token", tok, sizeof(tok)) != ESP_OK) {
        return false;
    }
    return _auth.validateToken(tok);
}

esp_err_t TransferServer::handleRoot(httpd_req_t *req)
{
    // Force 302 redirect when accessed via any captive-portal probe host (e.g. Host: captive.apple.com)
    char host[96] = {};
    if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) == ESP_OK && host[0] != '\0') {
        if (std::strcmp(host, "192.168.4.1") != 0 && std::strcmp(host, "192.168.4.1:80") != 0) {
            return handleCaptiveProbe(req);
        }
    }

    const size_t gz_len = static_cast<size_t>(_binary_uploader_html_gz_end - _binary_uploader_html_gz_start);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, reinterpret_cast<const char *>(_binary_uploader_html_gz_start), static_cast<ssize_t>(gz_len));
}

esp_err_t TransferServer::handleStatus(httpd_req_t *req)
{
    auto *self = static_cast<TransferServer *>(req->user_ctx);
    int retry = 0;
    bool locked = self->_auth.isLocked(retry);
    bool authed = self->checkAuthHeader(req);
    StorageInfo st = PhotoStore::instance().getStorageInfo();

    cJSON *obj = cJSON_CreateObject();
    cJSON_AddStringToObject(obj, "device", "PhotoOrb");
    cJSON_AddStringToObject(obj, "ssid", self->_ssid.c_str());
    cJSON_AddBoolToObject(obj, "authenticated", authed);
    cJSON_AddBoolToObject(obj, "locked", locked);
    cJSON_AddNumberToObject(obj, "retry_after_sec", retry);
    cJSON_AddNumberToObject(obj, "photo_count", static_cast<double>(st.photo_count));
    cJSON_AddNumberToObject(obj, "max_photos", static_cast<double>(st.max_photos));
    cJSON_AddNumberToObject(obj, "free_bytes", static_cast<double>(st.free_bytes));
    cJSON_AddNumberToObject(obj, "total_bytes", static_cast<double>(st.total_bytes));

    char *printed = cJSON_PrintUnformatted(obj);
    std::string body = printed ? printed : "{}";
    if (printed) cJSON_free(printed);
    cJSON_Delete(obj);

    return sendJson(req, "200 OK", body);
}

esp_err_t TransferServer::handleAuth(httpd_req_t *req)
{
    auto *self = static_cast<TransferServer *>(req->user_ctx);
    if (req->content_len <= 0 || req->content_len > 256) {
        return sendJson(req, "400 Bad Request", "{\"error\":\"bad_request\"}");
    }
    char buf[257] = {};
    if (!recvExact(req, buf, req->content_len)) {
        return sendJson(req, "400 Bad Request", "{\"error\":\"recv_failed\"}");
    }

    cJSON *root = cJSON_ParseWithLength(buf, req->content_len);
    cJSON *code_item = root ? cJSON_GetObjectItemCaseSensitive(root, "code") : nullptr;
    std::string code_str = (cJSON_IsString(code_item) && code_item->valuestring) ? code_item->valuestring : "";

    cJSON *epoch_item = root ? cJSON_GetObjectItemCaseSensitive(root, "client_epoch") : nullptr;
    cJSON *tz_item = root ? cJSON_GetObjectItemCaseSensitive(root, "tz_offset_min") : nullptr;
    const bool has_epoch = cJSON_IsNumber(epoch_item) && epoch_item->valuedouble > 1700000000.0;
    const double client_epoch = has_epoch ? epoch_item->valuedouble : 0.0;
    int tz_min = cJSON_IsNumber(tz_item) ? static_cast<int>(tz_item->valuedouble) : 0;
    if (tz_min < -720) tz_min = -720;
    if (tz_min > 840) tz_min = 840;

    if (root) cJSON_Delete(root);

    std::string token;
    int rem = 0;
    int retry = 0;
    AuthVerifyResult res = self->_auth.verifyCode(code_str.c_str(), token, rem, retry);

    if (res == AuthVerifyResult::INVALID_FORMAT) {
        return sendJson(req, "400 Bad Request", "{\"error\":\"invalid_format\"}");
    }
    if (res == AuthVerifyResult::LOCKED) {
        char resp[96] = {};
        std::snprintf(resp, sizeof(resp), "{\"error\":\"locked\",\"retry_after_sec\":%d}", retry);
        self->notifyUiAsync(false);
        return sendJson(req, "429 Too Many Requests", resp);
    }
    if (res == AuthVerifyResult::INVALID_CODE) {
        char resp[96] = {};
        std::snprintf(resp, sizeof(resp), "{\"error\":\"invalid_code\",\"attempts_remaining\":%d}", rem);
        return sendJson(req, "401 Unauthorized", resp);
    }

    if (has_epoch) {
        struct timeval tv = {
            .tv_sec = static_cast<time_t>(client_epoch) + static_cast<time_t>(tz_min) * 60,
            .tv_usec = 0,
        };
        settimeofday(&tv, nullptr);
    }

    self->setLiveState("Authenticated");
    char resp[128] = {};
    std::snprintf(resp, sizeof(resp), "{\"token\":\"%s\",\"expires_in_sec\":%d}", token.c_str(), AuthSession::TOKEN_TTL_SEC);
    return sendJson(req, "200 OK", resp);
}

esp_err_t TransferServer::handleListPhotos(httpd_req_t *req)
{
    auto *self = static_cast<TransferServer *>(req->user_ctx);
    if (!self->checkAuthHeader(req)) {
        return sendJson(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }

    std::vector<PhotoMeta> list = PhotoStore::instance().listPhotos();
    StorageInfo st = PhotoStore::instance().getStorageInfo();

    std::string out = "{\"photos\":[";
    for (size_t i = 0; i < list.size(); ++i) {
        if (i > 0) out.push_back(',');
        out += PhotoStore::serializeMetaJson(list[i]);
    }
    char tail[192] = {};
    std::snprintf(
        tail, sizeof(tail),
        "],\"photo_count\":%u,\"max_photos\":%u,\"free_bytes\":%u,\"total_bytes\":%u}",
        static_cast<unsigned>(st.photo_count),
        static_cast<unsigned>(st.max_photos),
        static_cast<unsigned>(st.free_bytes),
        static_cast<unsigned>(st.total_bytes)
    );
    out += tail;
    return sendJson(req, "200 OK", out);
}

esp_err_t TransferServer::handleUploadPhoto(httpd_req_t *req)
{
    auto *self = static_cast<TransferServer *>(req->user_ctx);
    if (!self->checkAuthHeader(req)) {
        return sendJson(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }

    if (req->content_len <= 10 || req->content_len > MAX_PORB_FRAME) {
        return sendJson(req, req->content_len > MAX_PORB_FRAME ? "413 Payload Too Large" : "400 Bad Request",
                        "{\"error\":\"invalid_payload_size\"}");
    }

    xSemaphoreTake(self->_upload_mutex, portMAX_DELAY);
    xSemaphoreTake(self->_state_mutex, portMAX_DELAY);
    self->_receiving = true;
    self->_status_text = "Receiving Photo...";
    xSemaphoreGive(self->_state_mutex);
    self->notifyUiAsync(false);

    uint8_t hdr[8] = {};
    if (!recvExact(req, hdr, sizeof(hdr)) || std::memcmp(hdr, "PORB", 4) != 0) {
        xSemaphoreTake(self->_state_mutex, portMAX_DELAY);
        self->_receiving = false;
        self->_status_text = "Authenticated";
        xSemaphoreGive(self->_state_mutex);
        self->notifyUiAsync(false);
        xSemaphoreGive(self->_upload_mutex);
        return sendJson(req, "400 Bad Request", "{\"error\":\"invalid_magic\"}");
    }

    uint32_t meta_len = static_cast<uint32_t>(hdr[4]) |
                        (static_cast<uint32_t>(hdr[5]) << 8) |
                        (static_cast<uint32_t>(hdr[6]) << 16) |
                        (static_cast<uint32_t>(hdr[7]) << 24);
    if (meta_len < 2 || meta_len > MAX_META_BYTES || 8 + meta_len >= req->content_len) {
        xSemaphoreTake(self->_state_mutex, portMAX_DELAY);
        self->_receiving = false;
        self->_status_text = "Authenticated";
        xSemaphoreGive(self->_state_mutex);
        self->notifyUiAsync(false);
        xSemaphoreGive(self->_upload_mutex);
        return sendJson(req, "400 Bad Request", "{\"error\":\"invalid_meta_len\"}");
    }

    std::string meta_buf(meta_len, '\0');
    if (!recvExact(req, &meta_buf[0], meta_len)) {
        xSemaphoreTake(self->_state_mutex, portMAX_DELAY);
        self->_receiving = false;
        self->_status_text = "Authenticated";
        xSemaphoreGive(self->_state_mutex);
        self->notifyUiAsync(false);
        xSemaphoreGive(self->_upload_mutex);
        return sendJson(req, "400 Bad Request", "{\"error\":\"meta_recv_failed\"}");
    }

    const size_t jpeg_len = req->content_len - 8 - meta_len;
    if (jpeg_len == 0 || jpeg_len > MAX_JPEG_BYTES) {
        xSemaphoreTake(self->_state_mutex, portMAX_DELAY);
        self->_receiving = false;
        self->_status_text = "Authenticated";
        xSemaphoreGive(self->_state_mutex);
        self->notifyUiAsync(false);
        xSemaphoreGive(self->_upload_mutex);
        return sendJson(req, "413 Payload Too Large", "{\"error\":\"jpeg_too_large\"}");
    }

    std::remove(UPLOAD_TMP_PATH);
    FILE *tf = std::fopen(UPLOAD_TMP_PATH, "wb");
    uint8_t *chunk = static_cast<uint8_t *>(heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!chunk) {
        chunk = static_cast<uint8_t *>(std::malloc(4096));
    }
    if (!tf || !chunk) {
        if (tf) std::fclose(tf);
        if (chunk) std::free(chunk);
        std::remove(UPLOAD_TMP_PATH);
        xSemaphoreTake(self->_state_mutex, portMAX_DELAY);
        self->_receiving = false;
        self->_status_text = "Authenticated";
        xSemaphoreGive(self->_state_mutex);
        self->notifyUiAsync(false);
        xSemaphoreGive(self->_upload_mutex);
        return sendJson(req, "500 Internal Server Error", "{\"error\":\"io_alloc_failed\"}");
    }

    size_t remain = jpeg_len;
    bool write_ok = true;
    while (remain > 0) {
        size_t want = std::min<size_t>(4096, remain);
        if (!recvExact(req, chunk, want)) {
            write_ok = false;
            break;
        }
        if (std::fwrite(chunk, 1, want, tf) != want) {
            write_ok = false;
            break;
        }
        remain -= want;
        self->_auth.touchActivity();
    }
    std::fclose(tf);
    std::free(chunk);

    if (!write_ok) {
        std::remove(UPLOAD_TMP_PATH);
        xSemaphoreTake(self->_state_mutex, portMAX_DELAY);
        self->_receiving = false;
        self->_status_text = "Authenticated";
        xSemaphoreGive(self->_state_mutex);
        self->notifyUiAsync(false);
        xSemaphoreGive(self->_upload_mutex);
        return sendJson(req, "400 Bad Request", "{\"error\":\"upload_aborted\"}");
    }

    PhotoMeta saved;
    int http_code = 500;
    std::string err_msg;
    bool ok = PhotoStore::instance().saveFromTmpJpeg(UPLOAD_TMP_PATH, meta_buf.data(), meta_buf.size(), saved, http_code, err_msg);

    xSemaphoreTake(self->_state_mutex, portMAX_DELAY);
    self->_receiving = false;
    self->_status_text = "Authenticated";
    xSemaphoreGive(self->_state_mutex);
    self->notifyUiAsync(false);
    xSemaphoreGive(self->_upload_mutex);

    if (!ok) {
        const char *st_str = (http_code == 507) ? "507 Insufficient Storage" :
                             (http_code == 400) ? "400 Bad Request" : "500 Internal Server Error";
        return sendJson(req, st_str, "{\"error\":\"" + err_msg + "\"}");
    }

    return sendJson(req, "201 Created", PhotoStore::serializeMetaJson(saved));
}

esp_err_t TransferServer::handlePhotoGetWildcard(httpd_req_t *req)
{
    auto *self = static_cast<TransferServer *>(req->user_ctx);
    if (!self->checkAuthHeader(req)) {
        return sendJson(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }

    std::string uri(req->uri);
    const std::string prefix = "/api/photos/";
    const std::string suffix = "/image";
    if (uri.size() <= prefix.size() + suffix.size() ||
        uri.compare(0, prefix.size(), prefix) != 0 ||
        uri.compare(uri.size() - suffix.size(), suffix.size(), suffix) != 0) {
        return sendJson(req, "404 Not Found", "{\"error\":\"not_found\"}");
    }
    std::string id = uri.substr(prefix.size(), uri.size() - prefix.size() - suffix.size());
    if (!PhotoStore::isValidPhotoId(id)) {
        return sendJson(req, "400 Bad Request", "{\"error\":\"invalid_id\"}");
    }

    PhotoMeta meta;
    if (!PhotoStore::instance().getPhotoById(id, meta)) {
        return sendJson(req, "404 Not Found", "{\"error\":\"not_found\"}");
    }

    std::string path = PhotoStore::makeJpegPath(id);
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) {
        return sendJson(req, "404 Not Found", "{\"error\":\"not_found\"}");
    }

    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");

    uint8_t *buf = static_cast<uint8_t *>(heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!buf) buf = static_cast<uint8_t *>(std::malloc(4096));
    if (!buf) {
        std::fclose(f);
        return httpd_resp_send_500(req);
    }

    while (true) {
        size_t n = std::fread(buf, 1, 4096, f);
        if (n > 0) {
            if (httpd_resp_send_chunk(req, reinterpret_cast<const char *>(buf), static_cast<ssize_t>(n)) != ESP_OK) {
                std::fclose(f);
                std::free(buf);
                return ESP_FAIL;
            }
        }
        if (n < 4096) {
            break;
        }
    }
    std::fclose(f);
    std::free(buf);
    return httpd_resp_send_chunk(req, nullptr, 0);
}

esp_err_t TransferServer::handlePhotoPutWildcard(httpd_req_t *req)
{
    auto *self = static_cast<TransferServer *>(req->user_ctx);
    if (!self->checkAuthHeader(req)) {
        return sendJson(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }

    std::string uri(req->uri);
    const std::string prefix = "/api/photos/";
    const std::string suffix = "/meta";
    if (uri.size() <= prefix.size() + suffix.size() ||
        uri.compare(0, prefix.size(), prefix) != 0 ||
        uri.compare(uri.size() - suffix.size(), suffix.size(), suffix) != 0) {
        return sendJson(req, "404 Not Found", "{\"error\":\"not_found\"}");
    }
    std::string id = uri.substr(prefix.size(), uri.size() - prefix.size() - suffix.size());
    if (!PhotoStore::isValidPhotoId(id)) {
        return sendJson(req, "400 Bad Request", "{\"error\":\"invalid_id\"}");
    }

    if (req->content_len <= 0 || req->content_len > MAX_META_BYTES) {
        return sendJson(req, "400 Bad Request", "{\"error\":\"bad_request\"}");
    }
    std::string body(req->content_len, '\0');
    if (!recvExact(req, &body[0], req->content_len)) {
        return sendJson(req, "400 Bad Request", "{\"error\":\"recv_failed\"}");
    }

    PhotoMeta updated;
    int http_code = 500;
    if (!PhotoStore::instance().updateMeta(id, body.data(), body.size(), updated, http_code)) {
        const char *st_str = (http_code == 404) ? "404 Not Found" :
                             (http_code == 400) ? "400 Bad Request" : "500 Internal Server Error";
        return sendJson(req, st_str, "{\"error\":\"update_failed\"}");
    }
    return sendJson(req, "200 OK", PhotoStore::serializeMetaJson(updated));
}

esp_err_t TransferServer::handlePhotoDeleteWildcard(httpd_req_t *req)
{
    auto *self = static_cast<TransferServer *>(req->user_ctx);
    if (!self->checkAuthHeader(req)) {
        return sendJson(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }

    std::string uri(req->uri);
    const std::string prefix = "/api/photos/";
    if (uri.size() <= prefix.size() || uri.compare(0, prefix.size(), prefix) != 0) {
        return sendJson(req, "404 Not Found", "{\"error\":\"not_found\"}");
    }
    std::string id = uri.substr(prefix.size());
    if (!PhotoStore::isValidPhotoId(id)) {
        return sendJson(req, "400 Bad Request", "{\"error\":\"invalid_id\"}");
    }

    if (!PhotoStore::instance().deletePhoto(id)) {
        return sendJson(req, "404 Not Found", "{\"error\":\"not_found\"}");
    }
    self->notifyUiAsync(false);

    char resp[96] = {};
    std::snprintf(resp, sizeof(resp), "{\"deleted\":\"%s\",\"photo_count\":%u}",
                  id.c_str(), static_cast<unsigned>(PhotoStore::instance().count()));
    return sendJson(req, "200 OK", resp);
}

esp_err_t TransferServer::handleStopTransfer(httpd_req_t *req)
{
    auto *self = static_cast<TransferServer *>(req->user_ctx);
    if (!self->checkAuthHeader(req)) {
        return sendJson(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }

    xSemaphoreTake(self->_state_mutex, portMAX_DELAY);
    self->_stop_requested = true;
    xSemaphoreGive(self->_state_mutex);

    esp_err_t res = sendJson(req, "200 OK", "{\"stopping\":true}");
    self->notifyUiAsync(true);
    return res;
}

esp_err_t TransferServer::handleGetAlbumUrl(httpd_req_t *req)
{
    auto *self = static_cast<TransferServer *>(req->user_ctx);
    if (!self->checkAuthHeader(req)) {
        return sendJson(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }

    char url_buf[260] = {};
    orb_sys::getGooglePhotosUrl(url_buf, sizeof(url_buf));

    cJSON *obj = cJSON_CreateObject();
    cJSON_AddStringToObject(obj, "url", url_buf);
    cJSON_AddBoolToObject(obj, "has_default", orb_sys::hasDefaultGooglePhotosUrl());
    char *printed = cJSON_PrintUnformatted(obj);
    std::string body = printed ? printed : "{}";
    if (printed) cJSON_free(printed);
    cJSON_Delete(obj);

    return sendJson(req, "200 OK", body);
}

esp_err_t TransferServer::handlePostAlbumUrl(httpd_req_t *req)
{
    auto *self = static_cast<TransferServer *>(req->user_ctx);
    if (!self->checkAuthHeader(req)) {
        return sendJson(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }
    if (req->content_len <= 0 || req->content_len > 512) {
        return sendJson(req, "400 Bad Request", "{\"error\":\"bad_request\"}");
    }

    std::string body(req->content_len, '\0');
    if (!recvExact(req, &body[0], req->content_len)) {
        return sendJson(req, "400 Bad Request", "{\"error\":\"recv_failed\"}");
    }

    cJSON *root = cJSON_ParseWithLength(body.data(), body.size());
    cJSON *url_item = root ? cJSON_GetObjectItemCaseSensitive(root, "url") : nullptr;
    if (!cJSON_IsString(url_item) || !url_item->valuestring) {
        if (root) cJSON_Delete(root);
        return sendJson(req, "400 Bad Request", "{\"error\":\"missing_url\"}");
    }

    std::string url = url_item->valuestring;
    cJSON_Delete(root);

    while (!url.empty() && (url.front() == ' ' || url.front() == '\t' || url.front() == '\r' || url.front() == '\n')) {
        url.erase(url.begin());
    }
    while (!url.empty() && (url.back() == ' ' || url.back() == '\t' || url.back() == '\r' || url.back() == '\n')) {
        url.pop_back();
    }

    if (url.size() > 256) {
        return sendJson(req, "400 Bad Request", "{\"error\":\"url_too_long\"}");
    }
    if (!url.empty()) {
        const bool valid_prefix =
            (url.rfind("https://photos.app.goo.gl/", 0) == 0) ||
            (url.rfind("https://photos.google.com/share/", 0) == 0);
        if (!valid_prefix) {
            return sendJson(req, "400 Bad Request", "{\"error\":\"invalid_album_url\"}");
        }
        for (unsigned char c : url) {
            if (c <= 0x20 || c > 0x7E) {
                return sendJson(req, "400 Bad Request", "{\"error\":\"invalid_url_chars\"}");
            }
        }
    }

    if (!orb_sys::setGooglePhotosUrl(url.c_str())) {
        return sendJson(req, "500 Internal Server Error", "{\"error\":\"nvs_save_failed\"}");
    }

    char saved_buf[260] = {};
    orb_sys::getGooglePhotosUrl(saved_buf, sizeof(saved_buf));

    cJSON *obj = cJSON_CreateObject();
    cJSON_AddStringToObject(obj, "url", saved_buf);
    cJSON_AddBoolToObject(obj, "saved", true);
    char *printed = cJSON_PrintUnformatted(obj);
    std::string resp = printed ? printed : "{}";
    if (printed) cJSON_free(printed);
    cJSON_Delete(obj);

    ESP_LOGI(TAG, "Saved Google Photos album URL (%u chars)", static_cast<unsigned>(url.size()));
    return sendJson(req, "200 OK", resp);
}

esp_err_t TransferServer::handleCapportApi(httpd_req_t *req)
{
    ESP_LOGI(TAG, "RFC 8908 /capport queried");
    httpd_resp_set_status(req, "200 OK");
    httpd_resp_set_type(req, "application/captive+json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, private");
    static const char kCapportJson[] =
        "{\"captive\":true,\"user-portal-url\":\"http://192.168.4.1/\"}";
    return httpd_resp_send(req, kCapportJson, HTTPD_RESP_USE_STRLEN);
}

esp_err_t TransferServer::handleCaptiveProbe(httpd_req_t *req)
{
    ESP_LOGI(TAG, "Captive probe: %s", req ? req->uri : "");
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate");
    static const char kBody[] =
        "<!DOCTYPE html><html><head><meta http-equiv=\"refresh\" content=\"0;url=http://192.168.4.1/\"></head>"
        "<body>Redirecting to <a href=\"http://192.168.4.1/\">http://192.168.4.1/</a></body></html>";
    return httpd_resp_send(req, kBody, HTTPD_RESP_USE_STRLEN);
}

esp_err_t TransferServer::handleCaptiveRedirect(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    if (req && std::strncmp(req->uri, "/api/", 5) == 0) {
        return sendJson(req, "404 Not Found", "{\"error\":\"not_found\"}");
    }
    return handleCaptiveProbe(req);
}

void TransferServer::dnsServerTask(void *arg)
{
    auto *self = static_cast<TransferServer *>(arg);
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGW(TAG, "DNS socket create failed");
        if (self) self->_dns_task = nullptr;
        vTaskDelete(nullptr);
        return;
    }

    int opt = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    struct timeval tv = { .tv_sec = 0, .tv_usec = 250000 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(53);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) < 0) {
        ESP_LOGW(TAG, "DNS socket bind failed");
        close(sock);
        if (self) self->_dns_task = nullptr;
        vTaskDelete(nullptr);
        return;
    }

    uint8_t pkt[512];
    while (self && !self->_dns_stop) {
        struct sockaddr_in cli = {};
        socklen_t cli_len = sizeof(cli);
        const int len = recvfrom(sock, pkt, sizeof(pkt), 0, reinterpret_cast<struct sockaddr *>(&cli), &cli_len);
        if (len < 12) {
            continue;
        }
        // Must be standard DNS query (QR=0) with >= 1 question
        if ((pkt[2] & 0x80) != 0 || ((pkt[4] << 8) | pkt[5]) < 1) {
            continue;
        }

        int pos = 12;
        bool valid_q = true;
        while (pos < len && pkt[pos] != 0) {
            if ((pkt[pos] & 0xC0) != 0) {
                valid_q = false;
                break;
            }
            pos += 1 + static_cast<int>(pkt[pos]);
        }
        if (!valid_q || pos >= len || pos + 5 > len || pos + 5 + 16 > static_cast<int>(sizeof(pkt))) {
            continue;
        }

        const int q_end = pos + 5;
        const uint16_t qtype = (static_cast<uint16_t>(pkt[pos + 1]) << 8) | pkt[pos + 2];
        const bool want_a = (qtype == 1 || qtype == 255); // A or ANY; reply NODATA for AAAA/HTTPS/SVCB

        pkt[2] = static_cast<uint8_t>(0x84 | (pkt[2] & 0x01)); // Response, Authoritative, preserve RD
        pkt[3] = 0x80; // Recursion Available, NOERROR
        pkt[4] = 0x00;
        pkt[5] = 0x01; // QDCOUNT = 1
        pkt[6] = 0x00;
        pkt[7] = want_a ? 0x01 : 0x00; // ANCOUNT = 1 for A/ANY, 0 (NODATA) for AAAA/HTTPS
        pkt[8] = 0x00;
        pkt[9] = 0x00;
        pkt[10] = 0x00;
        pkt[11] = 0x00;

        if (want_a) {
            static const uint8_t kAns[16] = {
                0xC0, 0x0C,             // Name pointer to offset 12
                0x00, 0x01,             // Type A
                0x00, 0x01,             // Class IN
                0x00, 0x00, 0x00, 0x3C, // TTL 60s
                0x00, 0x04,             // RDLENGTH 4
                192, 168, 4, 1          // 192.168.4.1
            };
            std::memcpy(pkt + q_end, kAns, sizeof(kAns));
            sendto(sock, pkt, static_cast<size_t>(q_end + 16), 0, reinterpret_cast<struct sockaddr *>(&cli), cli_len);
        } else {
            sendto(sock, pkt, static_cast<size_t>(q_end), 0, reinterpret_cast<struct sockaddr *>(&cli), cli_len);
        }
    }

    close(sock);
    if (self) {
        self->_dns_task = nullptr;
    }
    vTaskDelete(nullptr);
}

} // namespace photo_app
