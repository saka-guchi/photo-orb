#include "ui/watch_ui.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "orb_sys.hpp"
#include "orb_ui_theme.hpp"
#include "watch_assets_layout.h"

extern const uint8_t watch_dial_front_jpg_start[] asm("_binary_watch_dial_front_jpg_start");
extern const uint8_t watch_dial_front_jpg_end[]   asm("_binary_watch_dial_front_jpg_end");
extern const uint8_t watch_movement_back_jpg_start[] asm("_binary_watch_movement_back_jpg_start");
extern const uint8_t watch_movement_back_jpg_end[]   asm("_binary_watch_movement_back_jpg_end");

namespace watch_app {

namespace {

constexpr const char *TAG = "WatchUi";
constexpr size_t FRAME_BYTES = static_cast<size_t>(WATCH_SCREEN_SIZE) * WATCH_SCREEN_SIZE * 2;
constexpr uint32_t ANIM_PERIOD_MS = 33;          // ~30 fps
constexpr uint32_t OVERLAY_AUTO_HIDE_MS = 5000;
constexpr float TWO_PI = 6.28318530718f;

enum class ChronoState : uint8_t {
    STOPPED_ZERO = 0,
    RUNNING      = 1,
    PAUSED       = 2,
};

// Persistent chronograph state survives screen sleep and app exit/reopen
struct PersistentChrono {
    ChronoState state = ChronoState::STOPPED_ZERO;
    int64_t start_us = 0;
    int64_t accumulated_us = 0;
    int column_notch = 0;
};

PersistentChrono s_chrono;

lv_obj_t *createSprite(lv_obj_t *parent, const lv_image_dsc_t *src,
                       lv_coord_t pos_x, lv_coord_t pos_y,
                       lv_coord_t pivot_x, lv_coord_t pivot_y)
{
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, src);
    lv_obj_set_pos(img, pos_x, pos_y);
    lv_image_set_pivot(img, pivot_x, pivot_y);
    lv_image_set_antialias(img, true);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return img;
}

int32_t degToTenth(float deg)
{
    float wrapped = std::fmod(deg, 360.0f);
    if (wrapped < 0.0f) {
        wrapped += 360.0f;
    }
    return static_cast<int32_t>(std::lround(wrapped * 10.0f)) % 3600;
}

} // namespace

WatchUi::~WatchUi()
{
    destroy();
}

bool WatchUi::decodeEmbeddedJpegToPsram(const uint8_t *jpg_data, size_t jpg_len,
                                        uint8_t **out_buf, lv_image_dsc_t &out_dsc)
{
    if (!jpg_data || jpg_len == 0 || !out_buf) {
        return false;
    }

    uint8_t *buf = static_cast<uint8_t *>(
        heap_caps_aligned_alloc(16, FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (!buf) {
        ESP_LOGE(TAG, "PSRAM alloc failed (%u B)", static_cast<unsigned>(FRAME_BYTES));
        return false;
    }
    std::memset(buf, 0, FRAME_BYTES);

    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    cfg.scale = {.width = 0, .height = 0};
    cfg.clipper = {.width = 0, .height = 0};
    cfg.rotate = JPEG_ROTATE_0D;
    cfg.block_enable = false;

    jpeg_dec_handle_t dec = nullptr;
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK || !dec) {
        ESP_LOGE(TAG, "jpeg_dec_open failed");
        heap_caps_free(buf);
        return false;
    }

    jpeg_dec_io_t io = {};
    io.inbuf = const_cast<uint8_t *>(jpg_data);
    io.inbuf_len = static_cast<int>(jpg_len);
    io.outbuf = buf;

    jpeg_dec_header_info_t hdr = {};
    jpeg_error_t err = jpeg_dec_parse_header(dec, &io, &hdr);
    if (err == JPEG_ERR_OK && hdr.width == WATCH_SCREEN_SIZE && hdr.height == WATCH_SCREEN_SIZE) {
        err = jpeg_dec_process(dec, &io);
    } else {
        ESP_LOGE(TAG, "Unexpected JPEG header: err=%d %dx%d", static_cast<int>(err), hdr.width, hdr.height);
        err = JPEG_ERR_FAIL;
    }
    jpeg_dec_close(dec);

    if (err != JPEG_ERR_OK) {
        heap_caps_free(buf);
        return false;
    }

    *out_buf = buf;
    out_dsc = {};
    out_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    out_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    out_dsc.header.flags = 0;
    out_dsc.header.w = WATCH_SCREEN_SIZE;
    out_dsc.header.h = WATCH_SCREEN_SIZE;
    out_dsc.header.stride = WATCH_SCREEN_SIZE * 2;
    out_dsc.data_size = FRAME_BYTES;
    out_dsc.data = buf;
    return true;
}

bool WatchUi::decodeBackgrounds(void)
{
    const size_t front_len = static_cast<size_t>(watch_dial_front_jpg_end - watch_dial_front_jpg_start);
    const size_t back_len = static_cast<size_t>(watch_movement_back_jpg_end - watch_movement_back_jpg_start);

    if (!decodeEmbeddedJpegToPsram(watch_dial_front_jpg_start, front_len, &_front_buf, _front_dsc)) {
        freeBackgrounds();
        return false;
    }
    if (!decodeEmbeddedJpegToPsram(watch_movement_back_jpg_start, back_len, &_back_buf, _back_dsc)) {
        freeBackgrounds();
        return false;
    }
    return true;
}

void WatchUi::freeBackgrounds(void)
{
    if (_front_buf) {
        heap_caps_free(_front_buf);
        _front_buf = nullptr;
    }
    if (_back_buf) {
        heap_caps_free(_back_buf);
        _back_buf = nullptr;
    }
    _front_dsc = {};
    _back_dsc = {};
}

bool WatchUi::begin(lv_obj_t *screen, ExitCallback exit_cb, void *exit_ctx)
{
    destroy();
    if (!screen) {
        return false;
    }
    _screen = screen;
    _exit_cb = exit_cb;
    _exit_ctx = exit_ctx;
    _view = View::FRONT;
    _overlay_visible = false;
    _paused = false;

    if (!decodeBackgrounds()) {
        ESP_LOGE(TAG, "Failed to decode watch backgrounds into PSRAM");
        return false;
    }

    // Root circular 466x466 clipped container
    _root = lv_obj_create(_screen);
    lv_obj_set_size(_root, WATCH_SCREEN_SIZE, WATCH_SCREEN_SIZE);
    lv_obj_center(_root);
    orb_ui::styleFlatContainer(_root, orb_ui::COL_BG, LV_OPA_COVER, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(_root, true, 0);
    lv_obj_add_flag(_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(_root, onRootTouchEvent, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(_root, onRootTouchEvent, LV_EVENT_PRESSING, this);
    lv_obj_add_event_cb(_root, onRootTouchEvent, LV_EVENT_RELEASED, this);

    buildFrontView();
    buildBackView();
    buildOverlay();

    // Sync initial mechanical positions from persistent chrono state
    _col_wheel_deg = static_cast<float>(s_chrono.column_notch * 40);
    _lever_deg = (s_chrono.state == ChronoState::RUNNING) ? 9.0f : 0.0f;
    _last_tick_us = esp_timer_get_time();
    _escape_last_step_us = _last_tick_us;

    showView(View::FRONT);
    updateFrontHands();
    updateBackMechanics(_last_tick_us);

    _anim_timer = lv_timer_create(onAnimTick, ANIM_PERIOD_MS, this);
    return true;
}

void WatchUi::buildFrontView(void)
{
    _front_view = lv_obj_create(_root);
    lv_obj_set_size(_front_view, WATCH_SCREEN_SIZE, WATCH_SCREEN_SIZE);
    lv_obj_center(_front_view);
    orb_ui::styleFlatContainer(_front_view, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_clear_flag(_front_view, LV_OBJ_FLAG_CLICKABLE);

    _front_bg_img = lv_image_create(_front_view);
    lv_image_set_src(_front_bg_img, &_front_dsc);
    lv_obj_set_pos(_front_bg_img, 0, 0);
    lv_image_set_pivot(_front_bg_img, WATCH_CENTER_X, WATCH_CENTER_Y);
    lv_obj_clear_flag(_front_bg_img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    _front_sprites = lv_obj_create(_front_view);
    lv_obj_set_size(_front_sprites, WATCH_SCREEN_SIZE, WATCH_SCREEN_SIZE);
    lv_obj_set_pos(_front_sprites, 0, 0);
    orb_ui::styleFlatContainer(_front_sprites, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_clear_flag(_front_sprites, LV_OBJ_FLAG_CLICKABLE);

    _img_hand_sub = createSprite(_front_sprites, &spr_hand_sub_min,
                                 SPR_HAND_SUB_MIN_POS_X, SPR_HAND_SUB_MIN_POS_Y,
                                 SPR_HAND_SUB_MIN_PIVOT_X, SPR_HAND_SUB_MIN_PIVOT_Y);
    _img_hand_hour = createSprite(_front_sprites, &spr_hand_hour,
                                  SPR_HAND_HOUR_POS_X, SPR_HAND_HOUR_POS_Y,
                                  SPR_HAND_HOUR_PIVOT_X, SPR_HAND_HOUR_PIVOT_Y);
    _img_hand_min = createSprite(_front_sprites, &spr_hand_minute,
                                 SPR_HAND_MINUTE_POS_X, SPR_HAND_MINUTE_POS_Y,
                                 SPR_HAND_MINUTE_PIVOT_X, SPR_HAND_MINUTE_PIVOT_Y);
    _img_hand_sec = createSprite(_front_sprites, &spr_hand_chrono_sec,
                                 SPR_HAND_CHRONO_SEC_POS_X, SPR_HAND_CHRONO_SEC_POS_Y,
                                 SPR_HAND_CHRONO_SEC_PIVOT_X, SPR_HAND_CHRONO_SEC_PIVOT_Y);
}

void WatchUi::buildBackView(void)
{
    _back_view = lv_obj_create(_root);
    lv_obj_set_size(_back_view, WATCH_SCREEN_SIZE, WATCH_SCREEN_SIZE);
    lv_obj_center(_back_view);
    orb_ui::styleFlatContainer(_back_view, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_clear_flag(_back_view, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_back_view, LV_OBJ_FLAG_HIDDEN);

    _back_bg_img = lv_image_create(_back_view);
    lv_image_set_src(_back_bg_img, &_back_dsc);
    lv_obj_set_pos(_back_bg_img, 0, 0);
    lv_image_set_pivot(_back_bg_img, WATCH_CENTER_X, WATCH_CENTER_Y);
    lv_obj_clear_flag(_back_bg_img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    _back_sprites = lv_obj_create(_back_view);
    lv_obj_set_size(_back_sprites, WATCH_SCREEN_SIZE, WATCH_SCREEN_SIZE);
    lv_obj_set_pos(_back_sprites, 0, 0);
    orb_ui::styleFlatContainer(_back_sprites, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_clear_flag(_back_sprites, LV_OBJ_FLAG_CLICKABLE);

    // Layer order: recessed gears -> column wheel & lever -> balance wheel & hairspring -> top balance cock
    _img_escape = createSprite(_back_sprites, &spr_escape_wheel,
                               SPR_ESCAPE_WHEEL_POS_X, SPR_ESCAPE_WHEEL_POS_Y,
                               SPR_ESCAPE_WHEEL_PIVOT_X, SPR_ESCAPE_WHEEL_PIVOT_Y);
    _img_fourth = createSprite(_back_sprites, &spr_gear_fourth,
                               SPR_GEAR_FOURTH_POS_X, SPR_GEAR_FOURTH_POS_Y,
                               SPR_GEAR_FOURTH_PIVOT_X, SPR_GEAR_FOURTH_PIVOT_Y);
    _img_chrono_wheel = createSprite(_back_sprites, &spr_gear_chrono,
                                     SPR_GEAR_CHRONO_POS_X, SPR_GEAR_CHRONO_POS_Y,
                                     SPR_GEAR_CHRONO_PIVOT_X, SPR_GEAR_CHRONO_PIVOT_Y);
    _img_col_wheel = createSprite(_back_sprites, &spr_column_wheel,
                                  SPR_COLUMN_WHEEL_POS_X, SPR_COLUMN_WHEEL_POS_Y,
                                  SPR_COLUMN_WHEEL_PIVOT_X, SPR_COLUMN_WHEEL_PIVOT_Y);
    _img_lever = createSprite(_back_sprites, &spr_chrono_lever,
                              SPR_CHRONO_LEVER_POS_X, SPR_CHRONO_LEVER_POS_Y,
                              SPR_CHRONO_LEVER_PIVOT_X, SPR_CHRONO_LEVER_PIVOT_Y);
    _img_balance = createSprite(_back_sprites, &spr_balance_wheel,
                                SPR_BALANCE_WHEEL_POS_X, SPR_BALANCE_WHEEL_POS_Y,
                                SPR_BALANCE_WHEEL_PIVOT_X, SPR_BALANCE_WHEEL_PIVOT_Y);
    _img_hairspring = createSprite(_back_sprites, &spr_hairspring,
                                   SPR_HAIRSPRING_POS_X, SPR_HAIRSPRING_POS_Y,
                                   SPR_HAIRSPRING_PIVOT_X, SPR_HAIRSPRING_PIVOT_Y);
    _img_balance_cock = createSprite(_back_sprites, &spr_balance_cock,
                                     SPR_BALANCE_COCK_POS_X, SPR_BALANCE_COCK_POS_Y,
                                     SPR_BALANCE_COCK_PIVOT_X, SPR_BALANCE_COCK_PIVOT_Y);
}

void WatchUi::buildOverlay(void)
{
    _overlay = lv_obj_create(_root);
    lv_obj_set_size(_overlay, WATCH_SCREEN_SIZE, WATCH_SCREEN_SIZE);
    lv_obj_center(_overlay);
    orb_ui::styleFlatContainer(_overlay, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_clear_flag(_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_overlay, LV_OBJ_FLAG_HIDDEN);

    // Top elapsed-time & swipe-hint pill (safe zone y=28)
    lv_obj_t *top_pill = lv_obj_create(_overlay);
    lv_obj_set_size(top_pill, 178, 48);
    lv_obj_align(top_pill, LV_ALIGN_TOP_MID, 0, 26);
    orb_ui::styleFlatContainer(top_pill, orb_ui::COL_SURFACE, LV_OPA_90, LV_RADIUS_CIRCLE, 4);
    lv_obj_clear_flag(top_pill, LV_OBJ_FLAG_CLICKABLE);

    _lbl_chrono_time = lv_label_create(top_pill);
    lv_label_set_text(_lbl_chrono_time, "00:00.0");
    lv_obj_set_style_text_font(_lbl_chrono_time, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(_lbl_chrono_time, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    lv_obj_align(_lbl_chrono_time, LV_ALIGN_TOP_MID, 0, 2);

    _lbl_swipe_hint = lv_label_create(top_pill);
    lv_label_set_text(_lbl_swipe_hint, "<- Back");
    lv_obj_set_style_text_font(_lbl_swipe_hint, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(_lbl_swipe_hint, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);
    lv_obj_align(_lbl_swipe_hint, LV_ALIGN_BOTTOM_MID, 0, -2);

    // Bottom gradient backdrop for readability over ivory enamel or brass
    lv_obj_t *bot_grad = lv_obj_create(_overlay);
    lv_obj_set_size(bot_grad, WATCH_SCREEN_SIZE, 118);
    lv_obj_align(bot_grad, LV_ALIGN_BOTTOM_MID, 0, 0);
    orb_ui::styleFlatContainer(bot_grad, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_clear_flag(bot_grad, LV_OBJ_FLAG_CLICKABLE);

    static lv_grad_dsc_t s_bot_grad = {};
    static bool s_grad_inited = false;
    if (!s_grad_inited) {
        s_bot_grad.dir = LV_GRAD_DIR_VER;
        s_bot_grad.stops_count = 2;
        s_bot_grad.stops[0].color = lv_color_hex(0x000000);
        s_bot_grad.stops[0].opa = LV_OPA_TRANSP;
        s_bot_grad.stops[0].frac = 0;
        s_bot_grad.stops[1].color = lv_color_hex(0x000000);
        s_bot_grad.stops[1].opa = LV_OPA_90;
        s_bot_grad.stops[1].frac = 255;
        s_grad_inited = true;
    }
    lv_obj_set_style_bg_grad(bot_grad, &s_bot_grad, 0);

    // Bottom dock row: 3 borderless 46x46 circle buttons, gap 18px (y=408 center)
    lv_obj_t *dock = lv_obj_create(_overlay);
    lv_obj_set_size(dock, 196, 56);
    lv_obj_align(dock, LV_ALIGN_BOTTOM_MID, 0, -30);
    orb_ui::styleFlatContainer(dock, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(dock, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dock, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(dock, 18, 0);
    lv_obj_clear_flag(dock, LV_OBJ_FLAG_CLICKABLE);

    _btn_play_pause = orb_ui::makeCircleIconBtn(
        dock, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_PLAY, orb_ui::COL_TEXT_PRIMARY, onBtnPlayPause, this, &_lbl_play_pause);

    orb_ui::makeCircleIconBtn(
        dock, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_REFRESH, orb_ui::COL_TEXT_PRIMARY, onBtnReset, this);

    orb_ui::makeCircleIconBtn(
        dock, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_HOME, orb_ui::COL_TEXT_PRIMARY, onBtnHome, this);

    refreshOverlayControls();
}

void WatchUi::showView(View view)
{
    _view = view;
    if (_front_view && _back_view) {
        if (view == View::FRONT) {
            lv_obj_clear_flag(_front_view, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(_back_view, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(_front_view, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(_back_view, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (_lbl_swipe_hint) {
        lv_label_set_text(_lbl_swipe_hint, (view == View::FRONT) ? "<- Back" : "Dial ->");
    }
    if (_root) {
        lv_obj_invalidate(_root);
    }
}

void WatchUi::switchToView(View target)
{
    if (target == _view || !_root) {
        return;
    }
    setOverlayVisible(false);
    showView(target);
    const int64_t now_us = esp_timer_get_time();
    _last_tick_us = now_us;
    if (_view == View::FRONT) {
        updateFrontHands();
    } else {
        updateBackMechanics(now_us);
    }
}

void WatchUi::setOverlayVisible(bool visible)
{
    _overlay_visible = visible;
    if (_overlay) {
        if (visible) {
            refreshOverlayControls();
            lv_obj_clear_flag(_overlay, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(_overlay);
        } else {
            lv_obj_add_flag(_overlay, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (_overlay_timer) {
        lv_timer_del(_overlay_timer);
        _overlay_timer = nullptr;
    }
    if (visible) {
        _overlay_timer = lv_timer_create(onOverlayAutoHide, OVERLAY_AUTO_HIDE_MS, this);
        lv_timer_set_repeat_count(_overlay_timer, 1);
    }
}

void WatchUi::refreshOverlayControls(void)
{
    if (_lbl_play_pause && _btn_play_pause) {
        const bool running = (s_chrono.state == ChronoState::RUNNING);
        lv_label_set_text(_lbl_play_pause, running ? ORB_ICON_PAUSE : ORB_ICON_PLAY);
        lv_obj_set_style_bg_color(_btn_play_pause,
                                  lv_color_hex(running ? orb_ui::COL_ACCENT : orb_ui::COL_SURFACE_ALT), 0);
        lv_obj_set_style_bg_color(_btn_play_pause,
                                  lv_color_hex(running ? orb_ui::COL_ACCENT_PRESSED : orb_ui::COL_SURFACE_PRESSED),
                                  LV_STATE_PRESSED);
    }
    if (_lbl_chrono_time) {
        const int64_t elapsed_ms = getChronoElapsedUs() / 1000;
        const int total_tenths = static_cast<int>((elapsed_ms / 100) % 9000);
        const int mins = total_tenths / 600;
        const int secs = (total_tenths / 10) % 60;
        const int tenths = total_tenths % 10;
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%02d:%02d.%d", mins, secs, tenths);
        lv_label_set_text(_lbl_chrono_time, buf);
    }
}

int64_t WatchUi::getChronoElapsedUs(void) const
{
    if (s_chrono.state == ChronoState::RUNNING) {
        const int64_t now = esp_timer_get_time();
        const int64_t delta = (now > s_chrono.start_us) ? (now - s_chrono.start_us) : 0;
        return s_chrono.accumulated_us + delta;
    }
    return s_chrono.accumulated_us;
}

void WatchUi::chronoToggleStartPause(void)
{
    const int64_t now = esp_timer_get_time();
    if (s_chrono.state == ChronoState::RUNNING) {
        s_chrono.accumulated_us = getChronoElapsedUs();
        s_chrono.state = ChronoState::PAUSED;
    } else {
        s_chrono.start_us = now;
        s_chrono.state = ChronoState::RUNNING;
    }
    s_chrono.column_notch = (s_chrono.column_notch + 1) % 9;
    refreshOverlayControls();
}

void WatchUi::chronoReset(void)
{
    s_chrono.state = ChronoState::STOPPED_ZERO;
    s_chrono.accumulated_us = 0;
    s_chrono.start_us = 0;
    s_chrono.column_notch = (s_chrono.column_notch + 1) % 9;
    refreshOverlayControls();
    if (_view == View::FRONT) {
        updateFrontHands();
    }
}

void WatchUi::chronoMonoStep(void)
{
    // Authentic mono-pusher sequence: STOPPED_ZERO -> RUNNING -> PAUSED -> STOPPED_ZERO
    if (s_chrono.state == ChronoState::STOPPED_ZERO) {
        chronoToggleStartPause();
    } else if (s_chrono.state == ChronoState::RUNNING) {
        chronoToggleStartPause();
    } else {
        chronoReset();
    }
}

void WatchUi::updateFrontHands(void)
{
    time_t now_sec = std::time(nullptr);
    struct tm tm_now = {};
    if (now_sec < 0) {
        now_sec = 0;
    }
    localtime_r(&now_sec, &tm_now);

    const float sec_f = static_cast<float>(tm_now.tm_sec);
    const float min_f = static_cast<float>(tm_now.tm_min) + sec_f / 60.0f;
    const float hour_f = static_cast<float>(tm_now.tm_hour % 12) + min_f / 60.0f;

    if (_img_hand_hour) {
        lv_image_set_rotation(_img_hand_hour, degToTenth(hour_f * 30.0f));
    }
    if (_img_hand_min) {
        lv_image_set_rotation(_img_hand_min, degToTenth(min_f * 6.0f));
    }

    const double elapsed_sec = static_cast<double>(getChronoElapsedUs()) / 1000000.0;
    const float chrono_sec_deg = static_cast<float>(std::fmod(elapsed_sec, 60.0) * 6.0);
    const float sub_min_deg = static_cast<float>(std::fmod(elapsed_sec / 60.0, 15.0) * 24.0);

    if (_img_hand_sec) {
        lv_image_set_rotation(_img_hand_sec, degToTenth(chrono_sec_deg));
    }
    if (_img_hand_sub) {
        lv_image_set_rotation(_img_hand_sub, degToTenth(sub_min_deg));
    }
}

void WatchUi::updateBackMechanics(int64_t now_us)
{
    const float dt_s = (_last_tick_us > 0 && now_us > _last_tick_us)
                           ? std::fmin(static_cast<float>(now_us - _last_tick_us) / 1000000.0f, 0.1f)
                           : 0.033f;
    _last_tick_us = now_us;

    // 1. Balance wheel: 18,000 vph = 2.5 Hz sinusoidal oscillation (+/-135 deg = 270 deg total swing)
    const double t_sec = static_cast<double>(now_us) / 1000000.0;
    const float phase = static_cast<float>(std::fmod(t_sec * 2.5, 1.0)) * TWO_PI;
    const float sin_val = std::sin(phase);
    const float balance_deg = sin_val * 135.0f;
    if (_img_balance) {
        lv_image_set_rotation(_img_balance, degToTenth(balance_deg));
    }
    // Breathing hairspring subtle expansion/contraction in sync with balance wheel
    if (_img_hairspring) {
        const int32_t hs_scale = static_cast<int32_t>(256.0f + sin_val * 14.0f);
        lv_image_set_scale(_img_hairspring, hs_scale);
        lv_image_set_rotation(_img_hairspring, degToTenth(sin_val * 16.0f));
    }

    // 2. Escape wheel: 5 Hz stepped mechanical advance (200ms per half-beat = +12 deg)
    if (now_us - _escape_last_step_us >= 200000) {
        const int steps = static_cast<int>((now_us - _escape_last_step_us) / 200000);
        _escape_step_idx = (_escape_step_idx + steps) % 30;
        _escape_last_step_us += static_cast<int64_t>(steps) * 200000;
    }
    if (_img_escape) {
        lv_image_set_rotation(_img_escape, (_escape_step_idx * 120) % 3600);
    }

    // 3. Fourth wheel: continuous slow rotation (6 deg/s = 1 rpm)
    _fourth_deg = std::fmod(_fourth_deg + dt_s * 18.0f, 360.0f);
    if (_img_fourth) {
        lv_image_set_rotation(_img_fourth, degToTenth(_fourth_deg));
    }

    // 4. Center chronograph wheel: rotates only while chronograph is RUNNING
    if (s_chrono.state == ChronoState::RUNNING) {
        _chrono_wheel_deg = std::fmod(_chrono_wheel_deg + dt_s * 36.0f, 360.0f);
    }
    if (_img_chrono_wheel) {
        lv_image_set_rotation(_img_chrono_wheel, degToTenth(_chrono_wheel_deg));
    }

    // 5. Column wheel (9 pillars = 40 deg per notch) + coupling lever smooth easing
    const float target_col = static_cast<float>(s_chrono.column_notch * 40);
    float diff_col = target_col - _col_wheel_deg;
    while (diff_col < -180.0f) diff_col += 360.0f;
    while (diff_col > 180.0f) diff_col -= 360.0f;
    if (std::fabs(diff_col) > 0.4f) {
        _col_wheel_deg = std::fmod(_col_wheel_deg + diff_col * 0.32f + 360.0f, 360.0f);
    } else {
        _col_wheel_deg = target_col;
    }
    if (_img_col_wheel) {
        lv_image_set_rotation(_img_col_wheel, degToTenth(_col_wheel_deg));
    }

    const float target_lever = (s_chrono.state == ChronoState::RUNNING) ? 10.0f : 0.0f;
    const float diff_lever = target_lever - _lever_deg;
    if (std::fabs(diff_lever) > 0.2f) {
        _lever_deg += diff_lever * 0.32f;
    } else {
        _lever_deg = target_lever;
    }
    if (_img_lever) {
        lv_image_set_rotation(_img_lever, degToTenth(_lever_deg));
    }
}

void WatchUi::onAnimTick(lv_timer_t *timer)
{
    auto *self = static_cast<WatchUi *>(lv_timer_get_user_data(timer));
    if (!self || self->_paused || orb_sys::isDisplaySleeping()) {
        return;
    }

    const int64_t now_us = esp_timer_get_time();
    if (self->_view == View::FRONT) {
        self->updateFrontHands();
    } else {
        self->updateBackMechanics(now_us);
    }
    if (self->_overlay_visible) {
        self->refreshOverlayControls();
    }
}

void WatchUi::onOverlayAutoHide(lv_timer_t *timer)
{
    auto *self = static_cast<WatchUi *>(lv_timer_get_user_data(timer));
    if (!self) {
        return;
    }
    self->_overlay_timer = nullptr;
    self->setOverlayVisible(false);
}

void WatchUi::onRootTouchEvent(lv_event_t *e)
{
    auto *self = static_cast<WatchUi *>(lv_event_get_user_data(e));
    if (!self) {
        return;
    }

    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    lv_point_t pt = {};
    lv_indev_get_point(indev, &pt);

    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        self->_touch_active = true;
        self->_touch_start = pt;
        self->_touch_last = pt;
    } else if (code == LV_EVENT_PRESSING) {
        if (self->_touch_active) {
            self->_touch_last = pt;
        }
    } else if (code == LV_EVENT_RELEASED) {
        if (!self->_touch_active) {
            return;
        }
        self->_touch_active = false;
        const int32_t dx = self->_touch_last.x - self->_touch_start.x;
        const int32_t dy = self->_touch_last.y - self->_touch_start.y;
        const int32_t adx = (dx < 0) ? -dx : dx;
        const int32_t ady = (dy < 0) ? -dy : dy;

        // Horizontal swipe gesture: Front + Left swipe -> Back, Back + Right swipe -> Front
        if (adx >= 60 && adx * 10 > ady * 14) {
            if (self->_view == View::FRONT && dx < 0) {
                self->switchToView(View::BACK);
                return;
            }
            if (self->_view == View::BACK && dx > 0) {
                self->switchToView(View::FRONT);
                return;
            }
        }

        // Tap gesture
        if (adx < 18 && ady < 18) {
            if (self->_overlay_visible) {
                self->setOverlayVisible(false);
                return;
            }
            // Direct tap on Column Wheel in Back view advances chronograph 1 notch
            if (self->_view == View::BACK) {
                const int32_t cdx = pt.x - WATCH_COLWHEEL_CX;
                const int32_t cdy = pt.y - WATCH_COLWHEEL_CY;
                if (cdx * cdx + cdy * cdy <= WATCH_COLWHEEL_HIT_R * WATCH_COLWHEEL_HIT_R) {
                    self->chronoMonoStep();
                    return;
                }
            }
            self->setOverlayVisible(true);
        }
    }
}

void WatchUi::onBtnPlayPause(lv_event_t *e)
{
    auto *self = static_cast<WatchUi *>(lv_event_get_user_data(e));
    if (!self) return;
    self->chronoToggleStartPause();
    // Reset auto-hide timer on button interaction
    self->setOverlayVisible(true);
}

void WatchUi::onBtnReset(lv_event_t *e)
{
    auto *self = static_cast<WatchUi *>(lv_event_get_user_data(e));
    if (!self) return;
    self->chronoReset();
    self->setOverlayVisible(true);
}

void WatchUi::onBtnHome(lv_event_t *e)
{
    auto *self = static_cast<WatchUi *>(lv_event_get_user_data(e));
    if (!self) return;
    if (self->_exit_cb) {
        self->_exit_cb(self->_exit_ctx);
    }
}

void WatchUi::onPause(void)
{
    _paused = true;
}

void WatchUi::onResume(void)
{
    _paused = false;
    _last_tick_us = esp_timer_get_time();
    if (_view == View::FRONT) {
        updateFrontHands();
    } else {
        updateBackMechanics(_last_tick_us);
    }
}

bool WatchUi::handleBack(void)
{
    if (_overlay_visible) {
        setOverlayVisible(false);
        return true;
    }
    if (_view == View::BACK) {
        switchToView(View::FRONT);
        return true;
    }
    return false;
}

void WatchUi::destroy(void)
{
    if (_anim_timer) {
        lv_timer_del(_anim_timer);
        _anim_timer = nullptr;
    }
    if (_overlay_timer) {
        lv_timer_del(_overlay_timer);
        _overlay_timer = nullptr;
    }

    if (_front_bg_img) lv_image_set_src(_front_bg_img, nullptr);
    if (_back_bg_img) lv_image_set_src(_back_bg_img, nullptr);

    if (_root) {
        lv_obj_delete(_root);
        _root = nullptr;
    }

    _front_view = nullptr;
    _front_bg_img = nullptr;
    _front_sprites = nullptr;
    _img_hand_hour = nullptr;
    _img_hand_min = nullptr;
    _img_hand_sub = nullptr;
    _img_hand_sec = nullptr;

    _back_view = nullptr;
    _back_bg_img = nullptr;
    _back_sprites = nullptr;
    _img_escape = nullptr;
    _img_fourth = nullptr;
    _img_chrono_wheel = nullptr;
    _img_col_wheel = nullptr;
    _img_lever = nullptr;
    _img_balance = nullptr;
    _img_hairspring = nullptr;
    _img_balance_cock = nullptr;

    _overlay = nullptr;
    _lbl_chrono_time = nullptr;
    _lbl_swipe_hint = nullptr;
    _btn_play_pause = nullptr;
    _lbl_play_pause = nullptr;

    freeBackgrounds();
    _screen = nullptr;
    _exit_cb = nullptr;
    _exit_ctx = nullptr;
}

} // namespace watch_app
