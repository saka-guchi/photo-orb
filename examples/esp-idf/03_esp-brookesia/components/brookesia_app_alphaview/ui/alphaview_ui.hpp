#pragma once

#include <atomic>
#include <cstdint>
#include <string>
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
        GALLERY,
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
    void buildGalleryView(void);
    void buildSettingsView(void);
    void buildWifiListView(void);
    void buildWifiPassView(void);
    void buildIpInputView(void);

    void destroyGalleryView(void);
    void destroySettingsView(void);
    void destroyWifiListView(void);
    void destroyWifiPassView(void);
    void destroyIpInputView(void);

    void showView(ViewId v);
    void showDock(bool show);
    void showLiveToast(const char *msg);
    void updateDockButtons(void);
    void updateSettingsUi(const UiSnapshot &snap);
    void updateOsdLabels(const UiSnapshot &snap);
    void updateReticles(const UiSnapshot &snap);
    void pollPwrButton(bool streaming);

    enum class GalleryMode : uint8_t {
        BROWSE = 0,
        PICK_REF = 1,
    };

    void openGallery(ViewId return_view, GalleryMode mode);
    void refreshGallery(bool keep_index);
    void showGalleryIndex(size_t idx);
    void stepGallery(int delta);
    void applyCurrentGalleryAsOverlay(void);
    void releaseGalleryPreviewBuf(void);
    void showGalleryDeleteModal(bool show);
    void confirmGalleryDelete(void);
    static void onGalleryTouch(lv_event_t *e);

    void startWifiScan(void);
    void populateWifiList(void);
    void openWifiPassFor(const char *ssid);
    void openIpInput(void);

    static void onTickTimer(lv_timer_t *t);
    static void onDockHideTimer(lv_timer_t *t);
    static void onToastTimer(lv_timer_t *t);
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
    lv_obj_t *_v_gallery = nullptr;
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
    lv_obj_t *_mode_grp = nullptr;
    OutlinedLabel _ol_cam_icon;
    OutlinedLabel _ol_mode;
    OutlinedLabel _ol_bat_icon;
    OutlinedLabel _ol_bat_pct;
    OutlinedLabel _ol_remain;
    OutlinedLabel _ol_af_mode;
    OutlinedLabel _ol_area;
    lv_obj_t *_osd_bot_grad = nullptr;
    lv_obj_t *_osd_bot_wrap = nullptr;
    OutlinedLabel _ol_ss;
    OutlinedLabel _ol_ap;
    OutlinedLabel _ol_ev_pm;
    OutlinedLabel _ol_ev;
    OutlinedLabel _ol_iso;
    OutlinedLabel _ol_wb;
    OutlinedLabel _ol_dro;
    lv_obj_t *_lbl_review_pill = nullptr;
    lv_obj_t *_lbl_toast = nullptr;
    lv_obj_t *_flash_overlay = nullptr;
    lv_obj_t *_dock_bar = nullptr;
    lv_obj_t *_btn_dock_osd = nullptr;
    lv_obj_t *_btn_dock_ovl = nullptr;

    // VIEW_GALLERY widgets & state (AlphaView-only /littlefs/alphaview/)
    lv_obj_t *_gal_img = nullptr;
    lv_obj_t *_gal_touch_layer = nullptr;
    lv_image_dsc_t _gal_dsc = {};
    const uint16_t *_gal_slot_ptr = nullptr;
    bool _gal_decoded_ok = false;
    lv_point_t _gal_press_pt = {};
    bool _gal_pressing = false;
    lv_obj_t *_lbl_gal_count = nullptr;
    lv_obj_t *_lbl_gal_ref_badge = nullptr;
    lv_obj_t *_lbl_gal_empty = nullptr;
    lv_obj_t *_lbl_gal_hint = nullptr;
    lv_obj_t *_btn_gal_prev = nullptr;
    lv_obj_t *_btn_gal_next = nullptr;
    lv_obj_t *_btn_gal_use = nullptr;
    lv_obj_t *_btn_gal_del = nullptr;
    lv_obj_t *_gal_del_modal = nullptr;
    std::vector<std::string> _gal_files;
    size_t _gal_index = 0;
    ViewId _gal_return_view = ViewId::LIVE;
    GalleryMode _gal_mode = GalleryMode::BROWSE;

    // VIEW_SETTINGS widgets
    lv_obj_t *_lbl_set_ip = nullptr;
    lv_obj_t *_lbl_set_wifi = nullptr;
    lv_obj_t *_lbl_set_info = nullptr;
    lv_obj_t *_btn_set_osd = nullptr;
    lv_obj_t *_btn_set_frames = nullptr;
    lv_obj_t *_btn_qual[2] = {};
    lv_obj_t *_btn_ovl_mode[2] = {};
    lv_obj_t *_btn_ovl_opa[3] = {};
    lv_obj_t *_btn_ovl_eth[3] = {};
    lv_obj_t *_btn_ovl_ecol[4] = {};
    lv_obj_t *_btn_set_clear_ref = nullptr;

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
    lv_timer_t *_toast_timer = nullptr;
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
