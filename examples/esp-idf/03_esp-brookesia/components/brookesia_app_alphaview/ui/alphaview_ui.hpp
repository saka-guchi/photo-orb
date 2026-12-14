#pragma once

#include <atomic>
#include <cstdint>
#include <vector>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lvgl.h"
#include "orb_sys.hpp"
#include "pipeline/alphaview_controller.hpp"

namespace alphaview {

class AlphaViewUi {
public:
    using ExitCallback = void (*)(void *ctx);

    AlphaViewUi(void) = default;
    ~AlphaViewUi(void);

    bool begin(lv_obj_t *screen, ExitCallback on_exit, void *exit_ctx);
    void destroy(void);

    void onPause(void);
    void onResume(void);
    bool handleBack(void);

private:
    enum class ViewId : uint8_t {
        CONNECT = 0,
        LIVE,
        SETTINGS,
        WIFI_LIST,
        WIFI_PASS,
        IP_INPUT,
    };

    struct OutlinedLabel {
        lv_obj_t *lbl = nullptr;
        char last_text[24] = {};
        uint32_t last_color = 0xFFFFFFFFU;

        void create(lv_obj_t *parent, const lv_font_t *font, uint32_t fg_hex, const char *init_text);
        void setText(const char *txt);
        void setColor(uint32_t hex);
        void reset(void);
    };

    void buildConnectView(void);
    void buildLiveView(void);
    void buildSettingsView(void);
    void buildWifiListView(void);
    void buildWifiPassView(void);
    void buildIpInputView(void);

    void showView(ViewId v);
    void showDock(bool show);
    void updateDockButtons(void);
    void updateSettingsUi(const UiSnapshot &snap);
    void updateOsdLabels(const UiSnapshot &snap);
    void updateReticles(const UiSnapshot &snap);
    void pollPwrButton(bool streaming);

    void startWifiScan(void);
    void populateWifiList(void);
    void openWifiPassFor(const char *ssid);
    void openIpInput(void);

    static void onTickTimer(lv_timer_t *t);
    static void onDockHideTimer(lv_timer_t *t);
    static void onFlashTimer(lv_timer_t *t);
    static void onPreSleep(void *ctx);
    static void wifiScanTask(void *arg);

    lv_obj_t *_screen = nullptr;
    ExitCallback _on_exit = nullptr;
    void *_exit_ctx = nullptr;

    AlphaViewController _ctrl;
    ViewId _view = ViewId::CONNECT;
    bool _paused = false;
    bool _dock_visible = false;

    // Root view containers (exclusive showView)
    lv_obj_t *_v_connect = nullptr;
    lv_obj_t *_v_live = nullptr;
    lv_obj_t *_v_settings = nullptr;
    lv_obj_t *_v_wifi_list = nullptr;
    lv_obj_t *_v_wifi_pass = nullptr;
    lv_obj_t *_v_ip_input = nullptr;

    // VIEW_CONNECT widgets
    lv_obj_t *_lbl_conn_title = nullptr;
    lv_obj_t *_lbl_conn_status = nullptr;
    lv_obj_t *_lbl_conn_sub = nullptr;

    // VIEW_LIVE widgets
    lv_obj_t *_lv_img = nullptr;
    lv_image_dsc_t _live_dsc = {};
    lv_obj_t *_reticles[MAX_FOCAL_FRAMES] = {};
    lv_obj_t *_osd_top_grad = nullptr;
    lv_obj_t *_osd_top_wrap = nullptr;
    lv_obj_t *_badge_mode = nullptr;
    lv_obj_t *_lbl_mode = nullptr;
    OutlinedLabel _ol_bat_icon;
    OutlinedLabel _ol_bat_pct;
    OutlinedLabel _ol_remain;
    OutlinedLabel _ol_drv_icon;
    OutlinedLabel _ol_drive;
    OutlinedLabel _ol_wb;
    OutlinedLabel _ol_area;
    lv_obj_t *_osd_bot_grad = nullptr;
    lv_obj_t *_osd_bot_wrap = nullptr;
    OutlinedLabel _ol_ss;
    OutlinedLabel _ol_ap;
    OutlinedLabel _ol_ev;
    lv_obj_t *_af_dot = nullptr;
    OutlinedLabel _ol_af_mode;
    OutlinedLabel _ol_iso;
    lv_obj_t *_lbl_review_pill = nullptr;
    lv_obj_t *_flash_overlay = nullptr;
    lv_obj_t *_dock_bar = nullptr;
    lv_obj_t *_btn_dock_osd = nullptr;
    lv_obj_t *_btn_dock_frames = nullptr;
    char _last_mode_text[8] = {};
    uint8_t _last_af_visual = 0xFF;

    // VIEW_SETTINGS widgets
    lv_obj_t *_lbl_set_ip = nullptr;
    lv_obj_t *_lbl_set_wifi = nullptr;
    lv_obj_t *_lbl_set_info = nullptr;
    lv_obj_t *_btn_set_osd = nullptr;
    lv_obj_t *_btn_set_frames = nullptr;
    lv_obj_t *_btn_qual[3] = {};

    // VIEW_WIFI_LIST widgets
    lv_obj_t *_wifi_list_cont = nullptr;
    lv_obj_t *_lbl_wifi_scan_status = nullptr;

    // VIEW_WIFI_PASS widgets
    lv_obj_t *_lbl_pass_ssid = nullptr;
    lv_obj_t *_ta_pass = nullptr;
    lv_obj_t *_kb_pass = nullptr;
    char _pending_ssid[33] = {};

    // VIEW_IP_INPUT widgets
    lv_obj_t *_lbl_ip_val = nullptr;
    char _ip_edit_buf[20] = {};

    // Timers & state tracking
    lv_timer_t *_tick_timer = nullptr;
    lv_timer_t *_dock_timer = nullptr;
    lv_timer_t *_flash_timer = nullptr;
    uint32_t _last_frame_seq = 0;
    uint32_t _last_flash_seq = 0;

    // PWR button (GPIO3 / SYS_OUT) debounce state
    int _pwr_idle_lvl = 0;
    bool _pwr_pressed = false;
    bool _pwr_long_ignored = false;
    int64_t _pwr_press_start_ms = 0;

    // Async Wi-Fi scan results
    SemaphoreHandle_t _scan_mux = nullptr;
    std::vector<orb_sys::WifiApEntry> _scan_results;
    std::atomic<bool> _scan_in_progress{false};
    std::atomic<bool> _scan_ready{false};
    std::atomic<bool> _destroying{false};
};

} // namespace alphaview
