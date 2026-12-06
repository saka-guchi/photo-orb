#pragma once

#include <string>
#include <vector>
#include "lvgl.h"
#include "decoder/photo_decoder.hpp"
#include "storage/photo_store.hpp"
#include "transfer/transfer_server.hpp"

namespace photo_app {

class PhotoUi {
public:
    using ExitCallback = void (*)(void *ctx);

    PhotoUi(void) = default;
    ~PhotoUi(void);

    bool begin(lv_obj_t *screen, ExitCallback on_exit, void *exit_ctx);
    void destroy(void);

    void onPause(void);
    void onResume(void);
    bool handleBack(void);

private:
    enum class ViewId {
        EMPTY,
        PHOTO,
        PHOTO_SETTINGS,
        CONFIRM_DELETE,
        CONFIRM_DELETE_ALL,
        TRANSFER,
    };

    void showView(ViewId view);
    void reloadPhotosAndDisplay(const std::string &prefer_id = "");
    void showCurrentPhoto(void);
    void stepPhoto(int delta, bool from_slideshow);

    void showOverlay(bool show);
    void resetOverlayTimer(void);

    void startTransferMode(void);
    void stopTransferMode(void);
    void refreshTransferUi(void);

    void showHintOnce(void);
    void hideHint(void);

    void syncSlideshowTimer(void);
    void updateOverlayContent(void);
    void updateSlideshowControls(void);
    void updateSettingsIntervalButtons(void);

    static void onTouchEvent(lv_event_t *e);
    static void onSlideshowTimer(lv_timer_t *t);
    static void onOverlayTimer(lv_timer_t *t);
    static void onTransferTickTimer(lv_timer_t *t);
    static void onHintTimer(lv_timer_t *t);
    static void onServerStateChanged(void *user_data);
    static void onServerStopRequested(void *user_data);

    lv_obj_t *_screen = nullptr;
    ExitCallback _on_exit = nullptr;
    void *_exit_ctx = nullptr;

    PhotoDecoder _decoder;
    TransferServer _server;
    std::vector<PhotoMeta> _photos;
    size_t _index = 0;
    AppPrefs _prefs;
    ViewId _view = ViewId::EMPTY;
    bool _paused = false;
    bool _corrupted_current = false;
    lv_image_dsc_t _current_dsc = {};

    // Touch tracking
    lv_point_t _press_pt = {};
    bool _pressing = false;

    // 1. VIEW_EMPTY
    lv_obj_t *_view_empty = nullptr;

    // 2. VIEW_PHOTO + overlay + outer progress arc + hint pill
    lv_obj_t *_view_photo = nullptr;
    lv_obj_t *_img_obj = nullptr;
    lv_obj_t *_corrupt_box = nullptr;
    lv_obj_t *_lbl_corrupt_id = nullptr;
    lv_obj_t *_slide_arc = nullptr;
    lv_obj_t *_touch_layer = nullptr;
    lv_obj_t *_photo_overlay = nullptr;
    lv_obj_t *_lbl_page = nullptr;
    lv_obj_t *_lbl_exif_cam = nullptr;
    lv_obj_t *_lbl_exif_spec = nullptr;
    lv_obj_t *_row_exif_meta = nullptr;
    lv_obj_t *_lbl_exif_date = nullptr;
    lv_obj_t *_lbl_exif_memo = nullptr;
    lv_obj_t *_lbl_exif_none = nullptr;
    lv_obj_t *_btn_play = nullptr;
    lv_obj_t *_lbl_play_icon = nullptr;
    lv_obj_t *_hint_pill = nullptr;
    bool _hint_shown = false;

    // 3. VIEW_PHOTO_SETTINGS
    lv_obj_t *_view_settings = nullptr;
    lv_obj_t *_btn_intervals[4] = {};
    lv_obj_t *_lbl_intervals[4] = {};

    // 4. VIEW_CONFIRM_DELETE & VIEW_CONFIRM_DELETE_ALL
    lv_obj_t *_view_confirm_del = nullptr;
    lv_obj_t *_lbl_del_sub = nullptr;
    lv_obj_t *_view_confirm_del_all = nullptr;
    lv_obj_t *_lbl_del_all_title = nullptr;

    // 5. VIEW_TRANSFER (QR + 2-digit code parallel layout)
    lv_obj_t *_view_transfer = nullptr;
    lv_obj_t *_tx_qrcode = nullptr;
    lv_obj_t *_lbl_tx_ssid = nullptr;
    lv_obj_t *_lbl_tx_url = nullptr;
    lv_obj_t *_lbl_tx_code = nullptr;
    lv_obj_t *_lbl_tx_status = nullptr;
    lv_obj_t *_lbl_tx_storage = nullptr;
    std::string _tx_qr_ssid;

    // Timers (cleaned in destroy())
    uint32_t _slide_elapsed_ms = 0;
    uint32_t _slide_start_tick = 0;
    bool _slide_completing = false;
    uint32_t _slide_complete_tick = 0;
    lv_timer_t *_slideshow_timer = nullptr;
    lv_timer_t *_overlay_timer = nullptr;
    lv_timer_t *_transfer_timer = nullptr;
    lv_timer_t *_hint_timer = nullptr;
};

} // namespace photo_app
