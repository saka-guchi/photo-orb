#pragma once

#include <stdint.h>
#include "lvgl.h"

namespace watch_app {

using ExitCallback = void (*)(void *ctx);

class WatchUi {
public:
    WatchUi() = default;
    ~WatchUi();

    bool begin(lv_obj_t *screen, ExitCallback exit_cb, void *exit_ctx);
    void onPause(void);
    void onResume(void);
    bool handleBack(void);
    void destroy(void);

private:
    enum class View : uint8_t {
        FRONT = 0,
        BACK  = 1,
    };

    bool decodeBackgrounds(void);
    void freeBackgrounds(void);
    bool decodeEmbeddedJpegToPsram(const uint8_t *jpg_data, size_t jpg_len,
                                   uint8_t **out_buf, lv_image_dsc_t &out_dsc);

    void buildFrontView(void);
    void buildBackView(void);
    void buildOverlay(void);

    void showView(View view);
    void switchToView(View target);
    void setOverlayVisible(bool visible);
    void refreshOverlayControls(void);

    void chronoToggleStartPause(void);
    void chronoReset(void);
    void chronoMonoStep(void);
    int64_t getChronoElapsedUs(void) const;

    void updateFrontHands(void);
    void updateBackMechanics(int64_t now_us);

    static void onAnimTick(lv_timer_t *timer);
    static void onOverlayAutoHide(lv_timer_t *timer);
    static void onRootTouchEvent(lv_event_t *e);
    static void onBtnPlayPause(lv_event_t *e);
    static void onBtnReset(lv_event_t *e);
    static void onBtnHome(lv_event_t *e);

    lv_obj_t *_screen = nullptr;
    ExitCallback _exit_cb = nullptr;
    void *_exit_ctx = nullptr;

    uint8_t *_front_buf = nullptr;
    uint8_t *_back_buf = nullptr;
    lv_image_dsc_t _front_dsc = {};
    lv_image_dsc_t _back_dsc = {};

    lv_obj_t *_root = nullptr;
    lv_obj_t *_front_view = nullptr;
    lv_obj_t *_front_bg_img = nullptr;
    lv_obj_t *_front_sprites = nullptr;
    lv_obj_t *_img_hand_hour = nullptr;
    lv_obj_t *_img_hand_min = nullptr;
    lv_obj_t *_img_hand_sub = nullptr;
    lv_obj_t *_img_hand_sec = nullptr;

    lv_obj_t *_back_view = nullptr;
    lv_obj_t *_back_bg_img = nullptr;
    lv_obj_t *_back_sprites = nullptr;
    lv_obj_t *_img_escape = nullptr;
    lv_obj_t *_img_fourth = nullptr;
    lv_obj_t *_img_chrono_wheel = nullptr;
    lv_obj_t *_img_col_wheel = nullptr;
    lv_obj_t *_img_lever = nullptr;
    lv_obj_t *_img_balance = nullptr;
    lv_obj_t *_img_hairspring = nullptr;
    lv_obj_t *_img_balance_cock = nullptr;

    lv_obj_t *_overlay = nullptr;
    lv_obj_t *_lbl_chrono_time = nullptr;
    lv_obj_t *_lbl_swipe_hint = nullptr;
    lv_obj_t *_btn_play_pause = nullptr;
    lv_obj_t *_lbl_play_pause = nullptr;

    lv_timer_t *_anim_timer = nullptr;
    lv_timer_t *_overlay_timer = nullptr;

    View _view = View::FRONT;
    bool _overlay_visible = false;
    bool _paused = false;

    // Touch gesture tracking
    bool _touch_active = false;
    lv_point_t _touch_start = {};
    lv_point_t _touch_last = {};

    // Smooth mechanical animation state (back view)
    float _col_wheel_deg = 0.0f;
    float _lever_deg = 0.0f;
    int64_t _escape_last_step_us = 0;
    int32_t _escape_step_idx = 0;
    int64_t _last_tick_us = 0;
    float _fourth_deg = 0.0f;
    float _chrono_wheel_deg = 0.0f;
};

} // namespace watch_app
