#pragma once

#include <string>
#include <vector>
#include "lvgl.h"
#include "decoder/photo_decoder.hpp"
#include "storage/photo_store.hpp"
#include "transfer/google_photos_sync.hpp"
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
        PHOTO_MOTION,
        CONFIRM_DELETE,
        CONFIRM_DELETE_ALL,
        TRANSFER,
        GOOGLE_SYNC,
    };

    void showView(ViewId view);
    void reloadPhotosAndDisplay(const std::string &prefer_id = "");
    void showCurrentPhoto(void);
    void stepPhoto(int delta, bool from_slideshow);

    void showOverlay(bool show, uint32_t auto_hide_ms = 8000);
    void resetOverlayTimer(uint32_t timeout_ms = 8000);

    void startTransferMode(void);
    void stopTransferMode(void);
    void refreshTransferUi(void);

    void startGoogleSync(void);
    void stopGoogleSync(bool return_to_photos);
    void refreshGoogleSyncUi(void);

    void showHintOnce(void);
    void hideHint(void);

    void syncSlideshowTimer(void);
    void syncImuTimer(void);
    void resetPhotoTransform(void);
    void applyPhotoRotationDeg(float deg, bool force = false);
    void updateOverlayContent(void);
    void updateSlideshowControls(void);
    void updateSettingsIntervalButtons(void);
    void updateMotionControls(void);
    void updateLocalizedLabels(void);

    static void onTouchEvent(lv_event_t *e);
    static void onSlideshowTimer(lv_timer_t *t);
    static void onImuTimer(lv_timer_t *t);
    static void onOverlayTimer(lv_timer_t *t);
    static void onTransferTickTimer(lv_timer_t *t);
    static void onSyncTickTimer(lv_timer_t *t);
    static void onHintTimer(lv_timer_t *t);
    static void onServerStateChanged(void *user_data);
    static void onServerStopRequested(void *user_data);

    lv_obj_t *_screen = nullptr;
    ExitCallback _on_exit = nullptr;
    void *_exit_ctx = nullptr;

    PhotoDecoder _decoder;
    TransferServer _server;
    GooglePhotosSync _gphoto_sync;
    std::vector<PhotoMeta> _photos;
    size_t _index = 0;
    AppPrefs _prefs;
    ViewId _view = ViewId::EMPTY;
    bool _paused = false;
    bool _corrupted_current = false;
    lv_image_dsc_t _current_dsc = {};

    // Touch tracking & outer-ring dial rotation
    lv_point_t _press_pt = {};
    bool _pressing = false;
    bool _dial_armed = false;
    bool _dial_active = false;
    float _dial_last_angle_deg = 0.0f;
    float _dial_accum_deg = 0.0f;
    float _manual_rot_offset = 0.0f;
    float _portal_base_rot_deg = 0.0f;

    // 1. VIEW_EMPTY
    lv_obj_t *_view_empty = nullptr;
    lv_obj_t *_lbl_empty_msg = nullptr;
    lv_obj_t *_lbl_empty_add = nullptr;
    lv_obj_t *_lbl_empty_sync = nullptr;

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

    // 3. VIEW_PHOTO_SETTINGS & VIEW_PHOTO_MOTION
    lv_obj_t *_view_settings = nullptr;
    lv_obj_t *_lbl_int_hdr = nullptr;
    lv_obj_t *_btn_intervals[4] = {};
    lv_obj_t *_lbl_intervals[4] = {};
    lv_obj_t *_lbl_btn_motion = nullptr;
    lv_obj_t *_lbl_btn_add = nullptr;
    lv_obj_t *_lbl_btn_gsync = nullptr;
    lv_obj_t *_lbl_btn_del = nullptr;
    lv_obj_t *_lbl_btn_del_all = nullptr;

    lv_obj_t *_view_motion = nullptr;
    lv_obj_t *_lbl_mot_hdr = nullptr;
    lv_obj_t *_btn_mot_modes[4] = {};
    lv_obj_t *_lbl_mot_modes[4] = {};
    lv_obj_t *_lbl_mot_desc = nullptr;

    // 4. VIEW_CONFIRM_DELETE & VIEW_CONFIRM_DELETE_ALL
    lv_obj_t *_view_confirm_del = nullptr;
    lv_obj_t *_lbl_del_title = nullptr;
    lv_obj_t *_lbl_del_sub = nullptr;
    lv_obj_t *_view_confirm_del_all = nullptr;
    lv_obj_t *_lbl_del_all_title = nullptr;
    lv_obj_t *_lbl_del_all_sub = nullptr;

    // 5. VIEW_TRANSFER (QR + 2-digit code parallel layout)
    lv_obj_t *_view_transfer = nullptr;
    lv_obj_t *_tx_qrcode = nullptr;
    lv_obj_t *_lbl_tx_ssid = nullptr;
    lv_obj_t *_lbl_tx_url = nullptr;
    lv_obj_t *_lbl_tx_code_hdr = nullptr;
    lv_obj_t *_lbl_tx_code = nullptr;
    lv_obj_t *_lbl_tx_status = nullptr;
    lv_obj_t *_lbl_tx_storage = nullptr;
    std::string _tx_qr_ssid;

    // 6. VIEW_GOOGLE_SYNC
    lv_obj_t *_view_gsync = nullptr;
    lv_obj_t *_lbl_sync_hdr = nullptr;
    lv_obj_t *_lbl_sync_status = nullptr;
    lv_obj_t *_bar_sync = nullptr;
    lv_obj_t *_lbl_sync_detail = nullptr;
    lv_obj_t *_lbl_sync_btn_icon = nullptr;
    uint32_t _sync_done_tick = 0;

    // IMU / Motion runtime state
    lv_timer_t *_imu_timer = nullptr;
    int32_t _applied_ofs_x = 0;
    int32_t _applied_ofs_y = 0;
    int32_t _applied_rot_ddeg = 0;
    float _smooth_dx = 0.0f;
    float _smooth_dy = 0.0f;
    float _smooth_rot_deg = 0.0f;

    // Timers (cleaned in destroy())
    uint32_t _slide_elapsed_ms = 0;
    uint32_t _slide_start_tick = 0;
    bool _slide_completing = false;
    uint32_t _slide_complete_tick = 0;
    lv_timer_t *_slideshow_timer = nullptr;
    lv_timer_t *_overlay_timer = nullptr;
    lv_timer_t *_transfer_timer = nullptr;
    lv_timer_t *_sync_timer = nullptr;
    lv_timer_t *_hint_timer = nullptr;
};

} // namespace photo_app
