#include "ui/photo_ui.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include "esp_log.h"
#include "orb_sys.hpp"
#include "orb_ui_theme.hpp"

namespace photo_app {

namespace {

constexpr const char *TAG = "PhotoUI";
constexpr uint32_t OVERLAY_AUTO_HIDE_MS = 8000;
constexpr uint32_t SLIDE_ARC_TICK_MS = 50;
constexpr uint32_t SLIDE_COMPLETE_HOLD_MS = 120;
constexpr uint32_t IMU_UI_TICK_MS = 40;
constexpr int32_t PARALLAX_MARGIN_PX = 27;
constexpr float RAD_TO_DEG = 57.2957795f;
constexpr float DIAL_INNER_RADIUS_PX = 155.0f;
constexpr float DIAL_OUTER_RADIUS_PX = 233.0f;
constexpr float DIAL_START_DEG = 6.0f;
constexpr uint16_t kIntervalOpts[4] = {5, 10, 30, 60};
constexpr const char *kIntervalLabels[4] = {"5s", "10s", "30s", "60s"};

float wrapDeg180(float deg)
{
    while (deg > 180.0f) deg -= 360.0f;
    while (deg < -180.0f) deg += 360.0f;
    return deg;
}

const char *motionModeName(MotionMode m)
{
    switch (m) {
    case MotionMode::OFF:      return "OFF";
    case MotionMode::PARALLAX: return orb_sys::tr("視差", "Parallax");
    case MotionMode::PORTAL:   return orb_sys::tr("水平維持", "Portal");
    case MotionMode::AUTO:     return orb_sys::tr("視差+水平", "Tilt+Level");
    }
    return "OFF";
}

const char *motionModeDesc(MotionMode m)
{
    switch (m) {
    case MotionMode::OFF:
        return orb_sys::tr("動きなし（固定表示）", "Static photo (no motion)");
    case MotionMode::PARALLAX:
        return orb_sys::tr("傾きで奥行きスライド", "Tilt to shift depth");
    case MotionMode::PORTAL:
        return orb_sys::tr("持ち上げ時に水平を維持", "Keep horizon level");
    case MotionMode::AUTO:
        return orb_sys::tr("平置き=視差 / 縦持ち=水平", "Flat: Parallax / Upright: Level");
    }
    return "";
}

lv_obj_t *createFullscreenRoot(lv_obj_t *parent, uint32_t bg_hex, lv_opa_t opa)
{
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_set_size(root, orb_ui::SCREEN_SIZE, orb_ui::SCREEN_SIZE);
    lv_obj_set_pos(root, 0, 0);
    orb_ui::styleFlatContainer(root, bg_hex, opa, 0, 0);
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
    return root;
}

} // namespace

PhotoUi::~PhotoUi(void)
{
    destroy();
}

bool PhotoUi::begin(lv_obj_t *screen, ExitCallback on_exit, void *exit_ctx)
{
    _screen = screen;
    _on_exit = on_exit;
    _exit_ctx = exit_ctx;
    _paused = false;

    if (!_decoder.allocBuffers()) {
        ESP_LOGE(TAG, "Failed to allocate PSRAM decoder buffers");
        return false;
    }

    PhotoStore::instance().mount();
    _prefs = PhotoStore::instance().loadPrefs();

    lv_obj_set_size(_screen, orb_ui::SCREEN_SIZE, orb_ui::SCREEN_SIZE);
    orb_ui::styleFlatContainer(_screen, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);

    // =========================================================================
    // 1. VIEW_PHOTO (Image + Corrupt fallback + Outer Arc + Touch + Overlay)
    // =========================================================================
    _view_photo = createFullscreenRoot(_screen, orb_ui::COL_BG, LV_OPA_COVER);
    lv_obj_clear_flag(_view_photo, LV_OBJ_FLAG_CLICKABLE);

    _img_obj = lv_image_create(_view_photo);
    lv_obj_set_size(_img_obj, orb_ui::SCREEN_SIZE, orb_ui::SCREEN_SIZE);
    lv_obj_set_pos(_img_obj, 0, 0);
    lv_image_set_inner_align(_img_obj, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_image_set_pivot(_img_obj, orb_ui::SCREEN_SIZE / 2, orb_ui::SCREEN_SIZE / 2);
    lv_image_set_antialias(_img_obj, false);
    lv_obj_add_flag(_img_obj, LV_OBJ_FLAG_HIDDEN);

    _corrupt_box = lv_obj_create(_view_photo);
    lv_obj_set_size(_corrupt_box, 280, 110);
    lv_obj_center(_corrupt_box);
    orb_ui::styleFlatContainer(_corrupt_box, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 16);
    lv_obj_set_flex_flow(_corrupt_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_corrupt_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(_corrupt_box, 6, 0);
    lv_obj_add_flag(_corrupt_box, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *c_title = lv_label_create(_corrupt_box);
    lv_label_set_text(c_title, "Corrupted Image");
    lv_obj_set_style_text_color(c_title, lv_color_hex(orb_ui::COL_DANGER_TEXT), 0);
    lv_obj_set_style_text_font(c_title, &lv_font_montserrat_18, 0);

    _lbl_corrupt_id = lv_label_create(_corrupt_box);
    lv_label_set_text(_lbl_corrupt_id, "");
    lv_obj_set_style_text_color(_lbl_corrupt_id, lv_color_hex(orb_ui::COL_TEXT_META), 0);
    lv_obj_set_style_text_font(_lbl_corrupt_id, &lv_font_montserrat_12, 0);

    // Outer slideshow progress arc (r ~ 223px, width 5px)
    _slide_arc = lv_arc_create(_view_photo);
    lv_obj_set_size(_slide_arc, 452, 452);
    lv_obj_center(_slide_arc);
    lv_arc_set_bg_angles(_slide_arc, 0, 360);
    lv_arc_set_rotation(_slide_arc, 270);
    lv_arc_set_range(_slide_arc, 0, 1000);
    lv_arc_set_value(_slide_arc, 0);
    lv_obj_clear_flag(_slide_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(_slide_arc, 5, LV_PART_MAIN);
    lv_obj_set_style_arc_color(_slide_arc, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(_slide_arc, LV_OPA_10, LV_PART_MAIN);
    lv_obj_set_style_arc_width(_slide_arc, 5, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(_slide_arc, lv_color_hex(orb_ui::COL_ACCENT_TEXT), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(_slide_arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(_slide_arc, true, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(_slide_arc, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(_slide_arc, 0, LV_PART_KNOB);
    lv_obj_add_flag(_slide_arc, LV_OBJ_FLAG_HIDDEN);

    // Fullscreen gesture layer (supports swipe, tap, and outer-ring dial rotation)
    _touch_layer = lv_obj_create(_view_photo);
    lv_obj_set_size(_touch_layer, orb_ui::SCREEN_SIZE, orb_ui::SCREEN_SIZE);
    lv_obj_set_pos(_touch_layer, 0, 0);
    orb_ui::styleFlatContainer(_touch_layer, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_add_flag(_touch_layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(_touch_layer, onTouchEvent, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(_touch_layer, onTouchEvent, LV_EVENT_PRESSING, this);
    lv_obj_add_event_cb(_touch_layer, onTouchEvent, LV_EVENT_RELEASED, this);

    // Tap overlay inside VIEW_PHOTO (also supports left/right swipe to switch photos)
    _photo_overlay = lv_obj_create(_view_photo);
    lv_obj_set_size(_photo_overlay, orb_ui::SCREEN_SIZE, orb_ui::SCREEN_SIZE);
    lv_obj_set_pos(_photo_overlay, 0, 0);
    orb_ui::styleFlatContainer(_photo_overlay, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_add_flag(_photo_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_photo_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(_photo_overlay, onTouchEvent, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(_photo_overlay, onTouchEvent, LV_EVENT_RELEASED, this);

    // Bottom dark gradient scrim for Exif + dock legibility
    static lv_grad_dsc_t s_photo_scrim_grad;
    orb_ui::initBottomScrimGrad(s_photo_scrim_grad, LV_OPA_90);
    lv_obj_t *ov_scrim = lv_obj_create(_photo_overlay);
    lv_obj_set_size(ov_scrim, orb_ui::SCREEN_SIZE, 250);
    lv_obj_align(ov_scrim, LV_ALIGN_BOTTOM_MID, 0, 0);
    orb_ui::styleFlatContainer(ov_scrim, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_set_style_bg_grad(ov_scrim, &s_photo_scrim_grad, 0);
    lv_obj_clear_flag(ov_scrim, LV_OBJ_FLAG_CLICKABLE);

    // Top count indicator pill (y = 28px)
    lv_obj_t *page_pill = lv_obj_create(_photo_overlay);
    lv_obj_set_size(page_pill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(page_pill, LV_ALIGN_TOP_MID, 0, 28);
    orb_ui::styleFlatContainer(page_pill, orb_ui::COL_SURFACE, LV_OPA_80, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(page_pill, 14, 0);
    lv_obj_set_style_pad_ver(page_pill, 5, 0);
    lv_obj_clear_flag(page_pill, LV_OBJ_FLAG_CLICKABLE);

    _lbl_page = lv_label_create(page_pill);
    lv_label_set_text(_lbl_page, "01 / 01");
    lv_obj_set_style_text_color(_lbl_page, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    lv_obj_set_style_text_font(_lbl_page, &lv_font_montserrat_12, 0);

    // Exif 3-line wide container (margin 48px -> w=370px, bottom=126px)
    lv_obj_t *exif_col = lv_obj_create(_photo_overlay);
    lv_obj_set_size(exif_col, 370, LV_SIZE_CONTENT);
    lv_obj_align(exif_col, LV_ALIGN_BOTTOM_MID, 0, -126);
    orb_ui::styleFlatContainer(exif_col, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_row(exif_col, 4, 0);
    lv_obj_set_flex_flow(exif_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(exif_col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(exif_col, LV_OBJ_FLAG_CLICKABLE);

    _lbl_exif_cam = lv_label_create(exif_col);
    lv_obj_set_width(_lbl_exif_cam, 370);
    lv_obj_set_style_text_align(_lbl_exif_cam, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(_lbl_exif_cam, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    lv_obj_set_style_text_font(_lbl_exif_cam, &lv_font_montserrat_18, 0);
    lv_label_set_long_mode(_lbl_exif_cam, LV_LABEL_LONG_DOT);

    _lbl_exif_spec = lv_label_create(exif_col);
    lv_obj_set_width(_lbl_exif_spec, 370);
    lv_obj_set_style_text_align(_lbl_exif_spec, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(_lbl_exif_spec, lv_color_hex(orb_ui::COL_TEXT_SPEC), 0);
    lv_obj_set_style_text_font(_lbl_exif_spec, &lv_font_montserrat_12, 0);
    lv_label_set_long_mode(_lbl_exif_spec, LV_LABEL_LONG_DOT);

    _row_exif_meta = lv_obj_create(exif_col);
    lv_obj_set_size(_row_exif_meta, 370, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(_row_exif_meta, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_row(_row_exif_meta, 3, 0);
    lv_obj_set_flex_flow(_row_exif_meta, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_row_exif_meta, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(_row_exif_meta, LV_OBJ_FLAG_CLICKABLE);

    _lbl_exif_date = lv_label_create(_row_exif_meta);
    lv_obj_set_width(_lbl_exif_date, 340);
    lv_obj_set_style_text_align(_lbl_exif_date, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(_lbl_exif_date, lv_color_hex(orb_ui::COL_TEXT_META), 0);
    lv_obj_set_style_text_font(_lbl_exif_date, &lv_font_montserrat_12, 0);
    lv_label_set_long_mode(_lbl_exif_date, LV_LABEL_LONG_DOT);

    _lbl_exif_memo = lv_label_create(_row_exif_meta);
    lv_obj_set_width(_lbl_exif_memo, 340);
    lv_obj_set_style_text_align(_lbl_exif_memo, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(_lbl_exif_memo, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);
    lv_obj_set_style_text_font(_lbl_exif_memo, &orb_font_jp_12, 0);
    lv_label_set_long_mode(_lbl_exif_memo, LV_LABEL_LONG_DOT);

    _lbl_exif_none = lv_label_create(exif_col);
    lv_label_set_text(_lbl_exif_none, "No Exif Data");
    lv_obj_set_style_text_color(_lbl_exif_none, lv_color_hex(orb_ui::COL_TEXT_META), 0);
    lv_obj_set_style_text_font(_lbl_exif_none, &lv_font_montserrat_12, 0);

    // Bottom 3-button dock (bottom = 58px, 3 x 46x46px, gap = 18px)
    lv_obj_t *dock = lv_obj_create(_photo_overlay);
    lv_obj_set_size(dock, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(dock, LV_ALIGN_BOTTOM_MID, 0, -58);
    orb_ui::styleFlatContainer(dock, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(dock, 18, 0);
    lv_obj_set_flex_flow(dock, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dock, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    _btn_play = orb_ui::makeCircleIconBtn(
        dock, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_PLAY, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (!self) return;
            self->_prefs.slideshow = !self->_prefs.slideshow;
            PhotoStore::instance().savePrefs(self->_prefs);
            self->updateSlideshowControls();
            self->syncSlideshowTimer();
            self->resetOverlayTimer();
        }, this, &_lbl_play_icon);

    orb_ui::makeCircleIconBtn(
        dock, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_SETTINGS, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self) self->showView(ViewId::PHOTO_SETTINGS);
        }, this);

    orb_ui::makeCircleIconBtn(
        dock, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_HOME, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self && self->_on_exit) self->_on_exit(self->_exit_ctx);
        }, this);

    // First-time viewer hint pill (border_width = 0)
    _hint_pill = lv_obj_create(_view_photo);
    lv_obj_set_size(_hint_pill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(_hint_pill, LV_ALIGN_BOTTOM_MID, 0, -24);
    orb_ui::styleFlatContainer(_hint_pill, orb_ui::COL_SURFACE, LV_OPA_90, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(_hint_pill, 14, 0);
    lv_obj_set_style_pad_ver(_hint_pill, 6, 0);
    lv_obj_clear_flag(_hint_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_hint_pill, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *hint_lbl = lv_label_create(_hint_pill);
    lv_label_set_text(hint_lbl, "Swipe: Next  |  Tap: Menu");
    lv_obj_set_style_text_color(hint_lbl, lv_color_hex(orb_ui::COL_TEXT_SPEC), 0);
    lv_obj_set_style_text_font(hint_lbl, &lv_font_montserrat_12, 0);

    // =========================================================================
    // 2. VIEW_PHOTO_SETTINGS (Scrollable 312px column + fixed scrim & Back)
    // =========================================================================
    _view_settings = createFullscreenRoot(_screen, orb_ui::COL_BG, LV_OPA_COVER);

    lv_obj_t *set_col = lv_obj_create(_view_settings);
    lv_obj_set_size(set_col, 312, orb_ui::SCREEN_SIZE);
    lv_obj_align(set_col, LV_ALIGN_TOP_MID, 0, 0);
    orb_ui::styleFlatContainer(set_col, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_add_flag(set_col, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(set_col, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(set_col, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_top(set_col, 48, 0);
    lv_obj_set_style_pad_bottom(set_col, 96, 0);
    lv_obj_set_style_pad_row(set_col, 14, 0);
    lv_obj_set_flex_flow(set_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(set_col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    // 2.1 Interval card (#18181B, r=22, border=0)
    lv_obj_t *int_card = lv_obj_create(set_col);
    lv_obj_set_size(int_card, 312, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(int_card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 12);
    lv_obj_set_style_pad_row(int_card, 8, 0);
    lv_obj_set_flex_flow(int_card, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *int_hdr = lv_obj_create(int_card);
    lv_obj_set_size(int_hdr, LV_PCT(100), LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(int_hdr, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(int_hdr, 8, 0);
    lv_obj_set_flex_flow(int_hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(int_hdr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ic_timer = lv_label_create(int_hdr);
    lv_label_set_text(ic_timer, ORB_ICON_TIMER);
    lv_obj_set_style_text_font(ic_timer, &orb_font_icons_16, 0);
    lv_obj_set_style_text_color(ic_timer, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    _lbl_int_hdr = lv_label_create(int_hdr);
    lv_label_set_text(_lbl_int_hdr, orb_sys::tr("切替間隔", "Interval"));
    lv_obj_set_style_text_font(_lbl_int_hdr, &orb_font_jp_12, 0);
    lv_obj_set_style_text_color(_lbl_int_hdr, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    lv_obj_t *int_row = lv_obj_create(int_card);
    lv_obj_set_size(int_row, LV_PCT(100), LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(int_row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(int_row, 8, 0);
    lv_obj_set_flex_flow(int_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(int_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    for (int i = 0; i < 4; ++i) {
        _btn_intervals[i] = orb_ui::makeCapsuleBtn(
            int_row, 65, 44, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            nullptr, kIntervalLabels[i], &lv_font_montserrat_12, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
                lv_obj_t *btn = static_cast<lv_obj_t *>(lv_event_get_target(e));
                if (!self) return;
                const int idx = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(btn)));
                if (idx >= 0 && idx < 4) {
                    self->_prefs.slide_sec = kIntervalOpts[idx];
                    PhotoStore::instance().savePrefs(self->_prefs);
                    self->_slide_elapsed_ms = 0;
                    self->_slide_completing = false;
                    self->_slide_start_tick = lv_tick_get();
                    if (self->_slide_arc) {
                        lv_arc_set_value(self->_slide_arc, 0);
                    }
                    self->updateSettingsIntervalButtons();
                    self->syncSlideshowTimer();
                }
            }, this, &_lbl_intervals[i]);
        lv_obj_set_style_pad_hor(_btn_intervals[i], 6, 0);
        lv_obj_set_user_data(_btn_intervals[i], reinterpret_cast<void *>(static_cast<intptr_t>(i)));
    }

    // 2.15 Motion button (312 x 46, #27272A -> VIEW_PHOTO_MOTION)
    orb_ui::makeCapsuleBtn(
        set_col, 312, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_COMPASS, "Motion", &orb_font_jp_16, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self) self->showView(ViewId::PHOTO_MOTION);
        }, this, &_lbl_btn_motion);

    // 2.2 Add Photos wide primary button (312 x 48, #0EA5E9)
    orb_ui::makeCapsuleBtn(
        set_col, 312, 48, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_IMAGE_PLUS, "Add Photos", &orb_font_jp_16, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self) self->startTransferMode();
        }, this, &_lbl_btn_add);

    // 2.25 Google Photos Sync button (312 x 46, #27272A, cloud-download icon)
    orb_ui::makeCapsuleBtn(
        set_col, 312, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_CLOUD_DOWN, "Google Photos", &orb_font_jp_16, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self) self->startGoogleSync();
        }, this, &_lbl_btn_gsync);

    // 2.3 Delete row (2 columns, gap = 12px, height = 46px, danger rose)
    lv_obj_t *del_row = lv_obj_create(set_col);
    lv_obj_set_size(del_row, 312, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(del_row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(del_row, 12, 0);
    lv_obj_set_flex_flow(del_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(del_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    orb_ui::makeCapsuleBtn(
        del_row, 150, 46, orb_ui::COL_DANGER_BG, orb_ui::COL_DANGER_PRESSED,
        ORB_ICON_TRASH_2, "Delete Photo", &orb_font_jp_12, orb_ui::COL_DANGER_TEXT,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self) self->showView(ViewId::CONFIRM_DELETE);
        }, this, &_lbl_btn_del);

    orb_ui::makeCapsuleBtn(
        del_row, 150, 46, orb_ui::COL_DANGER_BG, orb_ui::COL_DANGER_PRESSED,
        ORB_ICON_FLAME, "Delete All", &orb_font_jp_12, orb_ui::COL_DANGER_TEXT,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self) self->showView(ViewId::CONFIRM_DELETE_ALL);
        }, this, &_lbl_btn_del_all);

    // 2.4 Fixed bottom scrim + circular arrow-left (46x46)
    static lv_grad_dsc_t s_set_scrim_grad;
    orb_ui::initBottomScrimGrad(s_set_scrim_grad, LV_OPA_COVER);
    lv_obj_t *set_scrim = lv_obj_create(_view_settings);
    lv_obj_set_size(set_scrim, orb_ui::SCREEN_SIZE, 86);
    lv_obj_align(set_scrim, LV_ALIGN_BOTTOM_MID, 0, 0);
    orb_ui::styleFlatContainer(set_scrim, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_set_style_bg_grad(set_scrim, &s_set_scrim_grad, 0);
    lv_obj_clear_flag(set_scrim, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *btn_set_back = orb_ui::makeCircleIconBtn(
        _view_settings, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_ARROW_LEFT, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self) self->showView(ViewId::PHOTO);
        }, this);
    lv_obj_align(btn_set_back, LV_ALIGN_BOTTOM_MID, 0, -24);

    // =========================================================================
    // 2.5 VIEW_PHOTO_MOTION (Mode 2x2 + Description + Back)
    // =========================================================================
    _view_motion = createFullscreenRoot(_screen, orb_ui::COL_BG, LV_OPA_COVER);

    lv_obj_t *mot_col = lv_obj_create(_view_motion);
    lv_obj_set_size(mot_col, 312, LV_SIZE_CONTENT);
    lv_obj_align(mot_col, LV_ALIGN_CENTER, 0, -14);
    orb_ui::styleFlatContainer(mot_col, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_row(mot_col, 14, 0);
    lv_obj_set_flex_flow(mot_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(mot_col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *mot_card = lv_obj_create(mot_col);
    lv_obj_set_size(mot_card, 312, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(mot_card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 14);
    lv_obj_set_style_pad_row(mot_card, 12, 0);
    lv_obj_set_flex_flow(mot_card, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *mot_hdr = lv_obj_create(mot_card);
    lv_obj_set_size(mot_hdr, LV_PCT(100), LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(mot_hdr, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(mot_hdr, 8, 0);
    lv_obj_set_flex_flow(mot_hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(mot_hdr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ic_mot = lv_label_create(mot_hdr);
    lv_label_set_text(ic_mot, ORB_ICON_COMPASS);
    lv_obj_set_style_text_font(ic_mot, &orb_font_icons_16, 0);
    lv_obj_set_style_text_color(ic_mot, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    _lbl_mot_hdr = lv_label_create(mot_hdr);
    lv_label_set_text(_lbl_mot_hdr, orb_sys::tr("モーション", "Motion Mode"));
    lv_obj_set_style_text_font(_lbl_mot_hdr, &orb_font_jp_12, 0);
    lv_obj_set_style_text_color(_lbl_mot_hdr, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    lv_obj_t *mot_grid = lv_obj_create(mot_card);
    lv_obj_set_size(mot_grid, LV_PCT(100), LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(mot_grid, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(mot_grid, 12, 0);
    lv_obj_set_style_pad_row(mot_grid, 12, 0);
    lv_obj_set_flex_flow(mot_grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(mot_grid, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    for (int i = 0; i < 4; ++i) {
        _btn_mot_modes[i] = orb_ui::makeCapsuleBtn(
            mot_grid, 136, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            nullptr, "OFF", &orb_font_jp_12, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
                lv_obj_t *btn = static_cast<lv_obj_t *>(lv_event_get_target(e));
                if (!self) return;
                const int idx = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(btn)));
                if (idx >= 0 && idx < 4) {
                    self->_prefs.motion_mode = static_cast<MotionMode>(idx);
                    PhotoStore::instance().savePrefs(self->_prefs);
                    self->resetPhotoTransform();
                    self->updateMotionControls();
                }
            }, this, &_lbl_mot_modes[i]);
        lv_obj_set_user_data(_btn_mot_modes[i], reinterpret_cast<void *>(static_cast<intptr_t>(i)));
    }

    _lbl_mot_desc = lv_label_create(mot_col);
    lv_obj_set_width(_lbl_mot_desc, 296);
    lv_obj_set_style_text_align(_lbl_mot_desc, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(_lbl_mot_desc, &orb_font_jp_12, 0);
    lv_obj_set_style_text_color(_lbl_mot_desc, lv_color_hex(orb_ui::COL_TEXT_META), 0);
    lv_label_set_text(_lbl_mot_desc, motionModeDesc(_prefs.motion_mode));

    lv_obj_t *btn_mot_back = orb_ui::makeCircleIconBtn(
        _view_motion, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_ARROW_LEFT, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self) self->showView(ViewId::PHOTO_SETTINGS);
        }, this);
    lv_obj_align(btn_mot_back, LV_ALIGN_BOTTOM_MID, 0, -28);

    // =========================================================================
    // 3. VIEW_CONFIRM_DELETE & VIEW_CONFIRM_DELETE_ALL (Borderless #18181B)
    // =========================================================================
    auto buildConfirmModal = [&](lv_obj_t *&out_root, const char *title_txt, lv_obj_t *&out_sub,
                                 const char *confirm_icon, lv_event_cb_t on_confirm, lv_obj_t **out_title = nullptr) {
        out_root = createFullscreenRoot(_screen, orb_ui::COL_BG, LV_OPA_80);
        lv_obj_t *card = lv_obj_create(out_root);
        lv_obj_set_size(card, 296, LV_SIZE_CONTENT);
        lv_obj_center(card);
        orb_ui::styleFlatContainer(card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 20);
        lv_obj_set_style_pad_row(card, 12, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *t = lv_label_create(card);
        lv_label_set_text(t, title_txt);
        lv_obj_set_style_text_font(t, &orb_font_jp_16, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
        if (out_title) *out_title = t;

        out_sub = lv_label_create(card);
        lv_label_set_text(out_sub, "");
        lv_obj_set_style_text_font(out_sub, &orb_font_jp_12, 0);
        lv_obj_set_style_text_color(out_sub, lv_color_hex(orb_ui::COL_TEXT_META), 0);

        lv_obj_t *btn_row = lv_obj_create(card);
        lv_obj_set_size(btn_row, LV_PCT(100), LV_SIZE_CONTENT);
        orb_ui::styleFlatContainer(btn_row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
        lv_obj_set_style_pad_top(btn_row, 6, 0);
        lv_obj_set_style_pad_column(btn_row, 24, 0);
        lv_obj_set_flex_flow(btn_row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(btn_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        orb_ui::makeCircleIconBtn(
            btn_row, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            ORB_ICON_X, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
                if (self) self->showView(ViewId::PHOTO_SETTINGS);
            }, this);

        orb_ui::makeCircleIconBtn(
            btn_row, 48, orb_ui::COL_DANGER_BG, orb_ui::COL_DANGER_PRESSED,
            confirm_icon, orb_ui::COL_DANGER_TEXT, on_confirm, this);
    };

    buildConfirmModal(
        _view_confirm_del, "Delete this photo?", _lbl_del_sub, ORB_ICON_TRASH_2,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (!self || self->_photos.empty()) return;
            std::string del_id = self->_photos[self->_index].id;
            PhotoStore::instance().deletePhoto(del_id);
            size_t prev_idx = self->_index;
            self->_photos = PhotoStore::instance().listPhotos();
            if (self->_photos.empty()) {
                self->_index = 0;
                self->showView(ViewId::EMPTY);
            } else {
                self->_index = std::min(prev_idx, self->_photos.size() - 1);
                self->showView(ViewId::PHOTO);
                self->showCurrentPhoto();
            }
        }, &_lbl_del_title);

    buildConfirmModal(
        _view_confirm_del_all, "Delete all photos?", _lbl_del_all_sub, ORB_ICON_FLAME,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (!self) return;
            PhotoStore::instance().deleteAllPhotos();
            self->_photos.clear();
            self->_index = 0;
            self->_prefs.last_id.clear();
            PhotoStore::instance().savePrefs(self->_prefs);
            self->showView(ViewId::EMPTY);
        }, &_lbl_del_all_title);
    lv_label_set_text(_lbl_del_all_sub, orb_sys::tr("元に戻せません", "Cannot be undone"));
    lv_obj_set_style_text_color(_lbl_del_all_sub, lv_color_hex(orb_ui::COL_DANGER_TEXT), 0);

    // =========================================================================
    // 4. VIEW_EMPTY (0 photos)
    // =========================================================================
    _view_empty = createFullscreenRoot(_screen, orb_ui::COL_BG, LV_OPA_COVER);

    lv_obj_t *empty_col = lv_obj_create(_view_empty);
    lv_obj_set_size(empty_col, 312, LV_SIZE_CONTENT);
    lv_obj_align(empty_col, LV_ALIGN_CENTER, 0, -14);
    orb_ui::styleFlatContainer(empty_col, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_row(empty_col, 14, 0);
    lv_obj_set_flex_flow(empty_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(empty_col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *e_title = lv_label_create(empty_col);
    lv_label_set_text(e_title, "Photo");
    lv_obj_set_style_text_color(e_title, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    lv_obj_set_style_text_font(e_title, &lv_font_montserrat_20, 0);

    _lbl_empty_msg = lv_label_create(empty_col);
    lv_label_set_text(_lbl_empty_msg, orb_sys::tr("写真がありません", "No Photos"));
    lv_obj_set_style_text_color(_lbl_empty_msg, lv_color_hex(orb_ui::COL_TEXT_META), 0);
    lv_obj_set_style_text_font(_lbl_empty_msg, &orb_font_jp_12, 0);

    orb_ui::makeCapsuleBtn(
        empty_col, 256, 48, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_IMAGE_PLUS, "Add Photos", &orb_font_jp_16, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self) self->startTransferMode();
        }, this, &_lbl_empty_add);

    orb_ui::makeCapsuleBtn(
        empty_col, 256, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_CLOUD_DOWN, "Google Photos", &orb_font_jp_16, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self) self->startGoogleSync();
        }, this, &_lbl_empty_sync);

    lv_obj_t *btn_empty_home = orb_ui::makeCircleIconBtn(
        _view_empty, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_HOME, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self && self->_on_exit) self->_on_exit(self->_exit_ctx);
        }, this);
    lv_obj_align(btn_empty_home, LV_ALIGN_BOTTOM_MID, 0, -34);

    // =========================================================================
    // 5. VIEW_TRANSFER (Equatorial 368px QR + 68px Code parallel layout)
    // =========================================================================
    _view_transfer = createFullscreenRoot(_screen, orb_ui::COL_BG, LV_OPA_COVER);

    // Upper header (SSID + URL)
    lv_obj_t *tx_hdr = lv_obj_create(_view_transfer);
    lv_obj_set_size(tx_hdr, 300, LV_SIZE_CONTENT);
    lv_obj_align(tx_hdr, LV_ALIGN_TOP_MID, 0, 68);
    orb_ui::styleFlatContainer(tx_hdr, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_row(tx_hdr, 4, 0);
    lv_obj_set_flex_flow(tx_hdr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(tx_hdr, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ssid_row = lv_obj_create(tx_hdr);
    lv_obj_set_size(ssid_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(ssid_row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(ssid_row, 8, 0);
    lv_obj_set_flex_flow(ssid_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ssid_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ic_wifi = lv_label_create(ssid_row);
    lv_label_set_text(ic_wifi, ORB_ICON_WIFI);
    lv_obj_set_style_text_font(ic_wifi, &orb_font_icons_16, 0);
    lv_obj_set_style_text_color(ic_wifi, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    _lbl_tx_ssid = lv_label_create(ssid_row);
    lv_label_set_text(_lbl_tx_ssid, "PhotoOrb-0000");
    lv_obj_set_style_text_font(_lbl_tx_ssid, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(_lbl_tx_ssid, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

    _lbl_tx_url = lv_label_create(tx_hdr);
    lv_label_set_text(_lbl_tx_url, "http://192.168.4.1");
    lv_obj_set_style_text_font(_lbl_tx_url, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(_lbl_tx_url, lv_color_hex(orb_ui::COL_TEXT_SPEC), 0);

    // Central parallel cards (total width 368px, gap 16px, height 176px)
    lv_obj_t *tx_mid = lv_obj_create(_view_transfer);
    lv_obj_set_size(tx_mid, 368, 176);
    lv_obj_center(tx_mid);
    orb_ui::styleFlatContainer(tx_mid, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(tx_mid, 16, 0);
    lv_obj_set_flex_flow(tx_mid, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tx_mid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    // Left: 176x176 white rounded QR card (r=24, pad=11)
    lv_obj_t *qr_card = lv_obj_create(tx_mid);
    lv_obj_set_size(qr_card, 176, 176);
    orb_ui::styleFlatContainer(qr_card, 0xFFFFFF, LV_OPA_COVER, 24, 11);

    _tx_qrcode = lv_qrcode_create(qr_card);
    lv_qrcode_set_size(_tx_qrcode, 154);
    lv_qrcode_set_dark_color(_tx_qrcode, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(_tx_qrcode, lv_color_hex(0xFFFFFF));
    lv_qrcode_set_quiet_zone(_tx_qrcode, true);
    lv_obj_center(_tx_qrcode);

    // Right: 176x176 dark surface code card (#18181B, r=24, border=0)
    lv_obj_t *code_card = lv_obj_create(tx_mid);
    lv_obj_set_size(code_card, 176, 176);
    orb_ui::styleFlatContainer(code_card, orb_ui::COL_SURFACE, LV_OPA_COVER, 24, 14);
    lv_obj_set_flex_flow(code_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(code_card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *code_hdr = lv_obj_create(code_card);
    lv_obj_set_size(code_hdr, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(code_hdr, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(code_hdr, 6, 0);
    lv_obj_set_flex_flow(code_hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(code_hdr, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ic_key = lv_label_create(code_hdr);
    lv_label_set_text(ic_key, ORB_ICON_KEY_ROUND);
    lv_obj_set_style_text_font(ic_key, &orb_font_icons_16, 0);
    lv_obj_set_style_text_color(ic_key, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    _lbl_tx_code_hdr = lv_label_create(code_hdr);
    lv_label_set_text(_lbl_tx_code_hdr, orb_sys::tr("認証コード", "Code"));
    lv_obj_set_style_text_font(_lbl_tx_code_hdr, &orb_font_jp_12, 0);
    lv_obj_set_style_text_color(_lbl_tx_code_hdr, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    _lbl_tx_code = lv_label_create(code_card);
    lv_label_set_text(_lbl_tx_code, "00");
    lv_obj_set_style_text_font(_lbl_tx_code, &orb_font_hero_68, 0);
    lv_obj_set_style_text_color(_lbl_tx_code, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

    _lbl_tx_status = lv_label_create(code_card);
    lv_label_set_text(_lbl_tx_status, orb_sys::tr("接続待機中", "Waiting"));
    lv_obj_set_width(_lbl_tx_status, 148);
    lv_obj_set_style_text_align(_lbl_tx_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(_lbl_tx_status, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(_lbl_tx_status, &orb_font_jp_12, 0);
    lv_obj_set_style_text_color(_lbl_tx_status, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    // Lower storage summary + bottom Back button
    _lbl_tx_storage = lv_label_create(_view_transfer);
    lv_label_set_text(_lbl_tx_storage, "0 photos");
    lv_obj_set_width(_lbl_tx_storage, 260);
    lv_obj_set_style_text_align(_lbl_tx_storage, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(_lbl_tx_storage, LV_LABEL_LONG_DOT);
    lv_obj_align(_lbl_tx_storage, LV_ALIGN_BOTTOM_MID, 0, -96);
    lv_obj_set_style_text_font(_lbl_tx_storage, &orb_font_jp_12, 0);
    lv_obj_set_style_text_color(_lbl_tx_storage, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    lv_obj_t *btn_tx_back = orb_ui::makeCircleIconBtn(
        _view_transfer, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_ARROW_LEFT, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self) self->stopTransferMode();
        }, this);
    lv_obj_align(btn_tx_back, LV_ALIGN_BOTTOM_MID, 0, -34);

    // =========================================================================
    // 6. VIEW_GOOGLE_SYNC (Shared Album Batch Sync Progress)
    // =========================================================================
    _view_gsync = createFullscreenRoot(_screen, orb_ui::COL_BG, LV_OPA_COVER);

    lv_obj_t *sync_hdr = lv_obj_create(_view_gsync);
    lv_obj_set_size(sync_hdr, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(sync_hdr, LV_ALIGN_TOP_MID, 0, 82);
    orb_ui::styleFlatContainer(sync_hdr, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(sync_hdr, 8, 0);
    lv_obj_set_flex_flow(sync_hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sync_hdr, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ic_sync = lv_label_create(sync_hdr);
    lv_label_set_text(ic_sync, ORB_ICON_CLOUD_DOWN);
    lv_obj_set_style_text_font(ic_sync, &orb_font_icons_22, 0);
    lv_obj_set_style_text_color(ic_sync, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    _lbl_sync_hdr = lv_label_create(sync_hdr);
    lv_label_set_text(_lbl_sync_hdr, orb_sys::tr("Google フォト同期", "Google Photos"));
    lv_obj_set_style_text_font(_lbl_sync_hdr, &orb_font_jp_16, 0);
    lv_obj_set_style_text_color(_lbl_sync_hdr, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

    lv_obj_t *sync_card = lv_obj_create(_view_gsync);
    lv_obj_set_size(sync_card, 304, LV_SIZE_CONTENT);
    lv_obj_align(sync_card, LV_ALIGN_CENTER, 0, -4);
    orb_ui::styleFlatContainer(sync_card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 18);
    lv_obj_set_style_pad_row(sync_card, 12, 0);
    lv_obj_set_flex_flow(sync_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(sync_card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    _lbl_sync_status = lv_label_create(sync_card);
    lv_obj_set_width(_lbl_sync_status, 268);
    lv_obj_set_style_text_align(_lbl_sync_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(_lbl_sync_status, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(_lbl_sync_status, &orb_font_jp_16, 0);
    lv_obj_set_style_text_color(_lbl_sync_status, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    lv_label_set_text(_lbl_sync_status, "");

    _bar_sync = lv_bar_create(sync_card);
    lv_obj_set_size(_bar_sync, 268, 8);
    lv_bar_set_range(_bar_sync, 0, 100);
    lv_bar_set_value(_bar_sync, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(_bar_sync, lv_color_hex(orb_ui::COL_SURFACE_ALT), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(_bar_sync, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(_bar_sync, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(_bar_sync, lv_color_hex(orb_ui::COL_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(_bar_sync, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(_bar_sync, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);

    _lbl_sync_detail = lv_label_create(sync_card);
    lv_obj_set_width(_lbl_sync_detail, 268);
    lv_obj_set_style_text_align(_lbl_sync_detail, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(_lbl_sync_detail, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(_lbl_sync_detail, &orb_font_jp_12, 0);
    lv_obj_set_style_text_color(_lbl_sync_detail, lv_color_hex(orb_ui::COL_TEXT_META), 0);
    lv_label_set_text(_lbl_sync_detail, "");

    lv_obj_t *btn_sync_act = orb_ui::makeCircleIconBtn(
        _view_gsync, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_X, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
            if (self) self->stopGoogleSync(true);
        }, this, &_lbl_sync_btn_icon);
    lv_obj_align(btn_sync_act, LV_ALIGN_BOTTOM_MID, 0, -34);

    _hint_shown = false;
    updateLocalizedLabels();
    updateSlideshowControls();
    updateSettingsIntervalButtons();
    updateMotionControls();
    reloadPhotosAndDisplay(_prefs.last_id);
    orb_sys::registerPreSleepCallback([](void *ctx) {
        auto *self = static_cast<PhotoUi *>(ctx);
        if (!self) return;
        if (self->_view == ViewId::TRANSFER) {
            self->stopTransferMode();
        }
        if (self->_view == ViewId::GOOGLE_SYNC) {
            self->stopGoogleSync(true);
        }
    }, this);
    return true;
}

void PhotoUi::destroy(void)
{
    orb_sys::registerPreSleepCallback(nullptr, nullptr);
    orb_sys::setImuSuspended(true);
    _screen = nullptr;
    stopTransferMode();
    stopGoogleSync(false);

    if (_slideshow_timer) {
        lv_timer_del(_slideshow_timer);
        _slideshow_timer = nullptr;
    }
    if (_overlay_timer) {
        lv_timer_del(_overlay_timer);
        _overlay_timer = nullptr;
    }
    if (_transfer_timer) {
        lv_timer_del(_transfer_timer);
        _transfer_timer = nullptr;
    }
    if (_sync_timer) {
        lv_timer_del(_sync_timer);
        _sync_timer = nullptr;
    }
    if (_hint_timer) {
        lv_timer_del(_hint_timer);
        _hint_timer = nullptr;
    }
    if (_imu_timer) {
        lv_timer_del(_imu_timer);
        _imu_timer = nullptr;
    }

    _decoder.releaseBuffers();
    _photos.clear();

    _view_empty = nullptr;
    _lbl_empty_msg = nullptr;
    _lbl_empty_add = nullptr;
    _lbl_empty_sync = nullptr;
    _view_photo = nullptr;
    _img_obj = nullptr;
    _corrupt_box = nullptr;
    _lbl_corrupt_id = nullptr;
    _slide_arc = nullptr;
    _touch_layer = nullptr;
    _photo_overlay = nullptr;
    _lbl_page = nullptr;
    _lbl_exif_cam = nullptr;
    _lbl_exif_spec = nullptr;
    _row_exif_meta = nullptr;
    _lbl_exif_date = nullptr;
    _lbl_exif_memo = nullptr;
    _lbl_exif_none = nullptr;
    _btn_play = nullptr;
    _lbl_play_icon = nullptr;
    _hint_pill = nullptr;
    _hint_shown = false;
    _view_settings = nullptr;
    _lbl_int_hdr = nullptr;
    for (int i = 0; i < 4; ++i) {
        _btn_intervals[i] = nullptr;
        _lbl_intervals[i] = nullptr;
    }
    _lbl_btn_motion = nullptr;
    _lbl_btn_add = nullptr;
    _lbl_btn_gsync = nullptr;
    _lbl_btn_del = nullptr;
    _lbl_btn_del_all = nullptr;
    _view_motion = nullptr;
    _lbl_mot_hdr = nullptr;
    for (int i = 0; i < 4; ++i) {
        _btn_mot_modes[i] = nullptr;
        _lbl_mot_modes[i] = nullptr;
    }
    _lbl_mot_desc = nullptr;
    _view_confirm_del = nullptr;
    _lbl_del_title = nullptr;
    _lbl_del_sub = nullptr;
    _view_confirm_del_all = nullptr;
    _lbl_del_all_title = nullptr;
    _lbl_del_all_sub = nullptr;
    _view_transfer = nullptr;
    _tx_qrcode = nullptr;
    _lbl_tx_ssid = nullptr;
    _lbl_tx_url = nullptr;
    _lbl_tx_code_hdr = nullptr;
    _lbl_tx_code = nullptr;
    _lbl_tx_status = nullptr;
    _lbl_tx_storage = nullptr;
    _tx_qr_ssid.clear();
    _view_gsync = nullptr;
    _lbl_sync_hdr = nullptr;
    _lbl_sync_status = nullptr;
    _bar_sync = nullptr;
    _lbl_sync_detail = nullptr;
    _lbl_sync_btn_icon = nullptr;
    _sync_done_tick = 0;
    _slide_elapsed_ms = 0;
    _slide_start_tick = 0;
    _slide_completing = false;
    _slide_complete_tick = 0;
}

void PhotoUi::onPause(void)
{
    _paused = true;
    if (_view == ViewId::TRANSFER) {
        stopTransferMode();
    }
    if (_view == ViewId::GOOGLE_SYNC) {
        stopGoogleSync(false);
    }
    showOverlay(false);
    syncSlideshowTimer();
    syncImuTimer();
}

void PhotoUi::onResume(void)
{
    _paused = false;
    updateLocalizedLabels();
    updateMotionControls();
    reloadPhotosAndDisplay(_prefs.last_id);
}

bool PhotoUi::handleBack(void)
{
    if (_view == ViewId::CONFIRM_DELETE || _view == ViewId::CONFIRM_DELETE_ALL) {
        showView(ViewId::PHOTO_SETTINGS);
        return true;
    }
    if (_view == ViewId::PHOTO_MOTION) {
        showView(ViewId::PHOTO_SETTINGS);
        return true;
    }
    if (_view == ViewId::PHOTO_SETTINGS) {
        showView(ViewId::PHOTO);
        return true;
    }
    if (_view == ViewId::TRANSFER) {
        stopTransferMode();
        return true;
    }
    if (_view == ViewId::GOOGLE_SYNC) {
        stopGoogleSync(true);
        return true;
    }
    if (_view == ViewId::PHOTO && _photo_overlay && !lv_obj_has_flag(_photo_overlay, LV_OBJ_FLAG_HIDDEN)) {
        showOverlay(false);
        return true;
    }
    return false;
}

void PhotoUi::showView(ViewId view)
{
    _view = view;
    if (!_screen) return;

    auto setHidden = [](lv_obj_t *obj, bool hide) {
        if (!obj) return;
        if (hide) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    };

    const bool is_modal = (view == ViewId::CONFIRM_DELETE || view == ViewId::CONFIRM_DELETE_ALL);

    // Always clear photo image source when leaving VIEW_PHOTO to avoid CO5300 ghosting
    if (view != ViewId::PHOTO && _img_obj) {
        hideHint();
        showOverlay(false);
        lv_obj_add_flag(_img_obj, LV_OBJ_FLAG_HIDDEN);
        lv_image_set_src(_img_obj, nullptr);
        if (_corrupt_box) lv_obj_add_flag(_corrupt_box, LV_OBJ_FLAG_HIDDEN);
    }

    setHidden(_view_empty, view != ViewId::EMPTY);
    setHidden(_view_photo, view != ViewId::PHOTO);
    setHidden(_view_settings, !(view == ViewId::PHOTO_SETTINGS || is_modal));
    setHidden(_view_motion, view != ViewId::PHOTO_MOTION);
    setHidden(_view_confirm_del, view != ViewId::CONFIRM_DELETE);
    setHidden(_view_confirm_del_all, view != ViewId::CONFIRM_DELETE_ALL);
    setHidden(_view_transfer, view != ViewId::TRANSFER);
    setHidden(_view_gsync, view != ViewId::GOOGLE_SYNC);

    updateLocalizedLabels();

    if (view == ViewId::PHOTO) {
        if (_img_obj && lv_image_get_src(_img_obj) == nullptr && !_photos.empty()) {
            if (!_corrupted_current && _current_dsc.data != nullptr) {
                lv_image_set_src(_img_obj, &_current_dsc);
                lv_obj_clear_flag(_img_obj, LV_OBJ_FLAG_HIDDEN);
                resetPhotoTransform();
            } else {
                showCurrentPhoto();
            }
        }
        updateSlideshowControls();
    } else if (view == ViewId::PHOTO_SETTINGS) {
        updateSettingsIntervalButtons();
        updateMotionControls();
        lv_obj_move_foreground(_view_settings);
    } else if (view == ViewId::PHOTO_MOTION) {
        updateMotionControls();
        lv_obj_move_foreground(_view_motion);
    } else if (view == ViewId::CONFIRM_DELETE) {
        if (_lbl_del_sub) {
            lv_label_set_text_fmt(_lbl_del_sub, "%02u / %02u",
                                  static_cast<unsigned>(_index + 1), static_cast<unsigned>(_photos.size()));
        }
        lv_obj_move_foreground(_view_confirm_del);
    } else if (view == ViewId::CONFIRM_DELETE_ALL) {
        if (_lbl_del_all_title) {
            if (orb_sys::getLanguage() == orb_sys::Language::JA) {
                lv_label_set_text_fmt(_lbl_del_all_title, "全 %u 枚を削除?", static_cast<unsigned>(_photos.size()));
            } else {
                lv_label_set_text_fmt(_lbl_del_all_title, "Delete all %u photos?", static_cast<unsigned>(_photos.size()));
            }
        }
        lv_obj_move_foreground(_view_confirm_del_all);
    } else if (view == ViewId::EMPTY) {
        lv_obj_move_foreground(_view_empty);
    } else if (view == ViewId::TRANSFER) {
        lv_obj_move_foreground(_view_transfer);
    } else if (view == ViewId::GOOGLE_SYNC) {
        lv_obj_move_foreground(_view_gsync);
    }

    lv_obj_invalidate(_screen);
    syncSlideshowTimer();
    syncImuTimer();
}

void PhotoUi::reloadPhotosAndDisplay(const std::string &prefer_id)
{
    PhotoStore::instance().scan();
    _photos = PhotoStore::instance().listPhotos();

    if (_photos.empty()) {
        _index = 0;
        showView(ViewId::EMPTY);
        return;
    }

    _index = 0;
    if (!prefer_id.empty()) {
        for (size_t i = 0; i < _photos.size(); ++i) {
            if (_photos[i].id == prefer_id) {
                _index = i;
                break;
            }
        }
    }
    showView(ViewId::PHOTO);
    showCurrentPhoto();
}

void PhotoUi::showCurrentPhoto(void)
{
    if (_photos.empty()) {
        showView(ViewId::EMPTY);
        return;
    }
    if (_index >= _photos.size()) {
        _index = 0;
    }

    const PhotoMeta &m = _photos[_index];
    std::string path = PhotoStore::makeJpegPath(m.id);
    if (_decoder.decodeFile(path.c_str(), _current_dsc)) {
        _corrupted_current = false;
        lv_image_set_src(_img_obj, &_current_dsc);
        lv_obj_clear_flag(_img_obj, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(_corrupt_box, LV_OBJ_FLAG_HIDDEN);
        resetPhotoTransform();
        if (!_hint_shown) {
            showHintOnce();
        }
    } else {
        _corrupted_current = true;
        lv_obj_add_flag(_img_obj, LV_OBJ_FLAG_HIDDEN);
        lv_image_set_src(_img_obj, nullptr);
        lv_label_set_text_fmt(_lbl_corrupt_id, "ID: %s", m.id.c_str());
        lv_obj_clear_flag(_corrupt_box, LV_OBJ_FLAG_HIDDEN);
    }

    if (_prefs.last_id != m.id) {
        _prefs.last_id = m.id;
        PhotoStore::instance().savePrefs(_prefs);
    }
    _slide_elapsed_ms = 0;
    _slide_completing = false;
    _slide_start_tick = lv_tick_get();
    if (_slide_arc) {
        lv_arc_set_value(_slide_arc, 0);
        lv_obj_invalidate(_slide_arc);
    }
    if (_slideshow_timer) {
        lv_timer_reset(_slideshow_timer);
    }
    updateOverlayContent();
}

void PhotoUi::stepPhoto(int delta, bool from_slideshow)
{
    if (_photos.size() <= 1) {
        return;
    }
    const size_t n = _photos.size();
    if (!from_slideshow) {
        if (delta >= 0) {
            _index = (_index + static_cast<size_t>(delta)) % n;
        } else {
            _index = (_index + n - (static_cast<size_t>(-delta) % n)) % n;
        }
        showCurrentPhoto();
        syncSlideshowTimer();
        return;
    }

    for (size_t attempt = 0; attempt < n; ++attempt) {
        _index = (_index + 1) % n;
        showCurrentPhoto();
        if (!_corrupted_current) {
            return;
        }
    }
    _prefs.slideshow = false;
    PhotoStore::instance().savePrefs(_prefs);
    updateSlideshowControls();
    syncSlideshowTimer();
}

void PhotoUi::showOverlay(bool show, uint32_t auto_hide_ms)
{
    if (!_photo_overlay) return;
    if (show && _view == ViewId::PHOTO && !_photos.empty()) {
        if (_slideshow_timer && !_slide_completing) {
            const uint32_t total_ms = static_cast<uint32_t>(_prefs.slide_sec) * 1000U;
            const uint32_t cap = (total_ms > 50U) ? (total_ms - 50U) : 0U;
            _slide_elapsed_ms = std::min(cap, _slide_elapsed_ms + lv_tick_elaps(_slide_start_tick));
        }
        hideHint();
        updateOverlayContent();
        updateSlideshowControls();
        lv_obj_clear_flag(_photo_overlay, LV_OBJ_FLAG_HIDDEN);
        resetOverlayTimer(auto_hide_ms);
    } else {
        lv_obj_add_flag(_photo_overlay, LV_OBJ_FLAG_HIDDEN);
        if (_overlay_timer) {
            lv_timer_del(_overlay_timer);
            _overlay_timer = nullptr;
        }
    }
    syncSlideshowTimer();
}

void PhotoUi::resetOverlayTimer(uint32_t timeout_ms)
{
    if (_overlay_timer) {
        lv_timer_del(_overlay_timer);
        _overlay_timer = nullptr;
    }
    if (_photo_overlay && !lv_obj_has_flag(_photo_overlay, LV_OBJ_FLAG_HIDDEN)) {
        _overlay_timer = lv_timer_create(onOverlayTimer, timeout_ms, this);
        lv_timer_set_repeat_count(_overlay_timer, 1);
    }
}

void PhotoUi::updateOverlayContent(void)
{
    if (_photos.empty() || !_lbl_page) return;
    const PhotoMeta &m = _photos[_index];
    lv_label_set_text_fmt(_lbl_page, "%02u / %02u",
                          static_cast<unsigned>(_index + 1), static_cast<unsigned>(_photos.size()));

    auto setRow = [](lv_obj_t *lbl, const std::string &val) {
        if (val.empty()) {
            lv_obj_add_flag(lbl, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_label_set_text(lbl, val.c_str());
            lv_obj_clear_flag(lbl, LV_OBJ_FLAG_HIDDEN);
        }
    };

    std::string spec;
    auto appendSpec = [&](const std::string &s) {
        if (s.empty()) return;
        if (!spec.empty()) spec += " " ORB_BULLET " ";
        spec += s;
    };
    appendSpec(m.focal_length);
    appendSpec(m.aperture);
    appendSpec(m.shutter);
    appendSpec(m.iso);

    std::string cam_line = m.camera;
    if (!m.lens.empty()) {
        if (!cam_line.empty()) cam_line += " " ORB_BULLET " ";
        cam_line += m.lens;
    }

    setRow(_lbl_exif_cam, cam_line);
    setRow(_lbl_exif_spec, spec);
    setRow(_lbl_exif_date, m.date);
    setRow(_lbl_exif_memo, m.memo);

    const bool has_meta_row = !m.date.empty() || !m.memo.empty();
    if (has_meta_row) lv_obj_clear_flag(_row_exif_meta, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(_row_exif_meta, LV_OBJ_FLAG_HIDDEN);

    const bool any = !cam_line.empty() || !spec.empty() || has_meta_row;
    if (any) lv_obj_add_flag(_lbl_exif_none, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(_lbl_exif_none, LV_OBJ_FLAG_HIDDEN);
}

void PhotoUi::updateSlideshowControls(void)
{
    if (_lbl_play_icon) {
        lv_label_set_text(_lbl_play_icon, _prefs.slideshow ? ORB_ICON_PAUSE : ORB_ICON_PLAY);
    }
    if (_btn_play) {
        lv_obj_set_style_bg_color(
            _btn_play,
            lv_color_hex(_prefs.slideshow ? orb_ui::COL_ACCENT : orb_ui::COL_SURFACE_ALT), 0);
        lv_obj_set_style_bg_color(
            _btn_play,
            lv_color_hex(_prefs.slideshow ? orb_ui::COL_ACCENT_PRESSED : orb_ui::COL_SURFACE_PRESSED), LV_STATE_PRESSED);
    }
}

void PhotoUi::updateSettingsIntervalButtons(void)
{
    for (int i = 0; i < 4; ++i) {
        if (!_btn_intervals[i]) continue;
        const bool sel = (kIntervalOpts[i] == _prefs.slide_sec);
        lv_obj_set_style_bg_color(
            _btn_intervals[i],
            lv_color_hex(sel ? orb_ui::COL_ACCENT : orb_ui::COL_SURFACE_ALT), 0);
        lv_obj_set_style_bg_color(
            _btn_intervals[i],
            lv_color_hex(sel ? orb_ui::COL_ACCENT_PRESSED : orb_ui::COL_SURFACE_PRESSED), LV_STATE_PRESSED);
    }
}

void PhotoUi::syncSlideshowTimer(void)
{
    const bool show_arc = (!_paused && _view == ViewId::PHOTO && _prefs.slideshow && _photos.size() > 1);
    const bool overlay_open = _photo_overlay && !lv_obj_has_flag(_photo_overlay, LV_OBJ_FLAG_HIDDEN);
    const uint32_t total_ms = static_cast<uint32_t>(_prefs.slide_sec) * 1000U;

    if (_slideshow_timer) {
        if (show_arc && overlay_open && !_slide_completing && total_ms > 0) {
            const uint32_t el = _slide_elapsed_ms + lv_tick_elaps(_slide_start_tick);
            _slide_elapsed_ms = (el < total_ms) ? el : (total_ms - 1U);
        }
        lv_timer_del(_slideshow_timer);
        _slideshow_timer = nullptr;
    }

    if (_slide_arc) {
        if (show_arc) {
            lv_obj_clear_flag(_slide_arc, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(_slide_arc, LV_OBJ_FLAG_HIDDEN);
            _slide_elapsed_ms = 0;
            _slide_completing = false;
            lv_arc_set_value(_slide_arc, 0);
        }
    }

    if (show_arc && !overlay_open) {
        _slide_completing = false;
        _slide_start_tick = lv_tick_get();
        _slideshow_timer = lv_timer_create(onSlideshowTimer, SLIDE_ARC_TICK_MS, this);
    }
}

void PhotoUi::startTransferMode(void)
{
    if (_view == ViewId::TRANSFER) {
        return;
    }
    _tx_qr_ssid.clear();
    showView(ViewId::TRANSFER);
    if (_lbl_tx_ssid) {
        lv_label_set_text(_lbl_tx_ssid, "Starting...");
    }
    if (_lbl_tx_code) {
        lv_label_set_text(_lbl_tx_code, "--");
    }
    if (_lbl_tx_status) {
        lv_label_set_text(_lbl_tx_status, "Starting Wi-Fi...");
        lv_obj_set_style_text_color(_lbl_tx_status, lv_color_hex(orb_ui::COL_TEXT_META), 0);
    }
    lv_refr_now(nullptr);

    if (!_server.start(onServerStateChanged, onServerStopRequested, this)) {
        std::string err = _server.getLastError();
        if (err.empty()) {
            err = "Start failed";
        }
        ESP_LOGE(TAG, "Failed to start TransferServer: %s", err.c_str());
        if (_lbl_tx_ssid) {
            lv_label_set_text(_lbl_tx_ssid, "Wi-Fi Error");
        }
        if (_lbl_tx_code) {
            lv_label_set_text(_lbl_tx_code, "!!");
        }
        if (_lbl_tx_status) {
            lv_label_set_text(_lbl_tx_status, err.c_str());
            lv_obj_set_style_text_color(_lbl_tx_status, lv_color_hex(orb_ui::COL_DANGER_TEXT), 0);
        }
        if (_view_transfer) {
            lv_obj_invalidate(_view_transfer);
        }
        return;
    }
    if (!_transfer_timer) {
        _transfer_timer = lv_timer_create(onTransferTickTimer, 1000, this);
    }
    refreshTransferUi();
}

void PhotoUi::stopTransferMode(void)
{
    if (_transfer_timer) {
        lv_timer_del(_transfer_timer);
        _transfer_timer = nullptr;
    }
    if (_sync_timer) {
        lv_timer_del(_sync_timer);
        _sync_timer = nullptr;
    }
    if (_server.isRunning()) {
        _server.stop();
    }
    if (_screen && _view == ViewId::TRANSFER) {
        PhotoStore::instance().scan();
        auto list = PhotoStore::instance().listPhotos();
        std::string target = list.empty() ? "" : list.back().id;
        reloadPhotosAndDisplay(target);
    }
}

void PhotoUi::refreshTransferUi(void)
{
    if (!_view_transfer || _view != ViewId::TRANSFER) {
        return;
    }
    TransferUiState st = _server.getUiState();
    lv_label_set_text(_lbl_tx_ssid, st.ssid.c_str());
    lv_label_set_text(_lbl_tx_code, st.code.c_str());

    const char *short_status = st.sta_connected
        ? orb_sys::tr("接続済", "Connected")
        : orb_sys::tr("接続待機中", "Waiting");
    if (!st.status_text.empty() && st.status_text != "Waiting for Wi-Fi...") {
        short_status = st.status_text.c_str();
    }
    lv_label_set_text(_lbl_tx_status, short_status);
    lv_obj_set_style_text_color(
        _lbl_tx_status,
        lv_color_hex(st.sta_connected ? orb_ui::COL_ACCENT_TEXT : orb_ui::COL_TEXT_META), 0);

    if (!st.ssid.empty() && st.ssid != _tx_qr_ssid && _tx_qrcode) {
        std::string qr_payload = "WIFI:T:nopass;S:" + st.ssid + ";;";
        lv_qrcode_update(_tx_qrcode, qr_payload.c_str(), static_cast<uint32_t>(qr_payload.size()));
        _tx_qr_ssid = st.ssid;
    }

    StorageInfo si = PhotoStore::instance().getStorageInfo();
    const unsigned free_mb_x10 = static_cast<unsigned>((si.free_bytes * 10ULL) / (1024ULL * 1024ULL));
    lv_label_set_text_fmt(
        _lbl_tx_storage, "%u photos | %u.%u MB free",
        static_cast<unsigned>(si.photo_count), free_mb_x10 / 10U, free_mb_x10 % 10U
    );
}

void PhotoUi::showHintOnce(void)
{
    if (!_hint_pill || _hint_shown) return;
    _hint_shown = true;
    lv_obj_clear_flag(_hint_pill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(_hint_pill);
    if (_hint_timer) {
        lv_timer_del(_hint_timer);
    }
    _hint_timer = lv_timer_create(onHintTimer, 3500, this);
    lv_timer_set_repeat_count(_hint_timer, 1);
}

void PhotoUi::hideHint(void)
{
    if (_hint_timer) {
        lv_timer_del(_hint_timer);
        _hint_timer = nullptr;
    }
    if (_hint_pill) {
        lv_obj_add_flag(_hint_pill, LV_OBJ_FLAG_HIDDEN);
    }
}

void PhotoUi::onTouchEvent(lv_event_t *e)
{
    auto *self = static_cast<PhotoUi *>(lv_event_get_user_data(e));
    if (!self || self->_view != ViewId::PHOTO) {
        return;
    }
    lv_obj_t *target = static_cast<lv_obj_t *>(lv_event_get_target(e));
    if (target != self->_touch_layer && target != self->_photo_overlay) {
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;

    lv_point_t pt = {};
    lv_indev_get_point(indev, &pt);

    const bool is_photo_surface = (target == self->_touch_layer) && !self->_corrupted_current && self->_img_obj != nullptr;
    constexpr float cx = static_cast<float>(orb_ui::SCREEN_SIZE) * 0.5f;
    constexpr float cy = static_cast<float>(orb_ui::SCREEN_SIZE) * 0.5f;

    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        self->hideHint();
        self->_press_pt = pt;
        self->_pressing = true;
        self->_dial_armed = false;
        self->_dial_active = false;
        self->_dial_accum_deg = 0.0f;

        if (is_photo_surface) {
            const float rx = static_cast<float>(pt.x) - cx;
            const float ry = static_cast<float>(pt.y) - cy;
            const float r = std::hypot(rx, ry);
            if (r >= DIAL_INNER_RADIUS_PX && r <= DIAL_OUTER_RADIUS_PX) {
                self->_dial_armed = true;
                self->_dial_last_angle_deg = std::atan2(ry, rx) * RAD_TO_DEG;
            }
        }
    } else if (code == LV_EVENT_PRESSING && self->_pressing && self->_dial_armed && is_photo_surface) {
        const float rx = static_cast<float>(pt.x) - cx;
        const float ry = static_cast<float>(pt.y) - cy;
        const float r = std::hypot(rx, ry);
        if (r < 40.0f) {
            return;
        }
        const float cur_angle = std::atan2(ry, rx) * RAD_TO_DEG;
        const float delta = wrapDeg180(cur_angle - self->_dial_last_angle_deg);
        self->_dial_last_angle_deg = cur_angle;
        self->_dial_accum_deg += delta;

        if (!self->_dial_active) {
            if (std::fabs(self->_dial_accum_deg) >= DIAL_START_DEG) {
                self->_dial_active = true;
                self->_manual_rot_offset = wrapDeg180(self->_manual_rot_offset + self->_dial_accum_deg);
                self->_smooth_rot_deg = self->_portal_base_rot_deg + self->_manual_rot_offset;
                self->applyPhotoRotationDeg(self->_smooth_rot_deg, false);
            }
        } else {
            self->_manual_rot_offset = wrapDeg180(self->_manual_rot_offset + delta);
            self->_smooth_rot_deg = self->_portal_base_rot_deg + self->_manual_rot_offset;
            self->applyPhotoRotationDeg(self->_smooth_rot_deg, false);
        }
    } else if (code == LV_EVENT_RELEASED && self->_pressing) {
        self->_pressing = false;
        const bool was_dial = self->_dial_active;
        self->_dial_armed = false;
        self->_dial_active = false;
        if (was_dial) {
            self->_smooth_rot_deg = self->_portal_base_rot_deg + self->_manual_rot_offset;
            self->applyPhotoRotationDeg(self->_smooth_rot_deg, true);
            return;
        }

        const int dx = pt.x - self->_press_pt.x;
        const int dy = pt.y - self->_press_pt.y;
        const int adx = std::abs(dx);
        const int ady = std::abs(dy);

        if (adx >= 50 && adx * 2 > ady * 3) {
            self->stepPhoto(dx < 0 ? 1 : -1, false);
            if (self->_photo_overlay && !lv_obj_has_flag(self->_photo_overlay, LV_OBJ_FLAG_HIDDEN)) {
                self->resetOverlayTimer();
            }
        } else if (adx < 15 && ady < 15) {
            const bool is_hidden = lv_obj_has_flag(self->_photo_overlay, LV_OBJ_FLAG_HIDDEN);
            self->showOverlay(is_hidden);
        }
    }
}

void PhotoUi::onSlideshowTimer(lv_timer_t *t)
{
    auto *self = static_cast<PhotoUi *>(lv_timer_get_user_data(t));
    if (!self) return;

    if (orb_sys::isDisplaySleeping()) {
        self->_slide_start_tick = lv_tick_get();
        if (self->_slide_completing) {
            self->_slide_complete_tick = lv_tick_get();
        }
        return;
    }

    const uint32_t total_ms = static_cast<uint32_t>(self->_prefs.slide_sec) * 1000U;
    if (total_ms == 0) return;

    if (self->_slide_completing) {
        if (lv_tick_elaps(self->_slide_complete_tick) >= SLIDE_COMPLETE_HOLD_MS) {
            self->_slide_completing = false;
            self->_slide_elapsed_ms = 0;
            self->stepPhoto(1, true);
        }
        return;
    }

    const uint32_t elapsed = self->_slide_elapsed_ms + lv_tick_elaps(self->_slide_start_tick);
    if (elapsed >= total_ms) {
        self->_slide_completing = true;
        self->_slide_complete_tick = lv_tick_get();
        if (self->_slide_arc) {
            lv_arc_set_value(self->_slide_arc, 1000);
            lv_obj_invalidate(self->_slide_arc);
        }
    } else if (self->_slide_arc) {
        int32_t val = static_cast<int32_t>((elapsed * 1000ULL) / total_ms);
        if (val > 999) val = 999;
        lv_arc_set_value(self->_slide_arc, val);
    }
}

void PhotoUi::onOverlayTimer(lv_timer_t *t)
{
    auto *self = static_cast<PhotoUi *>(lv_timer_get_user_data(t));
    if (self) {
        self->_overlay_timer = nullptr;
        self->showOverlay(false);
    }
}

void PhotoUi::onTransferTickTimer(lv_timer_t *t)
{
    auto *self = static_cast<PhotoUi *>(lv_timer_get_user_data(t));
    if (!self) return;
    if (self->_server.tick()) {
        self->stopTransferMode();
        return;
    }
    self->refreshTransferUi();
}

void PhotoUi::onHintTimer(lv_timer_t *t)
{
    auto *self = static_cast<PhotoUi *>(lv_timer_get_user_data(t));
    if (self) {
        self->_hint_timer = nullptr;
        if (self->_hint_pill) {
            lv_obj_add_flag(self->_hint_pill, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void PhotoUi::onServerStateChanged(void *user_data)
{
    auto *self = static_cast<PhotoUi *>(user_data);
    if (self) {
        self->refreshTransferUi();
    }
}

void PhotoUi::onServerStopRequested(void *user_data)
{
    auto *self = static_cast<PhotoUi *>(user_data);
    if (self) {
        self->stopTransferMode();
    }
}

void PhotoUi::syncImuTimer(void)
{
    const bool need_imu = (!_paused && _view == ViewId::PHOTO && !_photos.empty());
    orb_sys::setImuSuspended(!need_imu || _prefs.motion_mode == MotionMode::OFF);
    if (!need_imu) {
        if (_imu_timer) {
            lv_timer_del(_imu_timer);
            _imu_timer = nullptr;
        }
        return;
    }
    if (!_imu_timer) {
        _imu_timer = lv_timer_create(onImuTimer, IMU_UI_TICK_MS, this);
    }
}

void PhotoUi::resetPhotoTransform(void)
{
    if (!_img_obj) {
        return;
    }
    const int32_t base_ofs = (_current_dsc.header.w >= PhotoDecoder::PARALLAX_DIM) ? -PARALLAX_MARGIN_PX : 0;
    _smooth_dx = 0.0f;
    _smooth_dy = 0.0f;
    _smooth_rot_deg = 0.0f;
    _manual_rot_offset = 0.0f;
    _portal_base_rot_deg = 0.0f;
    _dial_armed = false;
    _dial_active = false;
    _applied_ofs_x = base_ofs;
    _applied_ofs_y = base_ofs;
    _applied_rot_ddeg = 0;
    lv_image_set_offset_x(_img_obj, base_ofs);
    lv_image_set_offset_y(_img_obj, base_ofs);
    lv_image_set_rotation(_img_obj, 0);
}

void PhotoUi::applyPhotoRotationDeg(float deg, bool force)
{
    if (!_img_obj) {
        return;
    }
    while (deg < 0.0f) deg += 360.0f;
    while (deg >= 360.0f) deg -= 360.0f;
    int32_t ddeg = static_cast<int32_t>(std::lround(deg * 10.0f)) % 3600;
    if (ddeg < 0) ddeg += 3600;
    int32_t ddiff = std::abs(ddeg - _applied_rot_ddeg);
    if (ddiff > 1800) ddiff = 3600 - ddiff;
    if (force || ddiff >= 15) {
        _applied_rot_ddeg = ddeg;
        lv_image_set_rotation(_img_obj, ddeg);
    }
}

void PhotoUi::updateMotionControls(void)
{
    const char *mode_labels[4] = {
        "OFF",
        orb_sys::tr("視差", "Parallax"),
        orb_sys::tr("水平維持", "Portal"),
        orb_sys::tr("視差+水平", "Tilt+Level"),
    };
    for (int i = 0; i < 4; ++i) {
        if (_lbl_mot_modes[i]) {
            lv_label_set_text(_lbl_mot_modes[i], mode_labels[i]);
        }
        if (_btn_mot_modes[i]) {
            const bool sel = (static_cast<int>(_prefs.motion_mode) == i);
            lv_obj_set_style_bg_color(
                _btn_mot_modes[i],
                lv_color_hex(sel ? orb_ui::COL_ACCENT : orb_ui::COL_SURFACE_ALT), 0);
            lv_obj_set_style_bg_color(
                _btn_mot_modes[i],
                lv_color_hex(sel ? orb_ui::COL_ACCENT_PRESSED : orb_ui::COL_SURFACE_PRESSED), LV_STATE_PRESSED);
        }
    }
    if (_lbl_mot_desc) {
        lv_label_set_text(_lbl_mot_desc, motionModeDesc(_prefs.motion_mode));
    }
    if (_lbl_btn_motion) {
        lv_label_set_text_fmt(_lbl_btn_motion, "%s: %s",
                              orb_sys::tr("モーション", "Motion"),
                              motionModeName(_prefs.motion_mode));
    }
}

void PhotoUi::updateLocalizedLabels(void)
{
    if (_lbl_int_hdr) lv_label_set_text(_lbl_int_hdr, orb_sys::tr("切替間隔", "Interval"));
    if (_lbl_btn_add) lv_label_set_text(_lbl_btn_add, orb_sys::tr("写真を追加", "Add Photos"));
    if (_lbl_btn_gsync) lv_label_set_text(_lbl_btn_gsync, orb_sys::tr("Google フォト同期", "Google Photos"));
    if (_lbl_btn_del) lv_label_set_text(_lbl_btn_del, orb_sys::tr("この写真を削除", "Delete Photo"));
    if (_lbl_btn_del_all) lv_label_set_text(_lbl_btn_del_all, orb_sys::tr("すべて削除", "Delete All"));
    if (_lbl_mot_hdr) lv_label_set_text(_lbl_mot_hdr, orb_sys::tr("モーション", "Motion Mode"));
    if (_lbl_mot_desc) lv_label_set_text(_lbl_mot_desc, motionModeDesc(_prefs.motion_mode));
    if (_lbl_del_title) lv_label_set_text(_lbl_del_title, orb_sys::tr("この写真を削除?", "Delete this photo?"));
    if (_lbl_del_all_sub) lv_label_set_text(_lbl_del_all_sub, orb_sys::tr("元に戻せません", "Cannot be undone"));
    if (_lbl_empty_msg) lv_label_set_text(_lbl_empty_msg, orb_sys::tr("写真がありません", "No Photos"));
    if (_lbl_empty_add) lv_label_set_text(_lbl_empty_add, orb_sys::tr("写真を追加", "Add Photos"));
    if (_lbl_empty_sync) lv_label_set_text(_lbl_empty_sync, orb_sys::tr("Google フォト同期", "Google Photos"));
    if (_lbl_sync_hdr) lv_label_set_text(_lbl_sync_hdr, orb_sys::tr("Google フォト同期", "Google Photos"));
    if (_lbl_tx_code_hdr) lv_label_set_text(_lbl_tx_code_hdr, orb_sys::tr("認証コード", "Code"));
    if (_lbl_btn_motion) {
        lv_label_set_text_fmt(_lbl_btn_motion, "%s: %s",
                              orb_sys::tr("モーション", "Motion"),
                              motionModeName(_prefs.motion_mode));
    }
}

void PhotoUi::startGoogleSync(void)
{
    if (_view == ViewId::GOOGLE_SYNC) {
        return;
    }
    _sync_done_tick = 0;
    showView(ViewId::GOOGLE_SYNC);
    if (_bar_sync) {
        lv_bar_set_value(_bar_sync, 5, LV_ANIM_OFF);
    }
    if (_lbl_sync_btn_icon) {
        lv_label_set_text(_lbl_sync_btn_icon, ORB_ICON_X);
    }
    _gphoto_sync.start();
    if (!_sync_timer) {
        _sync_timer = lv_timer_create(onSyncTickTimer, 200, this);
    }
    refreshGoogleSyncUi();
}

void PhotoUi::stopGoogleSync(bool return_to_photos)
{
    if (_sync_timer) {
        lv_timer_del(_sync_timer);
        _sync_timer = nullptr;
    }
    const SyncProgress last_prog = _gphoto_sync.getProgress();
    if (_gphoto_sync.isRunning()) {
        _gphoto_sync.requestCancel();
        _gphoto_sync.waitStopped(3000);
    }
    _sync_done_tick = 0;
    if (return_to_photos && _screen) {
        if (!last_prog.last_saved_id.empty()) {
            reloadPhotosAndDisplay(last_prog.last_saved_id);
        } else {
            reloadPhotosAndDisplay(_prefs.last_id);
        }
    }
}

void PhotoUi::onSyncTickTimer(lv_timer_t *t)
{
    auto *self = static_cast<PhotoUi *>(lv_timer_get_user_data(t));
    if (self) {
        self->refreshGoogleSyncUi();
    }
}

void PhotoUi::refreshGoogleSyncUi(void)
{
    if (_view != ViewId::GOOGLE_SYNC || !_screen) {
        return;
    }
    const SyncProgress p = _gphoto_sync.getProgress();

    if (p.state == SyncState::CONNECTING_WIFI) {
        if (_lbl_sync_status) {
            lv_label_set_text(_lbl_sync_status, orb_sys::tr("Wi-Fi 接続中...", "Connecting Wi-Fi..."));
            lv_obj_set_style_text_color(_lbl_sync_status, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
        }
        if (_lbl_sync_detail) {
            lv_label_set_text(_lbl_sync_detail, orb_sys::tr("しばらくお待ちください", "Please wait"));
            lv_obj_set_style_text_color(_lbl_sync_detail, lv_color_hex(orb_ui::COL_TEXT_META), 0);
        }
        if (_bar_sync) lv_bar_set_value(_bar_sync, 12, LV_ANIM_OFF);
        if (_lbl_sync_btn_icon) lv_label_set_text(_lbl_sync_btn_icon, ORB_ICON_X);
    } else if (p.state == SyncState::FETCHING_ALBUM) {
        if (_lbl_sync_status) {
            lv_label_set_text(_lbl_sync_status, orb_sys::tr("アルバム解析中...", "Reading album..."));
            lv_obj_set_style_text_color(_lbl_sync_status, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
        }
        if (_lbl_sync_detail) {
            lv_label_set_text(_lbl_sync_detail, orb_sys::tr("画像一覧を取得中", "Fetching photo list"));
            lv_obj_set_style_text_color(_lbl_sync_detail, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);
        }
        if (_bar_sync) lv_bar_set_value(_bar_sync, 25, LV_ANIM_OFF);
        if (_lbl_sync_btn_icon) lv_label_set_text(_lbl_sync_btn_icon, ORB_ICON_X);
    } else if (p.state == SyncState::DOWNLOADING) {
        if (_lbl_sync_status) {
            lv_label_set_text_fmt(_lbl_sync_status, "%s %u / %u...",
                                  orb_sys::tr("同期中", "Syncing"),
                                  static_cast<unsigned>(p.current),
                                  static_cast<unsigned>(p.total));
            lv_obj_set_style_text_color(_lbl_sync_status, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
        }
        if (_lbl_sync_detail) {
            lv_label_set_text_fmt(_lbl_sync_detail, "+%u  |  %s %u",
                                  static_cast<unsigned>(p.added),
                                  orb_sys::tr("済", "Skip"),
                                  static_cast<unsigned>(p.skipped));
            lv_obj_set_style_text_color(_lbl_sync_detail, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);
        }
        if (_bar_sync && p.total > 0) {
            int pct = 25 + static_cast<int>((p.current * 75U) / p.total);
            if (pct > 100) pct = 100;
            lv_bar_set_value(_bar_sync, pct, LV_ANIM_OFF);
        }
        if (_lbl_sync_btn_icon) lv_label_set_text(_lbl_sync_btn_icon, ORB_ICON_X);
    } else if (p.state == SyncState::DONE) {
        if (_lbl_sync_status) {
            if (p.added > 0) {
                lv_label_set_text_fmt(_lbl_sync_status, "%s (+%u)",
                                      orb_sys::tr("同期完了", "Sync Done"),
                                      static_cast<unsigned>(p.added));
            } else {
                lv_label_set_text(_lbl_sync_status, orb_sys::tr("最新です", "Up to date"));
            }
            lv_obj_set_style_text_color(_lbl_sync_status, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);
        }
        if (_lbl_sync_detail) {
            lv_label_set_text_fmt(_lbl_sync_detail, "%s %u | %s %u",
                                  orb_sys::tr("新規", "New"), static_cast<unsigned>(p.added),
                                  orb_sys::tr("済", "Skip"), static_cast<unsigned>(p.skipped));
            lv_obj_set_style_text_color(_lbl_sync_detail, lv_color_hex(orb_ui::COL_TEXT_META), 0);
        }
        if (_bar_sync) lv_bar_set_value(_bar_sync, 100, LV_ANIM_OFF);
        if (_lbl_sync_btn_icon) lv_label_set_text(_lbl_sync_btn_icon, ORB_ICON_ARROW_LEFT);

        if (_sync_done_tick == 0) {
            _sync_done_tick = lv_tick_get();
        } else if (lv_tick_elaps(_sync_done_tick) >= 1200) {
            stopGoogleSync(true);
            return;
        }
    } else if (p.state == SyncState::ERROR) {
        if (_bar_sync) lv_bar_set_value(_bar_sync, 0, LV_ANIM_OFF);
        if (_lbl_sync_btn_icon) lv_label_set_text(_lbl_sync_btn_icon, ORB_ICON_ARROW_LEFT);
        if (_lbl_sync_status) {
            lv_obj_set_style_text_color(_lbl_sync_status, lv_color_hex(orb_ui::COL_DANGER_TEXT), 0);
            if (p.error_code == "no_wifi") {
                lv_label_set_text(_lbl_sync_status, orb_sys::tr("Wi-Fi 未設定", "Wi-Fi Not Set"));
            } else if (p.error_code == "no_url") {
                lv_label_set_text(_lbl_sync_status, orb_sys::tr("URL 未登録", "No Album URL"));
            } else if (p.error_code == "wifi_fail") {
                lv_label_set_text(_lbl_sync_status, orb_sys::tr("Wi-Fi 接続失敗", "Wi-Fi Failed"));
            } else if (p.error_code == "no_photos") {
                lv_label_set_text(_lbl_sync_status, orb_sys::tr("画像が見つかりません", "No Photos Found"));
            } else {
                lv_label_set_text(_lbl_sync_status, orb_sys::tr("同期失敗", "Sync Failed"));
            }
        }
        if (_lbl_sync_detail) {
            lv_obj_set_style_text_color(_lbl_sync_detail, lv_color_hex(orb_ui::COL_TEXT_META), 0);
            if (p.error_code == "no_wifi") {
                lv_label_set_text(_lbl_sync_detail, orb_sys::tr("設定 > Wi-Fi で接続先を登録", "Configure Wi-Fi in Setting"));
            } else if (p.error_code == "no_url") {
                lv_label_set_text(_lbl_sync_detail, orb_sys::tr("写真追加のWeb画面でURL登録", "Set URL in Add Photos web UI"));
            } else if (!p.detail.empty()) {
                lv_label_set_text(_lbl_sync_detail, p.detail.c_str());
            } else {
                lv_label_set_text(_lbl_sync_detail, orb_sys::tr("通信環境を確認してください", "Check network & album link"));
            }
        }
        if (_sync_timer) {
            lv_timer_del(_sync_timer);
            _sync_timer = nullptr;
        }
    } else if (p.state == SyncState::CANCELLED) {
        stopGoogleSync(true);
        return;
    }
}

void PhotoUi::onImuTimer(lv_timer_t *t)
{
    auto *self = static_cast<PhotoUi *>(lv_timer_get_user_data(t));
    if (!self || self->_paused || self->_view != ViewId::PHOTO || self->_photos.empty() || orb_sys::isDisplaySleeping()) {
        return;
    }

    if (self->_corrupted_current || !self->_img_obj) {
        return;
    }

    // Pause heavy photo transforms while overlay is open for snappy UI
    const bool overlay_open = self->_photo_overlay && !lv_obj_has_flag(self->_photo_overlay, LV_OBJ_FLAG_HIDDEN);
    if (overlay_open) {
        return;
    }

    const orb_sys::ImuState imu = orb_sys::getImuState();
    if (!imu.valid) {
        return;
    }

    // Determine active photo expression mode
    MotionMode active = self->_prefs.motion_mode;
    if (active == MotionMode::AUTO) {
        active = (imu.posture == orb_sys::ImuPosture::VERTICAL) ? MotionMode::PORTAL : MotionMode::PARALLAX;
    }

    const bool has_parallax_margin = (self->_current_dsc.header.w >= PhotoDecoder::PARALLAX_DIM);
    const int32_t base_ofs = has_parallax_margin ? -PARALLAX_MARGIN_PX : 0;

    // 1. Smoothly ease parallax offset (active in PARALLAX with 520x520, else ease back to 0)
    float target_dx = 0.0f;
    float target_dy = 0.0f;
    if (active == MotionMode::PARALLAX && has_parallax_margin) {
        target_dx = std::max(-27.0f, std::min(27.0f, (imu.roll_deg / 35.0f) * 27.0f));
        target_dy = std::max(-27.0f, std::min(27.0f, (imu.pitch_deg / 35.0f) * 27.0f));
    }
    self->_smooth_dx = 0.72f * self->_smooth_dx + 0.28f * target_dx;
    self->_smooth_dy = 0.72f * self->_smooth_dy + 0.28f * target_dy;
    if (std::fabs(self->_smooth_dx) < 0.25f && target_dx == 0.0f) self->_smooth_dx = 0.0f;
    if (std::fabs(self->_smooth_dy) < 0.25f && target_dy == 0.0f) self->_smooth_dy = 0.0f;

    const int32_t ox = base_ofs + static_cast<int32_t>(std::lround(self->_smooth_dx));
    const int32_t oy = base_ofs + static_cast<int32_t>(std::lround(self->_smooth_dy));
    if (ox != self->_applied_ofs_x) {
        self->_applied_ofs_x = ox;
        lv_image_set_offset_x(self->_img_obj, ox);
    }
    if (oy != self->_applied_ofs_y) {
        self->_applied_ofs_y = oy;
        lv_image_set_offset_y(self->_img_obj, oy);
    }

    // 2. Smoothly animate rotation toward (portal_base + manual_rot_offset)
    const bool portal_active = (active == MotionMode::PORTAL);
    self->_portal_base_rot_deg = portal_active ? (-imu.gravity_angle_deg) : 0.0f;

    if (self->_dial_active) {
        // Real-time tracking while finger drags outer ring
        self->_smooth_rot_deg = self->_portal_base_rot_deg + self->_manual_rot_offset;
        self->applyPhotoRotationDeg(self->_smooth_rot_deg, false);
        return;
    }

    // When Portal horizontal lock is active, smoothly decay manual_rot_offset back to 0 (~300ms)
    if (portal_active && self->_manual_rot_offset != 0.0f) {
        self->_manual_rot_offset *= 0.82f;
        if (std::fabs(self->_manual_rot_offset) < 0.8f) {
            self->_manual_rot_offset = 0.0f;
        }
    }

    const float target_deg = self->_portal_base_rot_deg + self->_manual_rot_offset;
    float diff = wrapDeg180(target_deg - self->_smooth_rot_deg);

    if (std::fabs(diff) >= 1.5f) {
        // Rate-limited ease-out (max 12 deg per 40ms tick) for smooth transition on lift/lay-down
        float step = diff * 0.22f;
        if (step > 12.0f) step = 12.0f;
        if (step < -12.0f) step = -12.0f;
        self->_smooth_rot_deg += step;
        while (self->_smooth_rot_deg < 0.0f) self->_smooth_rot_deg += 360.0f;
        while (self->_smooth_rot_deg >= 360.0f) self->_smooth_rot_deg -= 360.0f;
        self->applyPhotoRotationDeg(self->_smooth_rot_deg, false);
    } else if (!portal_active && self->_manual_rot_offset == 0.0f && self->_applied_rot_ddeg != 0) {
        self->_smooth_rot_deg = 0.0f;
        self->applyPhotoRotationDeg(0.0f, true);
    }
}

} // namespace photo_app
