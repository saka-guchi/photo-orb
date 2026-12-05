#pragma once

#include <functional>
#include <string>
#include <vector>
#include "lvgl.h"
#include "decoder/photo_decoder.hpp"
#include "storage/photo_store.hpp"
#include "transfer/transfer_server.hpp"

namespace photo_orb {

class PhotoOrbUi {
public:
    using ExitCallback = void (*)(void *ctx);

    PhotoOrbUi(void) = default;
    ~PhotoOrbUi(void);

    bool begin(lv_obj_t *screen, ExitCallback on_exit, void *exit_ctx);
    void destroy(void);

    void onPause(void);
    void onResume(void);
    bool handleBack(void);

private:
    enum class ViewMode {
        VIEWER,
        EMPTY,
        TRANSFER,
    };

    void reloadPhotosAndDisplay(const std::string &prefer_id = "");
    void showCurrentPhoto(void);
    void stepPhoto(int delta, bool from_slideshow);

    void setViewMode(ViewMode mode);
    void showOverlay(bool show);
    void resetOverlayTimer(void);
    void showDeleteModal(bool show);

    void startTransferMode(void);
    void stopTransferMode(void);
    void refreshTransferUi(void);
    void setTransferQrMode(bool show_qr);

    void showHintOnce(void);
    void hideHint(void);

    void syncSlideshowTimer(void);
    void updateOverlayContent(void);
    void updateModeButtons(void);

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
    ViewMode _mode = ViewMode::EMPTY;
    bool _paused = false;
    bool _corrupted_current = false;
    lv_image_dsc_t _current_dsc = {};

    // Touch tracking
    lv_point_t _press_pt = {};
    bool _pressing = false;

    // Viewer & fallback widgets
    lv_obj_t *_img_obj = nullptr;
    lv_obj_t *_corrupt_box = nullptr;
    lv_obj_t *_lbl_corrupt_id = nullptr;
    lv_obj_t *_touch_layer = nullptr;

    // Empty screen
    lv_obj_t *_empty_box = nullptr;

    // Tap overlay + delete modal
    lv_obj_t *_overlay_backdrop = nullptr;
    lv_obj_t *_overlay_card = nullptr;
    lv_obj_t *_lbl_page = nullptr;
    lv_obj_t *_lbl_exif_cam = nullptr;
    lv_obj_t *_lbl_exif_lens = nullptr;
    lv_obj_t *_lbl_exif_exp = nullptr;
    lv_obj_t *_lbl_exif_date = nullptr;
    lv_obj_t *_lbl_exif_memo = nullptr;
    lv_obj_t *_lbl_exif_none = nullptr;
    lv_obj_t *_btn_mode = nullptr;
    lv_obj_t *_lbl_mode = nullptr;
    lv_obj_t *_btn_interval = nullptr;
    lv_obj_t *_lbl_interval = nullptr;

    lv_obj_t *_del_backdrop = nullptr;
    lv_obj_t *_del_modal = nullptr;

    // Transfer screen
    lv_obj_t *_transfer_box = nullptr;
    lv_obj_t *_tx_code_card = nullptr;
    lv_obj_t *_tx_qr_box = nullptr;
    lv_obj_t *_tx_qrcode = nullptr;
    lv_obj_t *_lbl_tx_qr_btn = nullptr;
    lv_obj_t *_lbl_tx_ssid = nullptr;
    lv_obj_t *_lbl_tx_url = nullptr;
    lv_obj_t *_lbl_tx_code = nullptr;
    lv_obj_t *_lbl_tx_status = nullptr;
    lv_obj_t *_lbl_tx_storage = nullptr;
    bool _tx_qr_mode = false;
    bool _tx_prev_sta = false;
    std::string _tx_qr_ssid;

    // First-time viewer hint pill
    lv_obj_t *_hint_pill = nullptr;
    bool _hint_shown = false;

    // Timers (created in run() or dynamically; cleaned in destroy())
    lv_timer_t *_slideshow_timer = nullptr;
    lv_timer_t *_overlay_timer = nullptr;
    lv_timer_t *_transfer_timer = nullptr;
    lv_timer_t *_hint_timer = nullptr;
};

} // namespace photo_orb
