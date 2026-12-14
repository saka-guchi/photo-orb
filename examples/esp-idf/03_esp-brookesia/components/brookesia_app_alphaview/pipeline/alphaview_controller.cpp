#include "pipeline/alphaview_controller.hpp"

#include <cstdio>
#include <cstring>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/idf_additions.h"
#include "nvs.h"
#include "orb_sys.hpp"
#include "ptp/ssdp_discovery.hpp"

namespace alphaview {

namespace {

constexpr const char *TAG = "AvCtrl";
constexpr const char *NVS_NS = "alphaview";
constexpr size_t PSRAM_RX_CAP = 256 * 1024;
constexpr size_t PSRAM_MB_CAP = 256 * 1024;

uint8_t mapQualityToSonyVal(uint8_t q)
{
    // Sony 0xD26A typical values: 1=Low, 2=Standard, 3=High
    if (q == 0) return 1;
    if (q == 2) return 3;
    return 2;
}

} // namespace

AlphaViewController::~AlphaViewController(void)
{
    stop(false);
    if (_snap_mux) {
        vSemaphoreDelete(_snap_mux);
        _snap_mux = nullptr;
    }
    if (_mb_mux) {
        vSemaphoreDelete(_mb_mux);
        _mb_mux = nullptr;
    }
}

void AlphaViewController::loadPrefs(void)
{
    orb_sys::initNvsOnce();
    _prefs = {{}, {}, {}, true, true, 1};
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t len = sizeof(_prefs.cam_ssid);
    nvs_get_str(h, "cam_ssid", _prefs.cam_ssid, &len);
    len = sizeof(_prefs.cam_pass);
    nvs_get_str(h, "cam_pass", _prefs.cam_pass, &len);
    len = sizeof(_prefs.cam_ip);
    nvs_get_str(h, "cam_ip", _prefs.cam_ip, &len);

    uint8_t u8 = 1;
    if (nvs_get_u8(h, "osd_on", &u8) == ESP_OK) _prefs.osd_on = (u8 != 0);
    if (nvs_get_u8(h, "frames_on", &u8) == ESP_OK) _prefs.frames_on = (u8 != 0);
    if (nvs_get_u8(h, "lv_qual", &u8) == ESP_OK && u8 <= 2) _prefs.lv_quality = u8;
    nvs_close(h);
}

void AlphaViewController::savePrefs(void) const
{
    orb_sys::initNvsOnce();
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_str(h, "cam_ssid", _prefs.cam_ssid);
    nvs_set_str(h, "cam_pass", _prefs.cam_pass);
    nvs_set_str(h, "cam_ip", _prefs.cam_ip);
    nvs_set_u8(h, "osd_on", _prefs.osd_on ? 1 : 0);
    nvs_set_u8(h, "frames_on", _prefs.frames_on ? 1 : 0);
    nvs_set_u8(h, "lv_qual", _prefs.lv_quality);
    nvs_commit(h);
    nvs_close(h);
}

bool AlphaViewController::start(void)
{
    if (_running.load()) {
        return true;
    }
    if (!_snap_mux) _snap_mux = xSemaphoreCreateMutex();
    if (!_mb_mux) _mb_mux = xSemaphoreCreateMutex();
    if (!_snap_mux || !_mb_mux) {
        return false;
    }

    loadPrefs();

    if (!_decoder.allocBuffers()) {
        return false;
    }
    if (!_rx_buf) {
        _rx_buf = static_cast<uint8_t *>(heap_caps_malloc(PSRAM_RX_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (!_mb_jpeg) {
        _mb_jpeg = static_cast<uint8_t *>(heap_caps_malloc(PSRAM_MB_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (!_rx_buf || !_mb_jpeg) {
        ESP_LOGE(TAG, "PSRAM alloc failed for RX/mailbox");
        stop(false);
        return false;
    }

    if (xSemaphoreTake(_snap_mux, pdMS_TO_TICKS(100)) == pdTRUE) {
        std::memset(&_snap, 0, sizeof(_snap));
        _snap.phase = ConnPhase::WIFI_CONNECTING;
        std::snprintf(_snap.status_msg, sizeof(_snap.status_msg), "Starting Wi-Fi...");
        xSemaphoreGive(_snap_mux);
    }

    _stop_req.store(false);
    _reconnect_req.store(false);
    _shutter_req.store(false);
    _dismiss_pv_req.store(false);
    _quality_dirty.store(false);
    _mb_has_data = false;
    _ptp_done.store(false);
    _dec_done.store(false);
    _running.store(true);

    // av_dec_task only touches PSRAM (never Flash/NVS), so put its 16KB stack in PSRAM
    // to preserve internal SRAM for esp_wifi_init()!
    BaseType_t ok_dec = xTaskCreatePinnedToCoreWithCaps(&AlphaViewController::decTaskEntry, "av_dec_task",
                                                        16384, this, 3, &_dec_task, 1,
                                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    BaseType_t ok_ptp = xTaskCreatePinnedToCore(&AlphaViewController::ptpTaskEntry, "av_ptp_task",
                                                6144, this, 4, &_ptp_task, 0);
    if (ok_dec != pdPASS || ok_ptp != pdPASS) {
        ESP_LOGE(TAG, "Failed to create AlphaView tasks");
        stop(false);
        return false;
    }
    return true;
}

void AlphaViewController::stop(bool disconnect_wifi)
{
    _stop_req.store(true);
    if (_dec_task) {
        xTaskNotifyGive(_dec_task);
    }

    // Wait cleanly for both worker tasks to exit (max 3.5s)
    for (int i = 0; i < 175 && (!_ptp_done.load() || !_dec_done.load()); ++i) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    _ptp_task = nullptr;
    _dec_task = nullptr;
    _running.store(false);
    _ptp.disconnect();

    if (_snap_mux && xSemaphoreTake(_snap_mux, pdMS_TO_TICKS(100)) == pdTRUE) {
        _snap.frame_buf = nullptr;
        _snap.phase = ConnPhase::IDLE;
        std::snprintf(_snap.status_msg, sizeof(_snap.status_msg), "Disconnected");
        xSemaphoreGive(_snap_mux);
    }

    _decoder.releaseBuffers();
    if (_rx_buf) {
        heap_caps_free(_rx_buf);
        _rx_buf = nullptr;
    }
    if (_mb_jpeg) {
        heap_caps_free(_mb_jpeg);
        _mb_jpeg = nullptr;
    }

    orb_sys::setPowerSaveInhibit(false);
    if (disconnect_wifi) {
        orb_sys::wifiStaDisconnect();
    }
}

void AlphaViewController::reconnect(void)
{
    if (!_running.load()) {
        start();
        return;
    }
    _reconnect_req.store(true);
}

void AlphaViewController::requestShutter(void)
{
    _shutter_req.store(true);
}

void AlphaViewController::dismissPostView(void)
{
    _dismiss_pv_req.store(true);
}

void AlphaViewController::setOsdEnabled(bool on)
{
    _prefs.osd_on = on;
    savePrefs();
}

void AlphaViewController::setFramesEnabled(bool on)
{
    _prefs.frames_on = on;
    savePrefs();
}

void AlphaViewController::setManualIp(const char *ip)
{
    if (!ip) return;
    std::snprintf(_prefs.cam_ip, sizeof(_prefs.cam_ip), "%s", ip);
    savePrefs();
    reconnect();
}

void AlphaViewController::setCameraWifi(const char *ssid, const char *pass)
{
    if (!ssid) return;
    std::snprintf(_prefs.cam_ssid, sizeof(_prefs.cam_ssid), "%s", ssid);
    std::snprintf(_prefs.cam_pass, sizeof(_prefs.cam_pass), "%s", pass ? pass : "");
    savePrefs();
    reconnect();
}

void AlphaViewController::setLiveViewQuality(uint8_t q)
{
    if (q > 2) q = 1;
    _prefs.lv_quality = q;
    savePrefs();
    _quality_dirty.store(true);
}

void AlphaViewController::getSnapshot(UiSnapshot &out)
{
    std::memset(&out, 0, sizeof(out));
    if (_snap_mux && xSemaphoreTake(_snap_mux, pdMS_TO_TICKS(15)) == pdTRUE) {
        out = _snap;
        xSemaphoreGive(_snap_mux);
    }
}

void AlphaViewController::setPhase(ConnPhase phase, const char *msg, const char *ip)
{
    if (!_snap_mux || xSemaphoreTake(_snap_mux, pdMS_TO_TICKS(50)) != pdTRUE) {
        return;
    }
    _snap.phase = phase;
    if (msg) {
        std::snprintf(_snap.status_msg, sizeof(_snap.status_msg), "%s", msg);
    }
    if (ip) {
        std::snprintf(_snap.active_ip, sizeof(_snap.active_ip), "%s", ip);
    }
    xSemaphoreGive(_snap_mux);
}

void AlphaViewController::pushToMailbox(const uint8_t *jpeg, size_t len, const FocalFrame *frames,
                                        uint8_t frame_cnt, bool is_postview)
{
    if (!jpeg || len == 0 || len > PSRAM_MB_CAP || !_mb_jpeg || !_mb_mux) {
        return;
    }
    if (xSemaphoreTake(_mb_mux, pdMS_TO_TICKS(20)) == pdTRUE) {
        std::memcpy(_mb_jpeg, jpeg, len);
        _mb_len = len;
        _mb_frame_cnt = (frame_cnt <= MAX_FOCAL_FRAMES) ? frame_cnt : MAX_FOCAL_FRAMES;
        if (_mb_frame_cnt > 0 && frames) {
            std::memcpy(_mb_frames, frames, _mb_frame_cnt * sizeof(FocalFrame));
        }
        _mb_is_postview = is_postview;
        _mb_has_data = true;
        xSemaphoreGive(_mb_mux);
        if (_dec_task) {
            xTaskNotifyGive(_dec_task);
        }
    }
}

void AlphaViewController::onPairingWait(void *ctx)
{
    auto *self = static_cast<AlphaViewController *>(ctx);
    if (self) {
        self->setPhase(ConnPhase::PAIRING, "Press OK on camera");
    }
}

void AlphaViewController::ptpTaskEntry(void *arg)
{
    auto *self = static_cast<AlphaViewController *>(arg);
    self->ptpTaskLoop();
    self->_ptp_done.store(true);
    vTaskDelete(nullptr);
}

void AlphaViewController::decTaskEntry(void *arg)
{
    auto *self = static_cast<AlphaViewController *>(arg);
    self->decTaskLoop();
    self->_dec_done.store(true);
    vTaskDelete(nullptr);
}

void AlphaViewController::decTaskLoop(void)
{
    uint8_t *local_jpg = static_cast<uint8_t *>(
        heap_caps_malloc(PSRAM_MB_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (!local_jpg) {
        ESP_LOGE(TAG, "Decoder local PSRAM alloc failed");
        return;
    }

    int64_t fps_win_start = esp_timer_get_time();
    uint32_t fps_frames = 0;
    float cur_fps = 0.0f;

    while (!_stop_req.load()) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        if (_stop_req.load()) break;

        size_t len = 0;
        FocalFrame frames[MAX_FOCAL_FRAMES] = {};
        uint8_t frame_cnt = 0;
        bool is_pv = false;
        bool got = false;

        if (_mb_mux && xSemaphoreTake(_mb_mux, pdMS_TO_TICKS(20)) == pdTRUE) {
            if (_mb_has_data && _mb_len > 0 && _mb_len <= PSRAM_MB_CAP) {
                std::memcpy(local_jpg, _mb_jpeg, _mb_len);
                len = _mb_len;
                frame_cnt = _mb_frame_cnt;
                if (frame_cnt > 0) {
                    std::memcpy(frames, _mb_frames, frame_cnt * sizeof(FocalFrame));
                }
                is_pv = _mb_is_postview;
                _mb_has_data = false;
                got = true;
            }
            xSemaphoreGive(_mb_mux);
        }

        if (!got) continue;

        const uint8_t *slot_ptr = nullptr;
        ScreenRect rects[MAX_FOCAL_FRAMES] = {};
        uint8_t rect_cnt = 0;
        uint16_t sw = 0, sh = 0;

        if (_decoder.decodeAndCropTo466(local_jpg, len, frames, frame_cnt,
                                        &slot_ptr, rects, &rect_cnt, &sw, &sh)) {
            fps_frames++;
            const int64_t now = esp_timer_get_time();
            if (now - fps_win_start >= 1000000) {
                cur_fps = static_cast<float>(fps_frames) * 1000000.0f / static_cast<float>(now - fps_win_start);
                fps_frames = 0;
                fps_win_start = now;
            }
            if (_snap_mux && xSemaphoreTake(_snap_mux, pdMS_TO_TICKS(20)) == pdTRUE) {
                _snap.frame_buf = slot_ptr;
                _snap.frame_seq++;
                _snap.rect_cnt = is_pv ? 0 : rect_cnt;
                if (_snap.rect_cnt > 0) {
                    std::memcpy(_snap.rects, rects, _snap.rect_cnt * sizeof(ScreenRect));
                }
                _snap.src_w = sw;
                _snap.src_h = sh;
                _snap.fps = cur_fps;
                _snap.postview_active = is_pv;
                xSemaphoreGive(_snap_mux);
            }
        }
    }

    heap_caps_free(local_jpg);
}

void AlphaViewController::ptpTaskLoop(void)
{
    while (!_stop_req.load()) {
        _reconnect_req.store(false);
        orb_sys::setPowerSaveInhibit(false);

        // 1. Ensure Wi-Fi STA is connected
        orb_sys::WifiStaInfo sta = orb_sys::getWifiStaInfo();
        bool need_connect = false;
        if (_prefs.cam_ssid[0] != '\0') {
            if (!sta.connected || std::strcmp(sta.connected_ssid, _prefs.cam_ssid) != 0) {
                need_connect = true;
            }
        } else if (!sta.connected) {
            need_connect = true;
        }

        if (need_connect) {
            char err[64] = {};
            if (_prefs.cam_ssid[0] != '\0') {
                char msg[96];
                std::snprintf(msg, sizeof(msg), "Connecting %s...", _prefs.cam_ssid);
                setPhase(ConnPhase::WIFI_CONNECTING, msg);
                if (!orb_sys::wifiStaConnect(_prefs.cam_ssid, _prefs.cam_pass, 10000, err, sizeof(err))) {
                    setPhase(ConnPhase::ERROR, err[0] ? err : "Wi-Fi connect failed");
                    while (!_stop_req.load() && !_reconnect_req.load()) {
                        vTaskDelay(pdMS_TO_TICKS(100));
                    }
                    continue;
                }
            } else {
                setPhase(ConnPhase::WIFI_CONNECTING, "Connecting saved Wi-Fi...");
                if (!orb_sys::wifiStaConnectSaved(8000, err, sizeof(err))) {
                    setPhase(ConnPhase::ERROR, "Select camera Wi-Fi");
                    while (!_stop_req.load() && !_reconnect_req.load()) {
                        vTaskDelay(pdMS_TO_TICKS(100));
                    }
                    continue;
                }
            }
            sta = orb_sys::getWifiStaInfo();
        }
        if (_stop_req.load()) break;

        // 2. Determine Camera IP (SSDP -> saved cam_ip -> STA gateway IP)
        char target_ip[20] = {};
        setPhase(ConnPhase::DISCOVERING, "Searching camera (SSDP)...");
        if (!discoverSonyCameraIp(target_ip, sizeof(target_ip), 2500, &_stop_req)) {
            if (_prefs.cam_ip[0] != '\0') {
                std::snprintf(target_ip, sizeof(target_ip), "%s", _prefs.cam_ip);
            } else if (sta.gw_str[0] != '\0') {
                std::snprintf(target_ip, sizeof(target_ip), "%s", sta.gw_str);
            } else {
                std::snprintf(target_ip, sizeof(target_ip), "192.168.122.1");
            }
        }
        if (_stop_req.load() || _reconnect_req.load()) continue;

        // 3. Connect PTP-IP & run Sony handshake
        char msg[96];
        std::snprintf(msg, sizeof(msg), "Connecting %s...", target_ip);
        setPhase(ConnPhase::HANDSHAKING, msg, target_ip);

        CameraOsdState osd = {};
        char err[64] = {};
        if (!_ptp.connect(target_ip, _rx_buf, PSRAM_RX_CAP, osd,
                          &AlphaViewController::onPairingWait, this,
                          &_stop_req, err, sizeof(err))) {
            setPhase(ConnPhase::ERROR, err[0] ? err : "PTP-IP connect failed", target_ip);
            while (!_stop_req.load() && !_reconnect_req.load()) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            continue;
        }

        // Remember successful camera IP
        if (std::strcmp(_prefs.cam_ip, target_ip) != 0) {
            std::snprintf(_prefs.cam_ip, sizeof(_prefs.cam_ip), "%s", target_ip);
            savePrefs();
        }

        if (_snap_mux && xSemaphoreTake(_snap_mux, pdMS_TO_TICKS(50)) == pdTRUE) {
            _snap.osd = osd;
            _snap.postview_active = false;
            xSemaphoreGive(_snap_mux);
        }

        orb_sys::setPowerSaveInhibit(true);
        setPhase(ConnPhase::STREAMING, "Live View", target_ip);

        int64_t last_lv_us = 0;
        int64_t last_prop_us = esp_timer_get_time();
        int consecutive_err = 0;

        // 4. LiveView streaming loop
        while (!_stop_req.load() && !_reconnect_req.load()) {
            // Optional LV quality update
            if (_quality_dirty.exchange(false)) {
                _ptp.setLiveViewQuality(mapQualityToSonyVal(_prefs.lv_quality), &_stop_req);
            }

            // PWR short-press shutter request
            if (_shutter_req.exchange(false)) {
                const uint16_t prev_obj = osd.obj_in_mem;
                if (_ptp.triggerShutterRelease(&_stop_req)) {
                    if (_snap_mux && xSemaphoreTake(_snap_mux, pdMS_TO_TICKS(20)) == pdTRUE) {
                        _snap.shutter_flash_seq++;
                        xSemaphoreGive(_snap_mux);
                    }
                    // Wait up to 2s for post-view image (0xD215)
                    bool got_pv = false;
                    const int64_t t_wait = esp_timer_get_time();
                    while (!_stop_req.load() && !_reconnect_req.load() &&
                           (esp_timer_get_time() - t_wait) < 2000000) {
                        vTaskDelay(pdMS_TO_TICKS(120));
                        _ptp.pollDeviceProps(true, _rx_buf, PSRAM_RX_CAP, osd, &_stop_req);
                        if (osd.has_obj_in_mem && osd.obj_in_mem != prev_obj && osd.obj_in_mem >= 0x8000) {
                            size_t pv_len = 0;
                            if (_ptp.fetchPostViewImage(_rx_buf, PSRAM_RX_CAP, &pv_len, &_stop_req)) {
                                // Post-view object may be raw JPEG or have header; locate SOI
                                const uint8_t *jpg = _rx_buf;
                                size_t jlen = pv_len;
                                if (!(jpg[0] == 0xFF && jpg[1] == 0xD8)) {
                                    for (size_t k = 0; k + 2 < pv_len && k < 256; ++k) {
                                        if (_rx_buf[k] == 0xFF && _rx_buf[k + 1] == 0xD8) {
                                            jpg = _rx_buf + k;
                                            jlen = pv_len - k;
                                            break;
                                        }
                                    }
                                }
                                if (jlen > 16 && jpg[0] == 0xFF && jpg[1] == 0xD8) {
                                    pushToMailbox(jpg, jlen, nullptr, 0, true);
                                    got_pv = true;
                                }
                            }
                            break;
                        }
                    }
                    if (got_pv) {
                        _dismiss_pv_req.store(false);
                        const int64_t t_hold = esp_timer_get_time();
                        while (!_stop_req.load() && !_reconnect_req.load() &&
                               !_dismiss_pv_req.load() &&
                               (esp_timer_get_time() - t_hold) < 2000000) {
                            vTaskDelay(pdMS_TO_TICKS(50));
                        }
                        if (_snap_mux && xSemaphoreTake(_snap_mux, pdMS_TO_TICKS(20)) == pdTRUE) {
                            _snap.postview_active = false;
                            xSemaphoreGive(_snap_mux);
                        }
                    }
                }
            }

            // Pace GetObject to >= 33ms (Sony 30fps cap)
            const int64_t now_us = esp_timer_get_time();
            if (last_lv_us > 0) {
                const int64_t elapsed_ms = (now_us - last_lv_us) / 1000;
                if (elapsed_ms < 33) {
                    vTaskDelay(pdMS_TO_TICKS(static_cast<uint32_t>(33 - elapsed_ms)));
                }
            }
            last_lv_us = esp_timer_get_time();

            size_t rx_len = 0;
            uint16_t resp = 0;
            if (!_ptp.fetchLiveView(_rx_buf, PSRAM_RX_CAP, &rx_len, &resp, &_stop_req)) {
                consecutive_err++;
                if (consecutive_err >= 3) {
                    setPhase(ConnPhase::ERROR, "Camera disconnected", target_ip);
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(30));
                continue;
            }
            consecutive_err = 0;

            if (resp == PTP_RESP_ACCESS_DENIED || rx_len == 0) {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            if (resp == PTP_RESP_OK && rx_len > 16) {
                LiveViewFrameView view = {};
                if (parseLiveViewDataset(_rx_buf, rx_len, view)) {
                    pushToMailbox(view.jpeg_ptr, view.jpeg_len, view.frames, view.frame_count, false);
                }
            }

            // Poll OSD properties every 500ms (diff mode)
            const int64_t prop_now = esp_timer_get_time();
            if (prop_now - last_prop_us >= 500000) {
                last_prop_us = prop_now;
                if (_ptp.pollDeviceProps(true, _rx_buf, PSRAM_RX_CAP, osd, &_stop_req)) {
                    if (_snap_mux && xSemaphoreTake(_snap_mux, pdMS_TO_TICKS(15)) == pdTRUE) {
                        _snap.osd = osd;
                        xSemaphoreGive(_snap_mux);
                    }
                }
            }
        }

        _ptp.disconnect();
        orb_sys::setPowerSaveInhibit(false);

        if (!_stop_req.load() && !_reconnect_req.load()) {
            // Wait in ERROR state until user taps Connect / changes Wi-Fi / exits
            while (!_stop_req.load() && !_reconnect_req.load()) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
        }
    }
}

} // namespace alphaview
