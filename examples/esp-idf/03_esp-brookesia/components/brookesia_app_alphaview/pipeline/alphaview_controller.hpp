#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "pipeline/liveview_decoder.hpp"
#include "ptp/liveview_parser.hpp"
#include "ptp/sony_prop_parser.hpp"
#include "ptp/sony_ptp_client.hpp"

namespace alphaview {

struct AlphaViewPrefs {
    char cam_ssid[33];
    char cam_pass[65];
    char cam_ip[20];
    bool osd_on;
    bool frames_on;
    uint8_t lv_quality; // 0=Low, 1=Std, 2=High
};

enum class ConnPhase : uint8_t {
    IDLE = 0,
    WIFI_CONNECTING,
    DISCOVERING,
    PAIRING,
    HANDSHAKING,
    STREAMING,
    ERROR,
};

struct UiSnapshot {
    ConnPhase phase;
    char status_msg[96];
    char active_ip[20];
    const uint8_t *frame_buf;
    uint32_t frame_seq;
    ScreenRect rects[MAX_FOCAL_FRAMES];
    uint8_t rect_cnt;
    CameraOsdState osd;
    uint16_t src_w;
    uint16_t src_h;
    float fps;
    bool postview_active;
    uint32_t shutter_flash_seq;
};

class AlphaViewController {
public:
    AlphaViewController(void) = default;
    ~AlphaViewController(void);

    AlphaViewController(const AlphaViewController &) = delete;
    AlphaViewController &operator=(const AlphaViewController &) = delete;

    void loadPrefs(void);
    void savePrefs(void) const;
    const AlphaViewPrefs &prefs(void) const { return _prefs; }

    bool start(void);
    void stop(bool disconnect_wifi = true);
    void reconnect(void);

    void requestShutter(void);
    void dismissPostView(void);
    void setOsdEnabled(bool on);
    void setFramesEnabled(bool on);
    void setManualIp(const char *ip);
    void setCameraWifi(const char *ssid, const char *pass);
    void setLiveViewQuality(uint8_t q);

    void getSnapshot(UiSnapshot &out);

private:
    static void ptpTaskEntry(void *arg);
    static void decTaskEntry(void *arg);
    static void onPairingWait(void *ctx);

    void ptpTaskLoop(void);
    void decTaskLoop(void);
    void setPhase(ConnPhase phase, const char *msg, const char *ip = nullptr);
    void pushToMailbox(const uint8_t *jpeg, size_t len, const FocalFrame *frames,
                       uint8_t frame_cnt, bool is_postview);

    AlphaViewPrefs _prefs = {{}, {}, {}, true, true, 1};
    SonyPtpClient _ptp;
    LiveViewDecoder _decoder;

    SemaphoreHandle_t _snap_mux = nullptr;
    SemaphoreHandle_t _mb_mux = nullptr;
    TaskHandle_t _ptp_task = nullptr;
    TaskHandle_t _dec_task = nullptr;

    std::atomic<bool> _running{false};
    std::atomic<bool> _stop_req{false};
    std::atomic<bool> _reconnect_req{false};
    std::atomic<bool> _shutter_req{false};
    std::atomic<bool> _dismiss_pv_req{false};
    std::atomic<bool> _quality_dirty{false};
    std::atomic<bool> _ptp_done{true};
    std::atomic<bool> _dec_done{true};

    // PSRAM RX & latest-frame mailbox buffers
    uint8_t *_rx_buf = nullptr;
    uint8_t *_mb_jpeg = nullptr;
    size_t _mb_len = 0;
    FocalFrame _mb_frames[MAX_FOCAL_FRAMES] = {};
    uint8_t _mb_frame_cnt = 0;
    bool _mb_is_postview = false;
    bool _mb_has_data = false;

    UiSnapshot _snap = {};
};

} // namespace alphaview
