#pragma once

#include <functional>
#include <string>
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "transfer/auth_session.hpp"

namespace photo_app {

struct TransferUiState {
    bool active = false;
    bool sta_connected = false;
    std::string ssid;
    std::string code;
    std::string status_text;
    bool stop_requested = false;
};

class TransferServer {
public:
    using NotifyCb = void (*)(void *user_data);

    TransferServer(void);
    ~TransferServer(void);

    TransferServer(const TransferServer &) = delete;
    TransferServer &operator=(const TransferServer &) = delete;

    bool start(NotifyCb on_state_changed, NotifyCb on_stop_requested, void *user_data);
    void stop(void);
    bool isRunning(void) const { return _running; }
    std::string getLastError(void) const { return _last_error; }

    TransferUiState getUiState(void);
    bool tick(void); // Called periodically from LVGL thread; returns true if inactivity expired

private:
    static void onWifiEvent(void *arg, esp_event_base_t base, int32_t event_id, void *event_data);
    static void dnsServerTask(void *arg);
    static esp_err_t handleCaptiveRedirect(httpd_req_t *req, httpd_err_code_t err);
    static esp_err_t handleCaptiveProbe(httpd_req_t *req);
    static esp_err_t handleCapportApi(httpd_req_t *req);

    static esp_err_t handleRoot(httpd_req_t *req);
    static esp_err_t handleStatus(httpd_req_t *req);
    static esp_err_t handleAuth(httpd_req_t *req);
    static esp_err_t handleListPhotos(httpd_req_t *req);
    static esp_err_t handleUploadPhoto(httpd_req_t *req);
    static esp_err_t handlePhotoGetWildcard(httpd_req_t *req);
    static esp_err_t handlePhotoPutWildcard(httpd_req_t *req);
    static esp_err_t handlePhotoDeleteWildcard(httpd_req_t *req);
    static esp_err_t handleStopTransfer(httpd_req_t *req);
    static esp_err_t handleGetAlbumUrl(httpd_req_t *req);
    static esp_err_t handlePostAlbumUrl(httpd_req_t *req);

    bool checkAuthHeader(httpd_req_t *req);
    void setLiveState(const char *status_text);
    void notifyUiAsync(bool stop_req = false);
    static esp_err_t sendJson(httpd_req_t *req, const char *status, const std::string &json);
    static bool recvExact(httpd_req_t *req, void *buf, size_t len);

    AuthSession _auth;
    httpd_handle_t _httpd = nullptr;
    esp_netif_t *_ap_netif = nullptr;
    esp_event_handler_instance_t _wifi_evt_inst = nullptr;
    SemaphoreHandle_t _state_mutex = nullptr;
    SemaphoreHandle_t _upload_mutex = nullptr;

    bool _running = false;
    bool _wifi_inited = false;
    int _sta_count = 0;
    bool _receiving = false;
    bool _stop_requested = false;
    TaskHandle_t _dns_task = nullptr;
    volatile bool _dns_stop = false;
    std::string _ssid;
    std::string _status_text = "Waiting for Wi-Fi...";
    std::string _last_error;

    NotifyCb _on_state_changed = nullptr;
    NotifyCb _on_stop_requested = nullptr;
    void *_user_data = nullptr;
};

} // namespace photo_app
