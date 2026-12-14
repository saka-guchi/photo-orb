#include "ui/alphaview_ui.hpp"

#include <cstdio>
#include <cstring>
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "orb_ui_theme.hpp"

namespace alphaview {

namespace {

constexpr const char *TAG = "AvUi";
constexpr gpio_num_t PWR_BTN_GPIO = GPIO_NUM_3; // SYS_OUT via T1 BSS138 (idle LOW, pressed HIGH)

lv_obj_t *makeViewRoot(lv_obj_t *scr)
{
    lv_obj_t *v = lv_obj_create(scr);
    lv_obj_set_size(v, orb_ui::SCREEN_SIZE, orb_ui::SCREEN_SIZE);
    lv_obj_set_pos(v, 0, 0);
    orb_ui::styleFlatContainer(v, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_add_flag(v, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(v, LV_OBJ_FLAG_HIDDEN);
    return v;
}

uint32_t colorForReticle(FrameKind kind, FrameState state, lv_opa_t &out_opa)
{
    out_opa = LV_OPA_COVER;
    if (state == FrameState::FOCUSED) {
        return 0x22C55E; // Focused green
    }
    if (kind == FrameKind::TRACKING) {
        return 0x38BDF8; // Tracking sky blue
    }
    if (state == FrameState::TARGET) {
        return 0xF59E0B; // AF Target face amber
    }
    if (state == FrameState::SELECTED) {
        return 0xFFFFFF; // Selected white
    }
    out_opa = LV_OPA_70;
    return 0xE4E4E7; // Normal detected subtle white
}

void styleTogglePill(lv_obj_t *btn, bool active)
{
    if (!btn) return;
    lv_obj_set_style_bg_color(btn, lv_color_hex(active ? orb_ui::COL_ACCENT : orb_ui::COL_SURFACE_ALT), 0);
}

void initTopScrimGrad(lv_grad_dsc_t &grad, lv_opa_t top_opa)
{
    grad = {};
    grad.dir = LV_GRAD_DIR_VER;
    grad.stops_count = 2;
    grad.stops[0].color = lv_color_hex(orb_ui::COL_BG);
    grad.stops[0].opa = top_opa;
    grad.stops[0].frac = 0;
    grad.stops[1].color = lv_color_hex(orb_ui::COL_BG);
    grad.stops[1].opa = LV_OPA_TRANSP;
    grad.stops[1].frac = 255;
}

lv_obj_t *makeHudRow(lv_obj_t *parent, lv_coord_t pad_col)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, pad_col, 0);
    return row;
}

void onOutlinedLabelDrawBegin(lv_event_t *e)
{
    lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_target(e));
    lv_layer_t *layer = lv_event_get_layer(e);
    const char *txt = lv_label_get_text(obj);
    if (!layer || !txt || txt[0] == '\0') return;

    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    lv_obj_init_draw_label_dsc(obj, LV_PART_MAIN, &dsc);
    dsc.color = lv_color_hex(0x000000);
    dsc.opa = LV_OPA_COVER;
    dsc.text = txt;
    dsc.text_local = 0;

    lv_area_t base;
    lv_obj_get_content_coords(obj, &base);
    static constexpr int32_t kDx[4] = {-1, 1, -1, 1};
    static constexpr int32_t kDy[4] = {-1, -1, 1, 1};
    for (int i = 0; i < 4; ++i) {
        lv_area_t a = base;
        lv_area_move(&a, kDx[i], kDy[i]);
        lv_draw_label(layer, &dsc, &a);
    }
}

} // namespace

void AlphaViewUi::OutlinedLabel::create(lv_obj_t *parent, const lv_font_t *font, uint32_t fg_hex, const char *init_text)
{
    const char *txt = init_text ? init_text : "";
    lbl = lv_label_create(parent);
    lv_obj_clear_flag(lbl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_all(lbl, 1, 0);
    lv_label_set_text(lbl, txt);
    lv_obj_set_style_text_font(lbl, font, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(fg_hex), 0);
    lv_obj_set_style_text_opa(lbl, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(lbl, onOutlinedLabelDrawBegin, LV_EVENT_DRAW_MAIN_BEGIN, nullptr);

    std::snprintf(last_text, sizeof(last_text), "%s", txt);
    last_color = fg_hex;
}

void AlphaViewUi::OutlinedLabel::setText(const char *txt)
{
    if (!lbl || !txt) return;
    if (std::strncmp(last_text, txt, sizeof(last_text)) == 0) return;
    std::snprintf(last_text, sizeof(last_text), "%s", txt);
    lv_label_set_text(lbl, last_text);
}

void AlphaViewUi::OutlinedLabel::setColor(uint32_t hex)
{
    if (!lbl || last_color == hex) return;
    last_color = hex;
    lv_obj_set_style_text_color(lbl, lv_color_hex(hex), 0);
}

void AlphaViewUi::OutlinedLabel::reset(void)
{
    lbl = nullptr;
    last_text[0] = '\0';
    last_color = 0xFFFFFFFFU;
}

AlphaViewUi::~AlphaViewUi(void)
{
    destroy();
}

bool AlphaViewUi::begin(lv_obj_t *screen, ExitCallback on_exit, void *exit_ctx)
{
    if (!screen) return false;
    destroy();

    _screen = screen;
    _on_exit = on_exit;
    _exit_ctx = exit_ctx;
    _paused = false;
    _destroying.store(false);
    _last_frame_seq = 0;
    _last_flash_seq = 0;

    if (!_scan_mux) {
        _scan_mux = xSemaphoreCreateMutex();
    }

    // Configure GPIO3 (PWR button via BSS138 SYS_OUT) as input
    gpio_config_t io = {};
    io.pin_bit_mask = (1ULL << PWR_BTN_GPIO);
    io.mode = GPIO_MODE_INPUT;
    io.pull_up_en = GPIO_PULLUP_DISABLE;
    io.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&io);
    _pwr_idle_lvl = gpio_get_level(PWR_BTN_GPIO);
    _pwr_pressed = false;
    _pwr_long_ignored = false;

    orb_ui::styleFlatContainer(_screen, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);

    buildConnectView();
    buildLiveView();
    buildSettingsView();
    buildWifiListView();
    buildWifiPassView();
    buildIpInputView();

    showView(ViewId::CONNECT);
    orb_sys::registerPreSleepCallback(&AlphaViewUi::onPreSleep, this);

    ESP_LOGI(TAG, "Internal SRAM free before controller start: %u B (largest %u B)",
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));

    if (!_ctrl.start()) {
        lv_label_set_text(_lbl_conn_status, "PSRAM / Task init failed");
        return true;
    }

    _tick_timer = lv_timer_create(&AlphaViewUi::onTickTimer, 30, this);
    return true;
}

void AlphaViewUi::destroy(void)
{
    _destroying.store(true);
    orb_sys::registerPreSleepCallback(nullptr, nullptr);
    if (_tick_timer) {
        lv_timer_delete(_tick_timer);
        _tick_timer = nullptr;
    }
    if (_dock_timer) {
        lv_timer_delete(_dock_timer);
        _dock_timer = nullptr;
    }
    if (_flash_timer) {
        lv_timer_delete(_flash_timer);
        _flash_timer = nullptr;
    }

    // Wait briefly if a Wi-Fi scan task is finishing
    for (int i = 0; i < 40 && _scan_in_progress.load(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(25));
    }

    if (_lv_img) {
        lv_image_set_src(_lv_img, nullptr);
    }

    _ctrl.stop(true);

    if (_scan_mux) {
        vSemaphoreDelete(_scan_mux);
        _scan_mux = nullptr;
    }

    _screen = nullptr;
    _v_connect = _v_live = _v_settings = _v_wifi_list = _v_wifi_pass = _v_ip_input = nullptr;
    _lbl_conn_title = _lbl_conn_status = _lbl_conn_sub = nullptr;
    _lv_img = nullptr;
    for (auto &r : _reticles) r = nullptr;
    _osd_top_grad = _osd_top_wrap = _badge_mode = _lbl_mode = nullptr;
    _ol_bat_icon.reset();
    _ol_bat_pct.reset();
    _ol_remain.reset();
    _ol_drv_icon.reset();
    _ol_drive.reset();
    _ol_wb.reset();
    _ol_area.reset();
    _osd_bot_grad = _osd_bot_wrap = _af_dot = nullptr;
    _ol_ss.reset();
    _ol_ap.reset();
    _ol_ev.reset();
    _ol_af_mode.reset();
    _ol_iso.reset();
    _lbl_review_pill = _flash_overlay = nullptr;
    _dock_bar = _btn_dock_osd = _btn_dock_frames = nullptr;
    _last_mode_text[0] = '\0';
    _last_af_visual = 0xFF;
    _lbl_set_ip = _lbl_set_wifi = _lbl_set_info = _btn_set_osd = _btn_set_frames = nullptr;
    for (auto &b : _btn_qual) b = nullptr;
    _wifi_list_cont = _lbl_wifi_scan_status = nullptr;
    _lbl_pass_ssid = _ta_pass = _kb_pass = nullptr;
    _lbl_ip_val = nullptr;
}

void AlphaViewUi::onPause(void)
{
    _paused = true;
}

void AlphaViewUi::onResume(void)
{
    _paused = false;
}

bool AlphaViewUi::handleBack(void)
{
    if (_view == ViewId::WIFI_PASS) {
        showView(ViewId::WIFI_LIST);
        return true;
    }
    if (_view == ViewId::WIFI_LIST || _view == ViewId::IP_INPUT) {
        showView(ViewId::SETTINGS);
        return true;
    }
    if (_view == ViewId::SETTINGS) {
        UiSnapshot snap = {};
        _ctrl.getSnapshot(snap);
        showView(snap.phase == ConnPhase::STREAMING ? ViewId::LIVE : ViewId::CONNECT);
        return true;
    }
    return false;
}

void AlphaViewUi::showView(ViewId v)
{
    _view = v;
    lv_obj_t *views[6] = {_v_connect, _v_live, _v_settings, _v_wifi_list, _v_wifi_pass, _v_ip_input};
    for (auto *obj : views) {
        if (obj) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }

    if (v != ViewId::LIVE && _lv_img) {
        lv_image_set_src(_lv_img, nullptr);
    }

    lv_obj_t *target = views[static_cast<size_t>(v)];
    if (target) {
        lv_obj_clear_flag(target, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(target);
    }
    if (v == ViewId::LIVE) {
        showDock(false);
    } else if (v == ViewId::SETTINGS) {
        UiSnapshot snap = {};
        _ctrl.getSnapshot(snap);
        updateSettingsUi(snap);
    }
    if (_screen) {
        lv_obj_invalidate(_screen);
    }
}

void AlphaViewUi::buildConnectView(void)
{
    _v_connect = makeViewRoot(_screen);

    lv_obj_t *card = lv_obj_create(_v_connect);
    lv_obj_set_size(card, 320, 176);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, -34);
    orb_ui::styleFlatContainer(card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 18);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(card, 10, 0);

    _lbl_conn_title = lv_label_create(card);
    lv_label_set_text(_lbl_conn_title, "AlphaView");
    lv_obj_set_style_text_font(_lbl_conn_title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(_lbl_conn_title, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    _lbl_conn_status = lv_label_create(card);
    lv_label_set_text(_lbl_conn_status, "Starting...");
    lv_obj_set_width(_lbl_conn_status, 280);
    lv_obj_set_style_text_align(_lbl_conn_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(_lbl_conn_status, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(_lbl_conn_status, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

    _lbl_conn_sub = lv_label_create(card);
    lv_label_set_text(_lbl_conn_sub, "Wi-Fi PTP-IP (SSH Off)");
    lv_obj_set_width(_lbl_conn_sub, 280);
    lv_obj_set_style_text_align(_lbl_conn_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(_lbl_conn_sub, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(_lbl_conn_sub, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    // Primary action row
    lv_obj_t *row = lv_obj_create(_v_connect);
    lv_obj_set_size(row, 300, 52);
    lv_obj_align(row, LV_ALIGN_CENTER, 0, 92);
    orb_ui::styleFlatContainer(row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 14, 0);

    orb_ui::makeCapsuleBtn(
        row, 136, 46, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_REFRESH, "Connect", &lv_font_montserrat_16, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->_ctrl.reconnect();
        },
        this);

    orb_ui::makeCapsuleBtn(
        row, 136, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_WIFI, "Wi-Fi / IP", &lv_font_montserrat_16, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->showView(ViewId::SETTINGS);
        },
        this);

    // Bottom Home button
    lv_obj_t *btn_home = orb_ui::makeCircleIconBtn(
        _v_connect, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_HOME, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            if (self->_on_exit) self->_on_exit(self->_exit_ctx);
        },
        this);
    lv_obj_align(btn_home, LV_ALIGN_BOTTOM_MID, 0, -24);
}

void AlphaViewUi::buildLiveView(void)
{
    _v_live = makeViewRoot(_screen);

    // Full-screen 466x466 live view image
    _lv_img = lv_image_create(_v_live);
    lv_obj_set_size(_lv_img, orb_ui::SCREEN_SIZE, orb_ui::SCREEN_SIZE);
    lv_obj_set_pos(_lv_img, 0, 0);
    lv_obj_add_flag(_lv_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(
        _lv_img,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            UiSnapshot snap = {};
            self->_ctrl.getSnapshot(snap);
            if (snap.postview_active) {
                self->_ctrl.dismissPostView();
                return;
            }
            self->showDock(!self->_dock_visible);
        },
        LV_EVENT_CLICKED, this);

    _live_dsc = {};
    _live_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    _live_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    _live_dsc.header.w = LiveViewDecoder::OUT_DIM;
    _live_dsc.header.h = LiveViewDecoder::OUT_DIM;
    _live_dsc.header.stride = LiveViewDecoder::OUT_DIM * 2;
    _live_dsc.data_size = LiveViewDecoder::OUT_BYTES;
    _live_dsc.data = nullptr;

    // Pre-allocated pool of 16 LVGL reticle widgets (Approach B: hollow border=2, radius=4)
    for (size_t i = 0; i < MAX_FOCAL_FRAMES; ++i) {
        lv_obj_t *r = lv_obj_create(_v_live);
        lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(r, 2, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(0x22C55E), 0);
        lv_obj_set_style_border_opa(r, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(r, 4, 0);
        lv_obj_set_style_shadow_width(r, 0, 0);
        lv_obj_set_style_outline_width(r, 0, 0);
        lv_obj_set_style_pad_all(r, 0, 0);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
        _reticles[i] = r;
    }

    // Subtle top & bottom gradient scrims for high-contrast HUD over bright live view
    static lv_grad_dsc_t s_top_grad;
    static lv_grad_dsc_t s_bot_grad;
    initTopScrimGrad(s_top_grad, LV_OPA_50);
    orb_ui::initBottomScrimGrad(s_bot_grad, LV_OPA_60);

    _osd_top_grad = lv_obj_create(_v_live);
    lv_obj_set_size(_osd_top_grad, orb_ui::SCREEN_SIZE, 96);
    lv_obj_set_pos(_osd_top_grad, 0, 0);
    orb_ui::styleFlatContainer(_osd_top_grad, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_set_style_bg_grad(_osd_top_grad, &s_top_grad, 0);
    lv_obj_clear_flag(_osd_top_grad, LV_OBJ_FLAG_CLICKABLE);

    _osd_bot_grad = lv_obj_create(_v_live);
    lv_obj_set_size(_osd_bot_grad, orb_ui::SCREEN_SIZE, 104);
    lv_obj_set_pos(_osd_bot_grad, 0, orb_ui::SCREEN_SIZE - 104);
    orb_ui::styleFlatContainer(_osd_bot_grad, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_set_style_bg_grad(_osd_bot_grad, &s_bot_grad, 0);
    lv_obj_clear_flag(_osd_bot_grad, LV_OBJ_FLAG_CLICKABLE);

    // Top HUD (Sony a9 III aligned: mode + battery + remaining shots / drive + WB + AF area, >= 16px)
    _osd_top_wrap = lv_obj_create(_v_live);
    lv_obj_set_size(_osd_top_wrap, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(_osd_top_wrap, LV_ALIGN_TOP_MID, 0, 28);
    orb_ui::styleFlatContainer(_osd_top_wrap, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_clear_flag(_osd_top_wrap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(_osd_top_wrap, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_osd_top_wrap, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(_osd_top_wrap, 4, 0);

    lv_obj_t *top_row1 = makeHudRow(_osd_top_wrap, 10);

    _badge_mode = lv_obj_create(top_row1);
    lv_obj_set_size(_badge_mode, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(_badge_mode, orb_ui::COL_ACCENT, LV_OPA_COVER, 6, 0);
    lv_obj_set_style_pad_hor(_badge_mode, 7, 0);
    lv_obj_set_style_pad_ver(_badge_mode, 1, 0);
    lv_obj_clear_flag(_badge_mode, LV_OBJ_FLAG_CLICKABLE);

    _lbl_mode = lv_label_create(_badge_mode);
    lv_label_set_text(_lbl_mode, "M");
    lv_obj_set_style_text_font(_lbl_mode, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(_lbl_mode, lv_color_hex(0xFFFFFF), 0);
    std::snprintf(_last_mode_text, sizeof(_last_mode_text), "M");

    lv_obj_t *bat_grp = makeHudRow(top_row1, 3);
    _ol_bat_icon.create(bat_grp, &orb_font_icons_16, 0xFFFFFF, ORB_ICON_BATTERY);
    _ol_bat_pct.create(bat_grp, &lv_font_montserrat_16, 0xFFFFFF, "--%");
    _ol_remain.create(top_row1, &lv_font_montserrat_16, 0xFFFFFF, "---");

    lv_obj_t *top_row2 = makeHudRow(_osd_top_wrap, 12);
    lv_obj_t *drv_grp = makeHudRow(top_row2, 2);
    _ol_drv_icon.create(drv_grp, &orb_font_icons_16, orb_ui::COL_TEXT_SPEC, ORB_ICON_DRV_SINGLE);
    _ol_drive.create(drv_grp, &lv_font_montserrat_16, orb_ui::COL_TEXT_SPEC, "");
    lv_obj_add_flag(_ol_drive.lbl, LV_OBJ_FLAG_HIDDEN);
    _ol_wb.create(top_row2, &lv_font_montserrat_16, orb_ui::COL_TEXT_SPEC, "--");
    _ol_area.create(top_row2, &lv_font_montserrat_16, orb_ui::COL_TEXT_SPEC, "--");

    // Bottom HUD (Sony a9 III aligned: SS + F-stop + EV at 20px / AF dot + AF mode + ISO at 18px)
    _osd_bot_wrap = lv_obj_create(_v_live);
    lv_obj_set_size(_osd_bot_wrap, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(_osd_bot_wrap, LV_ALIGN_BOTTOM_MID, 0, -36);
    orb_ui::styleFlatContainer(_osd_bot_wrap, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_clear_flag(_osd_bot_wrap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(_osd_bot_wrap, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_osd_bot_wrap, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(_osd_bot_wrap, 4, 0);

    lv_obj_t *bot_row1 = makeHudRow(_osd_bot_wrap, 14);
    _ol_ss.create(bot_row1, &lv_font_montserrat_20, 0xFFFFFF, "--");
    _ol_ap.create(bot_row1, &lv_font_montserrat_20, 0xFFFFFF, "F--");
    _ol_ev.create(bot_row1, &lv_font_montserrat_20, 0xFFFFFF, "0.0");

    lv_obj_t *bot_row2 = makeHudRow(_osd_bot_wrap, 12);
    lv_obj_t *af_grp = makeHudRow(bot_row2, 6);
    _af_dot = lv_obj_create(af_grp);
    lv_obj_set_size(_af_dot, 12, 12);
    orb_ui::styleFlatContainer(_af_dot, 0x000000, LV_OPA_TRANSP, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(_af_dot, 2, 0);
    lv_obj_set_style_border_color(_af_dot, lv_color_hex(0xA1A1AA), 0);
    lv_obj_set_style_border_opa(_af_dot, LV_OPA_COVER, 0);
    lv_obj_clear_flag(_af_dot, LV_OBJ_FLAG_CLICKABLE);
    _last_af_visual = 0;

    _ol_af_mode.create(af_grp, &lv_font_montserrat_18, 0xFFFFFF, "AF");
    _ol_iso.create(bot_row2, &lv_font_montserrat_18, 0xFFFFFF, "ISO --");

    // Post-shot review pill (hidden unless postview_active, placed clear of 2-row top HUD)
    _lbl_review_pill = lv_label_create(_v_live);
    lv_label_set_text(_lbl_review_pill, "REVIEW");
    lv_obj_set_style_bg_color(_lbl_review_pill, lv_color_hex(orb_ui::COL_ACCENT), 0);
    lv_obj_set_style_bg_opa(_lbl_review_pill, LV_OPA_80, 0);
    lv_obj_set_style_radius(_lbl_review_pill, 12, 0);
    lv_obj_set_style_pad_hor(_lbl_review_pill, 12, 0);
    lv_obj_set_style_pad_ver(_lbl_review_pill, 4, 0);
    lv_obj_set_style_text_font(_lbl_review_pill, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(_lbl_review_pill, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(_lbl_review_pill, LV_ALIGN_TOP_MID, 0, 92);
    lv_obj_add_flag(_lbl_review_pill, LV_OBJ_FLAG_HIDDEN);

    // Tap-to-show 4-button dock (4 x 46 + 3 x 14 = 226 px, safe at y=398)
    _dock_bar = lv_obj_create(_v_live);
    lv_obj_set_size(_dock_bar, 250, 62);
    lv_obj_align(_dock_bar, LV_ALIGN_BOTTOM_MID, 0, -34);
    orb_ui::styleFlatContainer(_dock_bar, 0x000000, LV_OPA_70, 31, 8);
    lv_obj_set_flex_flow(_dock_bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(_dock_bar, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(_dock_bar, 14, 0);
    lv_obj_add_flag(_dock_bar, LV_OBJ_FLAG_HIDDEN);

    _btn_dock_osd = orb_ui::makeCircleIconBtn(
        _dock_bar, 46, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_SUN, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->_ctrl.setOsdEnabled(!self->_ctrl.prefs().osd_on);
            self->updateDockButtons();
            self->showDock(true);
        },
        this);

    _btn_dock_frames = orb_ui::makeCircleIconBtn(
        _dock_bar, 46, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_COMPASS, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->_ctrl.setFramesEnabled(!self->_ctrl.prefs().frames_on);
            self->updateDockButtons();
            self->showDock(true);
        },
        this);

    orb_ui::makeCircleIconBtn(
        _dock_bar, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_SETTINGS, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->showView(ViewId::SETTINGS);
        },
        this);

    orb_ui::makeCircleIconBtn(
        _dock_bar, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_HOME, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            if (self->_on_exit) self->_on_exit(self->_exit_ctx);
        },
        this);

    // Shutter flash overlay (full-screen white translucent flash)
    _flash_overlay = lv_obj_create(_v_live);
    lv_obj_set_size(_flash_overlay, orb_ui::SCREEN_SIZE, orb_ui::SCREEN_SIZE);
    lv_obj_set_pos(_flash_overlay, 0, 0);
    orb_ui::styleFlatContainer(_flash_overlay, 0xFFFFFF, LV_OPA_50, 0, 0);
    lv_obj_clear_flag(_flash_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_flash_overlay, LV_OBJ_FLAG_HIDDEN);
}

void AlphaViewUi::buildSettingsView(void)
{
    _v_settings = makeViewRoot(_screen);

    lv_obj_t *scroll = lv_obj_create(_v_settings);
    lv_obj_set_size(scroll, orb_ui::SCREEN_SIZE, orb_ui::SCREEN_SIZE);
    lv_obj_set_pos(scroll, 0, 0);
    orb_ui::styleFlatContainer(scroll, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_add_flag(scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(scroll, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(scroll, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(scroll, 44, 0);
    lv_obj_set_style_pad_bottom(scroll, 86, 0);
    lv_obj_set_style_pad_row(scroll, 14, 0);

    lv_obj_t *title = lv_label_create(scroll);
    lv_label_set_text(title, "AlphaView Settings");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

    // Camera IP & Wi-Fi card
    lv_obj_t *net_card = lv_obj_create(scroll);
    lv_obj_set_size(net_card, 316, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(net_card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 16);
    lv_obj_set_flex_flow(net_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(net_card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(net_card, 10, 0);

    _lbl_set_wifi = lv_label_create(net_card);
    lv_label_set_text(_lbl_set_wifi, "Wi-Fi: --");
    lv_obj_set_style_text_font(_lbl_set_wifi, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(_lbl_set_wifi, lv_color_hex(orb_ui::COL_TEXT_SPEC), 0);

    _lbl_set_ip = lv_label_create(net_card);
    lv_label_set_text(_lbl_set_ip, "Camera IP: Auto (SSDP)");
    lv_obj_set_style_text_font(_lbl_set_ip, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(_lbl_set_ip, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    lv_obj_t *net_btns = lv_obj_create(net_card);
    lv_obj_set_size(net_btns, 284, 48);
    orb_ui::styleFlatContainer(net_btns, orb_ui::COL_SURFACE, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(net_btns, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(net_btns, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(net_btns, 12, 0);

    orb_ui::makeCapsuleBtn(
        net_btns, 134, 46, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_WIFI, "Wi-Fi", &lv_font_montserrat_16, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->showView(ViewId::WIFI_LIST);
            self->startWifiScan();
        },
        this);

    orb_ui::makeCapsuleBtn(
        net_btns, 134, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_GLOBE, "Set IP", &lv_font_montserrat_16, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->openIpInput();
        },
        this);

    orb_ui::makeCapsuleBtn(
        net_card, 280, 44, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_REFRESH, "Rescan & Reconnect", &lv_font_montserrat_12, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->_ctrl.reconnect();
            self->showView(ViewId::CONNECT);
        },
        this);

    // Display toggles card
    lv_obj_t *disp_card = lv_obj_create(scroll);
    lv_obj_set_size(disp_card, 316, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(disp_card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 16);
    lv_obj_set_flex_flow(disp_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(disp_card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(disp_card, 12, 0);

    lv_obj_t *tog_row = lv_obj_create(disp_card);
    lv_obj_set_size(tog_row, 284, 48);
    orb_ui::styleFlatContainer(tog_row, orb_ui::COL_SURFACE, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(tog_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tog_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(tog_row, 14, 0);

    _btn_set_osd = orb_ui::makeCapsuleBtn(
        tog_row, 134, 46, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_SUN, "OSD", &lv_font_montserrat_16, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->_ctrl.setOsdEnabled(!self->_ctrl.prefs().osd_on);
            UiSnapshot snap = {};
            self->_ctrl.getSnapshot(snap);
            self->updateSettingsUi(snap);
        },
        this);

    _btn_set_frames = orb_ui::makeCapsuleBtn(
        tog_row, 134, 46, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_COMPASS, "Frames", &lv_font_montserrat_16, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->_ctrl.setFramesEnabled(!self->_ctrl.prefs().frames_on);
            UiSnapshot snap = {};
            self->_ctrl.getSnapshot(snap);
            self->updateSettingsUi(snap);
        },
        this);

    // Live View Quality pills (0xD26A)
    lv_obj_t *q_lbl = lv_label_create(disp_card);
    lv_label_set_text(q_lbl, "LIVE VIEW QUALITY");
    lv_obj_set_style_text_font(q_lbl, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(q_lbl, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    lv_obj_t *q_row = lv_obj_create(disp_card);
    lv_obj_set_size(q_row, 284, 46);
    orb_ui::styleFlatContainer(q_row, orb_ui::COL_SURFACE, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(q_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(q_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(q_row, 10, 0);

    static constexpr const char *QLABELS[3] = {"Low", "Std", "High"};
    for (uint8_t i = 0; i < 3; ++i) {
        _btn_qual[i] = orb_ui::makeCapsuleBtn(
            q_row, 86, 44, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            nullptr, QLABELS[i], &lv_font_montserrat_12, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
                lv_obj_t *t = static_cast<lv_obj_t *>(lv_event_get_target(e));
                for (uint8_t idx = 0; idx < 3; ++idx) {
                    if (self->_btn_qual[idx] == t) {
                        self->_ctrl.setLiveViewQuality(idx);
                        UiSnapshot snap = {};
                        self->_ctrl.getSnapshot(snap);
                        self->updateSettingsUi(snap);
                        break;
                    }
                }
            },
            this);
    }

    // Telemetry info card
    lv_obj_t *info_card = lv_obj_create(scroll);
    lv_obj_set_size(info_card, 316, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(info_card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 14);
    _lbl_set_info = lv_label_create(info_card);
    lv_label_set_text(_lbl_set_info, "WB: --  Area: --\nRes: --  FPS: --");
    lv_obj_set_width(_lbl_set_info, 288);
    lv_obj_set_style_text_align(_lbl_set_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(_lbl_set_info, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(_lbl_set_info, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    // Fixed bottom back button
    lv_obj_t *btn_back = orb_ui::makeCircleIconBtn(
        _v_settings, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_ARROW_LEFT, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->handleBack();
        },
        this);
    lv_obj_align(btn_back, LV_ALIGN_BOTTOM_MID, 0, -20);
}

void AlphaViewUi::buildWifiListView(void)
{
    _v_wifi_list = makeViewRoot(_screen);

    lv_obj_t *hdr = lv_label_create(_v_wifi_list);
    lv_label_set_text(hdr, "Select Camera Wi-Fi");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(hdr, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 44);

    _lbl_wifi_scan_status = lv_label_create(_v_wifi_list);
    lv_label_set_text(_lbl_wifi_scan_status, "Scanning...");
    lv_obj_set_style_text_font(_lbl_wifi_scan_status, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(_lbl_wifi_scan_status, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);
    lv_obj_align(_lbl_wifi_scan_status, LV_ALIGN_TOP_MID, 0, 72);

    _wifi_list_cont = lv_obj_create(_v_wifi_list);
    lv_obj_set_size(_wifi_list_cont, 336, 276);
    lv_obj_align(_wifi_list_cont, LV_ALIGN_CENTER, 0, 8);
    orb_ui::styleFlatContainer(_wifi_list_cont, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 4);
    lv_obj_add_flag(_wifi_list_cont, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(_wifi_list_cont, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(_wifi_list_cont, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(_wifi_list_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_wifi_list_cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(_wifi_list_cont, 10, 0);
    lv_obj_set_style_pad_bottom(_wifi_list_cont, 24, 0);

    lv_obj_t *btn_back = orb_ui::makeCircleIconBtn(
        _v_wifi_list, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_ARROW_LEFT, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->showView(ViewId::SETTINGS);
        },
        this);
    lv_obj_align(btn_back, LV_ALIGN_BOTTOM_MID, 0, -20);
}

void AlphaViewUi::buildWifiPassView(void)
{
    _v_wifi_pass = makeViewRoot(_screen);

    _lbl_pass_ssid = lv_label_create(_v_wifi_pass);
    lv_label_set_text(_lbl_pass_ssid, "Wi-Fi Password");
    lv_obj_set_style_text_font(_lbl_pass_ssid, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(_lbl_pass_ssid, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);
    lv_obj_align(_lbl_pass_ssid, LV_ALIGN_TOP_MID, 0, 38);

    _ta_pass = lv_textarea_create(_v_wifi_pass);
    lv_obj_set_size(_ta_pass, 286, 46);
    lv_obj_align(_ta_pass, LV_ALIGN_TOP_MID, 0, 66);
    lv_textarea_set_one_line(_ta_pass, true);
    lv_textarea_set_max_length(_ta_pass, 63);
    lv_textarea_set_placeholder_text(_ta_pass, "Password");
    // Do NOT clear LV_OBJ_FLAG_SCROLLABLE on lv_textarea (breaks 1st-char visibility)
    lv_obj_set_style_bg_color(_ta_pass, lv_color_hex(orb_ui::COL_SURFACE), 0);
    lv_obj_set_style_bg_opa(_ta_pass, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(_ta_pass, 0, 0);
    lv_obj_set_style_shadow_width(_ta_pass, 0, 0);
    lv_obj_set_style_outline_width(_ta_pass, 0, 0);
    lv_obj_set_style_radius(_ta_pass, 16, 0);
    lv_obj_set_style_pad_hor(_ta_pass, 12, 0);
    lv_obj_set_style_pad_ver(_ta_pass, 11, 0);
    lv_obj_set_style_text_color(_ta_pass, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    lv_obj_set_style_text_font(_ta_pass, &lv_font_montserrat_16, 0);
    lv_obj_add_event_cb(
        _ta_pass,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            if (!self->_lbl_pass_ssid || !self->_ta_pass) return;
            const char *txt = lv_textarea_get_text(self->_ta_pass);
            char hdr[80];
            std::snprintf(hdr, sizeof(hdr), "[%s] (%u)", txt ? txt : "",
                          static_cast<unsigned>(txt ? std::strlen(txt) : 0));
            lv_label_set_text(self->_lbl_pass_ssid, hdr);
        },
        LV_EVENT_VALUE_CHANGED, this);

    // Explicit mode row (abc / ABC / 123) per LVGL 9 keyboard lesson
    lv_obj_t *mode_row = lv_obj_create(_v_wifi_pass);
    lv_obj_set_size(mode_row, 320, 36);
    lv_obj_align(mode_row, LV_ALIGN_TOP_MID, 0, 116);
    orb_ui::styleFlatContainer(mode_row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(mode_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(mode_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(mode_row, 8, 0);

    auto addModeBtn = [&](const char *lbl, lv_keyboard_mode_t mode) {
        lv_obj_t *b = orb_ui::makeCapsuleBtn(
            mode_row, 68, 34, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            nullptr, lbl, &lv_font_montserrat_12, orb_ui::COL_TEXT_PRIMARY, nullptr, nullptr);
        lv_obj_set_user_data(b, reinterpret_cast<void *>(static_cast<uintptr_t>(mode)));
        lv_obj_add_event_cb(
            b,
            [](lv_event_t *e) {
                auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
                auto m = static_cast<lv_keyboard_mode_t>(
                    reinterpret_cast<uintptr_t>(lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_target(e)))));
                if (self->_kb_pass) lv_keyboard_set_mode(self->_kb_pass, m);
            },
            LV_EVENT_CLICKED, this);
    };
    addModeBtn("abc", LV_KEYBOARD_MODE_TEXT_LOWER);
    addModeBtn("ABC", LV_KEYBOARD_MODE_TEXT_UPPER);
    addModeBtn("123", LV_KEYBOARD_MODE_SPECIAL);
    orb_ui::makeCapsuleBtn(
        mode_row, 62, 34, orb_ui::COL_DANGER_BG, orb_ui::COL_DANGER_PRESSED,
        nullptr, "Clr", &lv_font_montserrat_12, orb_ui::COL_DANGER_TEXT,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            if (self->_ta_pass) {
                lv_textarea_set_text(self->_ta_pass, "");
            }
            if (self->_lbl_pass_ssid) {
                lv_label_set_text(self->_lbl_pass_ssid, "[] (0)");
            }
        },
        this);

    _kb_pass = lv_keyboard_create(_v_wifi_pass);
    lv_obj_set_size(_kb_pass, 360, 210);
    lv_obj_align(_kb_pass, LV_ALIGN_TOP_MID, 0, 158);
    lv_keyboard_set_textarea(_kb_pass, _ta_pass);
    lv_obj_set_style_bg_color(_kb_pass, lv_color_hex(orb_ui::COL_BG), 0);
    lv_obj_set_style_border_width(_kb_pass, 0, 0);
    lv_obj_set_style_bg_color(_kb_pass, lv_color_hex(orb_ui::COL_SURFACE), LV_PART_ITEMS);
    lv_obj_set_style_text_color(_kb_pass, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), LV_PART_ITEMS);
    lv_obj_set_style_border_width(_kb_pass, 0, LV_PART_ITEMS);
    // High-contrast checked style so Backspace/1#/ABC keys never look greyed out
    const lv_style_selector_t sel_checked =
        static_cast<lv_style_selector_t>(LV_PART_ITEMS) | static_cast<lv_style_selector_t>(LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(_kb_pass, lv_color_hex(0x3F3F46), sel_checked);
    lv_obj_set_style_text_color(_kb_pass, lv_color_hex(0xFFFFFF), sel_checked);

    // Bottom Cancel (x) and Confirm (check)
    lv_obj_t *act = lv_obj_create(_v_wifi_pass);
    lv_obj_set_size(act, 140, 52);
    lv_obj_align(act, LV_ALIGN_BOTTOM_MID, 0, -22);
    orb_ui::styleFlatContainer(act, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(act, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(act, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(act, 24, 0);

    orb_ui::makeCircleIconBtn(
        act, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_X, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->showView(ViewId::WIFI_LIST);
        },
        this);

    orb_ui::makeCircleIconBtn(
        act, 48, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_CHECK, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            const char *pw = lv_textarea_get_text(self->_ta_pass);
            self->_ctrl.setCameraWifi(self->_pending_ssid, pw ? pw : "");
            self->showView(ViewId::CONNECT);
        },
        this);
}

void AlphaViewUi::buildIpInputView(void)
{
    _v_ip_input = makeViewRoot(_screen);

    lv_obj_t *hdr = lv_label_create(_v_ip_input);
    lv_label_set_text(hdr, "Camera IP Address");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(hdr, lv_color_hex(orb_ui::COL_TEXT_META), 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 38);

    _lbl_ip_val = lv_label_create(_v_ip_input);
    lv_label_set_text(_lbl_ip_val, "192.168.122.1");
    lv_obj_set_style_text_font(_lbl_ip_val, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(_lbl_ip_val, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    lv_obj_align(_lbl_ip_val, LV_ALIGN_TOP_MID, 0, 66);

    // 3x4 keypad grid (1..9, ., 0, <)
    lv_obj_t *grid = lv_obj_create(_v_ip_input);
    lv_obj_set_size(grid, 276, 232);
    lv_obj_align(grid, LV_ALIGN_CENTER, 0, 22);
    orb_ui::styleFlatContainer(grid, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(grid, 10, 0);
    lv_obj_set_style_pad_column(grid, 12, 0);

    static constexpr const char *KEYS[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", ".", "0", "BS"};
    for (int i = 0; i < 12; ++i) {
        lv_obj_t *b = orb_ui::makeCapsuleBtn(
            grid, 80, 48, orb_ui::COL_SURFACE, orb_ui::COL_SURFACE_ALT,
            nullptr, KEYS[i], &lv_font_montserrat_18, orb_ui::COL_TEXT_PRIMARY, nullptr, nullptr);
        lv_obj_set_user_data(b, const_cast<char *>(KEYS[i]));
        lv_obj_add_event_cb(
            b,
            [](lv_event_t *e) {
                auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
                const char *k = static_cast<const char *>(
                    lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_target(e))));
                size_t len = std::strlen(self->_ip_edit_buf);
                if (std::strcmp(k, "BS") == 0) {
                    if (len > 0) self->_ip_edit_buf[len - 1] = '\0';
                } else if (len + 1 < 16) {
                    self->_ip_edit_buf[len] = k[0];
                    self->_ip_edit_buf[len + 1] = '\0';
                }
                lv_label_set_text(self->_lbl_ip_val, self->_ip_edit_buf[0] ? self->_ip_edit_buf : "Auto (SSDP)");
            },
            LV_EVENT_CLICKED, this);
    }

    // Bottom Cancel / Confirm
    lv_obj_t *act = lv_obj_create(_v_ip_input);
    lv_obj_set_size(act, 140, 52);
    lv_obj_align(act, LV_ALIGN_BOTTOM_MID, 0, -22);
    orb_ui::styleFlatContainer(act, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(act, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(act, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(act, 24, 0);

    orb_ui::makeCircleIconBtn(
        act, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_X, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->showView(ViewId::SETTINGS);
        },
        this);

    orb_ui::makeCircleIconBtn(
        act, 48, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_CHECK, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->_ctrl.setManualIp(self->_ip_edit_buf);
            self->showView(ViewId::CONNECT);
        },
        this);
}

void AlphaViewUi::showDock(bool show)
{
    _dock_visible = show;
    if (_dock_timer) {
        lv_timer_delete(_dock_timer);
        _dock_timer = nullptr;
    }
    if (!_dock_bar) return;

    if (show) {
        updateDockButtons();
        lv_obj_clear_flag(_dock_bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(_dock_bar);
        if (_osd_bot_wrap) lv_obj_add_flag(_osd_bot_wrap, LV_OBJ_FLAG_HIDDEN);
        if (_osd_bot_grad) lv_obj_add_flag(_osd_bot_grad, LV_OBJ_FLAG_HIDDEN);
        _dock_timer = lv_timer_create(&AlphaViewUi::onDockHideTimer, 6000, this);
        lv_timer_set_repeat_count(_dock_timer, 1);
    } else {
        lv_obj_add_flag(_dock_bar, LV_OBJ_FLAG_HIDDEN);
        if (_ctrl.prefs().osd_on) {
            if (_osd_bot_grad) lv_obj_clear_flag(_osd_bot_grad, LV_OBJ_FLAG_HIDDEN);
            if (_osd_bot_wrap) lv_obj_clear_flag(_osd_bot_wrap, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void AlphaViewUi::updateDockButtons(void)
{
    styleTogglePill(_btn_dock_osd, _ctrl.prefs().osd_on);
    styleTogglePill(_btn_dock_frames, _ctrl.prefs().frames_on);
}

void AlphaViewUi::updateSettingsUi(const UiSnapshot &snap)
{
    if (!_v_settings) return;
    orb_sys::WifiStaInfo sta = orb_sys::getWifiStaInfo();
    char buf[96];
    if (sta.connected) {
        std::snprintf(buf, sizeof(buf), "Wi-Fi: %s (%s)", sta.connected_ssid, sta.ip_str);
    } else if (_ctrl.prefs().cam_ssid[0] != '\0') {
        std::snprintf(buf, sizeof(buf), "Camera Wi-Fi: %s", _ctrl.prefs().cam_ssid);
    } else {
        std::snprintf(buf, sizeof(buf), "Wi-Fi: Not connected");
    }
    lv_label_set_text(_lbl_set_wifi, buf);

    const char *ip_show = snap.active_ip[0] ? snap.active_ip : (_ctrl.prefs().cam_ip[0] ? _ctrl.prefs().cam_ip : "Auto (SSDP)");
    std::snprintf(buf, sizeof(buf), "Camera IP: %s", ip_show);
    lv_label_set_text(_lbl_set_ip, buf);

    styleTogglePill(_btn_set_osd, _ctrl.prefs().osd_on);
    styleTogglePill(_btn_set_frames, _ctrl.prefs().frames_on);
    for (uint8_t i = 0; i < 3; ++i) {
        styleTogglePill(_btn_qual[i], _ctrl.prefs().lv_quality == i);
    }

    std::snprintf(buf, sizeof(buf), "WB: %s  Area: %s\nDrv: 0x%X  %ux%u  %.1f fps",
                  formatWb(snap.osd), formatFocusArea(snap.osd),
                  static_cast<unsigned>(snap.osd.has_drive_mode ? snap.osd.drive_mode : 0U),
                  static_cast<unsigned>(snap.src_w), static_cast<unsigned>(snap.src_h),
                  static_cast<double>(snap.fps));
    lv_label_set_text(_lbl_set_info, buf);
}

void AlphaViewUi::updateOsdLabels(const UiSnapshot &snap)
{
    const bool show = _ctrl.prefs().osd_on;
    auto setVis = [](lv_obj_t *o, bool v) {
        if (!o) return;
        if (v) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    };

    setVis(_osd_top_grad, show);
    setVis(_osd_top_wrap, show);
    setVis(_osd_bot_grad, show && !_dock_visible);
    setVis(_osd_bot_wrap, show && !_dock_visible);
    if (!show) return;

    // Top row 1: Mode badge + Camera battery + Remaining shots
    const char *em = formatExpMode(snap.osd);
    if (_badge_mode && _lbl_mode) {
        if (em[0] != '\0') {
            lv_obj_clear_flag(_badge_mode, LV_OBJ_FLAG_HIDDEN);
            if (std::strncmp(_last_mode_text, em, sizeof(_last_mode_text)) != 0) {
                std::snprintf(_last_mode_text, sizeof(_last_mode_text), "%s", em);
                lv_label_set_text(_lbl_mode, _last_mode_text);
            }
        } else {
            lv_obj_add_flag(_badge_mode, LV_OBJ_FLAG_HIDDEN);
        }
    }

    char bat[12] = "--%";
    uint32_t bat_col = 0xFFFFFF;
    if (snap.osd.has_battery_pct && snap.osd.battery_pct >= 0) {
        std::snprintf(bat, sizeof(bat), "%d%%", static_cast<int>(snap.osd.battery_pct));
        if (snap.osd.battery_pct <= 10) bat_col = 0xF87171;
        else if (snap.osd.battery_pct <= 20) bat_col = 0xFACC15;
    }
    _ol_bat_icon.setColor(bat_col);
    _ol_bat_pct.setText(bat);
    _ol_bat_pct.setColor(bat_col);

    char rem[16] = "---";
    uint32_t rem_col = 0xFFFFFF;
    if (snap.osd.has_remain_shots) {
        std::snprintf(rem, sizeof(rem), "%u", static_cast<unsigned>(snap.osd.remain_shots));
        if (snap.osd.remain_shots == 0) rem_col = 0xF87171;
    }
    _ol_remain.setText(rem);
    _ol_remain.setColor(rem_col);

    // Top row 2: Drive mode icon (+ optional speed/timer suffix) + WB + Focus area
    const DriveModeDisplay drv = getDriveModeDisplay(snap.osd);
    const uint32_t drv_col = drv.highlight ? orb_ui::COL_ACCENT_TEXT : orb_ui::COL_TEXT_SPEC;
    const char *drv_icon = nullptr;
    switch (drv.cat) {
    case DriveCategory::SINGLE:  drv_icon = ORB_ICON_DRV_SINGLE; break;
    case DriveCategory::CONT:    drv_icon = ORB_ICON_DRV_CONT; break;
    case DriveCategory::TIMER:   drv_icon = ORB_ICON_DRV_TIMER; break;
    case DriveCategory::BRACKET: drv_icon = ORB_ICON_DRV_BRK; break;
    default:                     drv_icon = nullptr; break;
    }
    if (_ol_drv_icon.lbl) {
        if (drv_icon) {
            lv_obj_clear_flag(_ol_drv_icon.lbl, LV_OBJ_FLAG_HIDDEN);
            _ol_drv_icon.setText(drv_icon);
            _ol_drv_icon.setColor(drv_col);
        } else {
            lv_obj_add_flag(_ol_drv_icon.lbl, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (_ol_drive.lbl) {
        if (drv.suffix && drv.suffix[0] != '\0') {
            lv_obj_clear_flag(_ol_drive.lbl, LV_OBJ_FLAG_HIDDEN);
            _ol_drive.setText(drv.suffix);
            _ol_drive.setColor(drv_col);
        } else {
            lv_obj_add_flag(_ol_drive.lbl, LV_OBJ_FLAG_HIDDEN);
        }
    }
    _ol_wb.setText(formatWbShort(snap.osd));
    _ol_area.setText(formatFocusAreaShort(snap.osd));

    // Bottom row 1: Primary exposure (20px)
    char ss[16], ap[16], ev[12];
    formatShutter(snap.osd, ss, sizeof(ss));
    formatAperture(snap.osd, ap, sizeof(ap));
    formatEv(snap.osd, ev, sizeof(ev));
    _ol_ss.setText(ss);
    _ol_ap.setText(ap);
    _ol_ev.setText(ev);
    _ol_ev.setColor((snap.osd.has_ev && snap.osd.ev_x1000 != 0) ? 0xFACC15 : 0xFFFFFF);

    // Bottom row 2: AF status indicator (CUD shape+color) + Focus mode + ISO (18px)
    uint8_t af_vis = 0; // 0=hollow gray, 1=solid green (focused), 2=solid sky blue (tracking)
    if (snap.osd.has_af_status) {
        if (snap.osd.af_status == 0x02 || snap.osd.af_status == 0x06) af_vis = 1;
        else if (snap.osd.af_status == 0x03) af_vis = 2;
    }
    if (_af_dot && af_vis != _last_af_visual) {
        _last_af_visual = af_vis;
        if (af_vis == 1) {
            lv_obj_set_style_bg_color(_af_dot, lv_color_hex(0x22C55E), 0);
            lv_obj_set_style_bg_opa(_af_dot, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(_af_dot, lv_color_hex(0x000000), 0);
        } else if (af_vis == 2) {
            lv_obj_set_style_bg_color(_af_dot, lv_color_hex(0x38BDF8), 0);
            lv_obj_set_style_bg_opa(_af_dot, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(_af_dot, lv_color_hex(0x000000), 0);
        } else {
            lv_obj_set_style_bg_opa(_af_dot, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_color(_af_dot, lv_color_hex(0xA1A1AA), 0);
        }
    }

    const char *fm = formatFocusMode(snap.osd);
    _ol_af_mode.setText(fm);
    _ol_af_mode.setColor((std::strcmp(fm, "MF") == 0) ? 0xFACC15 : 0xFFFFFF);

    char iso[20];
    formatIso(snap.osd, iso, sizeof(iso));
    _ol_iso.setText(iso);
}

void AlphaViewUi::updateReticles(const UiSnapshot &snap)
{
    const bool show = _ctrl.prefs().frames_on && !snap.postview_active;
    const uint8_t cnt = show ? snap.rect_cnt : 0;
    for (size_t i = 0; i < MAX_FOCAL_FRAMES; ++i) {
        lv_obj_t *r = _reticles[i];
        if (!r) continue;
        if (i < cnt && snap.rects[i].visible) {
            const ScreenRect &sr = snap.rects[i];
            lv_opa_t opa = LV_OPA_COVER;
            const uint32_t col = colorForReticle(sr.kind, sr.state, opa);
            lv_obj_set_pos(r, sr.x, sr.y);
            lv_obj_set_size(r, sr.w, sr.h);
            lv_obj_set_style_border_color(r, lv_color_hex(col), 0);
            lv_obj_set_style_border_opa(r, opa, 0);
            lv_obj_clear_flag(r, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void AlphaViewUi::pollPwrButton(bool streaming)
{
    const int lvl = gpio_get_level(PWR_BTN_GPIO);
    const bool down = (lvl != _pwr_idle_lvl);
    const int64_t now_ms = esp_timer_get_time() / 1000;

    if (down && !_pwr_pressed) {
        _pwr_pressed = true;
        _pwr_long_ignored = false;
        _pwr_press_start_ms = now_ms;
    } else if (down && _pwr_pressed) {
        if (!_pwr_long_ignored && (now_ms - _pwr_press_start_ms) >= 800) {
            // Long hold (likely AXP2101 power-off): never trigger shutter
            _pwr_long_ignored = true;
        }
    } else if (!down && _pwr_pressed) {
        const int64_t dur = now_ms - _pwr_press_start_ms;
        _pwr_pressed = false;
        if (!_pwr_long_ignored && dur >= 30 && dur < 800 && streaming && _view == ViewId::LIVE) {
            ESP_LOGI(TAG, "PWR short-press (%lld ms) -> shutter release", static_cast<long long>(dur));
            _ctrl.requestShutter();
        }
        _pwr_long_ignored = false;
    }
}

void AlphaViewUi::startWifiScan(void)
{
    if (_scan_in_progress.exchange(true)) return;
    _scan_ready.store(false);
    if (_lbl_wifi_scan_status) {
        lv_label_set_text(_lbl_wifi_scan_status, "Scanning 2.4GHz Wi-Fi...");
    }
    if (_wifi_list_cont) {
        lv_obj_clean(_wifi_list_cont);
    }
    xTaskCreate(&AlphaViewUi::wifiScanTask, "av_wifi_scan", 4096, this, 2, nullptr);
}

void AlphaViewUi::wifiScanTask(void *arg)
{
    auto *self = static_cast<AlphaViewUi *>(arg);
    orb_sys::WifiApEntry aps[16] = {};
    size_t cnt = 0;
    orb_sys::wifiStaScan(aps, 16, &cnt);
    if (!self->_destroying.load() && self->_scan_mux &&
        xSemaphoreTake(self->_scan_mux, pdMS_TO_TICKS(100)) == pdTRUE) {
        self->_scan_results.assign(aps, aps + cnt);
        self->_scan_ready.store(true);
        xSemaphoreGive(self->_scan_mux);
    }
    self->_scan_in_progress.store(false);
    vTaskDelete(nullptr);
}

void AlphaViewUi::populateWifiList(void)
{
    if (!_wifi_list_cont || !_scan_mux) return;
    std::vector<orb_sys::WifiApEntry> list;
    if (xSemaphoreTake(_scan_mux, pdMS_TO_TICKS(30)) == pdTRUE) {
        list = _scan_results;
        xSemaphoreGive(_scan_mux);
    }

    lv_obj_clean(_wifi_list_cont);
    if (list.empty()) {
        lv_label_set_text(_lbl_wifi_scan_status, "No networks found");
        return;
    }
    char hdr[48];
    std::snprintf(hdr, sizeof(hdr), "Found %u networks", static_cast<unsigned>(list.size()));
    lv_label_set_text(_lbl_wifi_scan_status, hdr);

    for (const auto &ap : list) {
        char label[48];
        std::snprintf(label, sizeof(label), "%s (%ddBm)", ap.ssid, static_cast<int>(ap.rssi));
        lv_obj_t *btn = orb_ui::makeCapsuleBtn(
            _wifi_list_cont, 312, 46, orb_ui::COL_SURFACE, orb_ui::COL_SURFACE_ALT,
            ap.open ? ORB_ICON_WIFI : ORB_ICON_LOCK, label,
            &lv_font_montserrat_12, orb_ui::COL_TEXT_PRIMARY, nullptr, nullptr);
        // Copy SSID into button user data? Store index into _scan_results instead (safe)
        const size_t idx = static_cast<size_t>(&ap - list.data());
        lv_obj_set_user_data(btn, reinterpret_cast<void *>(idx));
        lv_obj_add_event_cb(
            btn,
            [](lv_event_t *e) {
                auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
                size_t i = reinterpret_cast<size_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_target(e))));
                orb_sys::WifiApEntry chosen = {};
                bool ok = false;
                if (self->_scan_mux && xSemaphoreTake(self->_scan_mux, pdMS_TO_TICKS(30)) == pdTRUE) {
                    if (i < self->_scan_results.size()) {
                        chosen = self->_scan_results[i];
                        ok = true;
                    }
                    xSemaphoreGive(self->_scan_mux);
                }
                if (!ok) return;
                if (chosen.open) {
                    self->_ctrl.setCameraWifi(chosen.ssid, "");
                    self->showView(ViewId::CONNECT);
                } else {
                    self->openWifiPassFor(chosen.ssid);
                }
            },
            LV_EVENT_CLICKED, this);
    }
}

void AlphaViewUi::openWifiPassFor(const char *ssid)
{
    std::snprintf(_pending_ssid, sizeof(_pending_ssid), "%s", ssid ? ssid : "");
    const char *init_pw = (std::strcmp(_pending_ssid, _ctrl.prefs().cam_ssid) == 0)
                              ? _ctrl.prefs().cam_pass
                              : "";
    if (_ta_pass) {
        lv_textarea_set_text(_ta_pass, init_pw);
        lv_textarea_set_cursor_pos(_ta_pass, LV_TEXTAREA_CURSOR_LAST);
    }
    if (_lbl_pass_ssid) {
        char hdr[80];
        std::snprintf(hdr, sizeof(hdr), "[%s] (%u)", init_pw,
                      static_cast<unsigned>(std::strlen(init_pw)));
        lv_label_set_text(_lbl_pass_ssid, hdr);
    }
    showView(ViewId::WIFI_PASS);
}

void AlphaViewUi::openIpInput(void)
{
    std::snprintf(_ip_edit_buf, sizeof(_ip_edit_buf), "%s", _ctrl.prefs().cam_ip);
    if (_lbl_ip_val) {
        lv_label_set_text(_lbl_ip_val, _ip_edit_buf[0] ? _ip_edit_buf : "Auto (SSDP)");
    }
    showView(ViewId::IP_INPUT);
}

void AlphaViewUi::onDockHideTimer(lv_timer_t *t)
{
    auto *self = static_cast<AlphaViewUi *>(lv_timer_get_user_data(t));
    self->_dock_timer = nullptr;
    self->showDock(false);
}

void AlphaViewUi::onFlashTimer(lv_timer_t *t)
{
    auto *self = static_cast<AlphaViewUi *>(lv_timer_get_user_data(t));
    self->_flash_timer = nullptr;
    if (self->_flash_overlay) {
        lv_obj_add_flag(self->_flash_overlay, LV_OBJ_FLAG_HIDDEN);
    }
}

void AlphaViewUi::onPreSleep(void *ctx)
{
    auto *self = static_cast<AlphaViewUi *>(ctx);
    if (!self || self->_destroying.load()) return;

    ESP_LOGI(TAG, "Pre-sleep callback: stopping PTP-IP stream cleanly before Wi-Fi teardown");
    if (self->_lv_img) {
        lv_image_set_src(self->_lv_img, nullptr);
    }
    self->_last_frame_seq = 0;
    self->showView(ViewId::CONNECT);
    if (self->_lbl_conn_status) {
        lv_label_set_text(self->_lbl_conn_status, "Disconnected");
    }
    // Stop worker tasks & close TCP sockets BEFORE orb_sys tears down Wi-Fi STA / netif
    self->_ctrl.stop(false);
}

void AlphaViewUi::onTickTimer(lv_timer_t *t)
{
    auto *self = static_cast<AlphaViewUi *>(lv_timer_get_user_data(t));
    if (!self || self->_paused || self->_destroying.load()) return;

    if (self->_scan_ready.exchange(false) && self->_view == ViewId::WIFI_LIST) {
        self->populateWifiList();
    }

    UiSnapshot snap = {};
    self->_ctrl.getSnapshot(snap);

    self->pollPwrButton(snap.phase == ConnPhase::STREAMING);

    // Auto-switch between CONNECT and LIVE on connection state change
    if (snap.phase == ConnPhase::STREAMING && self->_view == ViewId::CONNECT) {
        self->showView(ViewId::LIVE);
    } else if (snap.phase == ConnPhase::ERROR && self->_view == ViewId::LIVE) {
        self->showView(ViewId::CONNECT);
    }

    if (self->_view == ViewId::CONNECT) {
        if (self->_lbl_conn_status) lv_label_set_text(self->_lbl_conn_status, snap.status_msg);
        if (self->_lbl_conn_sub) {
            if (snap.phase == ConnPhase::PAIRING) {
                lv_label_set_text(self->_lbl_conn_sub, "Confirm pairing dialog on camera");
            } else if (snap.active_ip[0]) {
                char sub[64];
                std::snprintf(sub, sizeof(sub), "Target: %s:15740", snap.active_ip);
                lv_label_set_text(self->_lbl_conn_sub, sub);
            } else {
                lv_label_set_text(self->_lbl_conn_sub, "Wi-Fi PTP-IP (SSH Off)");
            }
        }
    } else if (self->_view == ViewId::LIVE) {
        // Atomic same-tick update of live image + all 16 LVGL reticles (zero frame desync)
        if (snap.frame_buf && snap.frame_seq != self->_last_frame_seq) {
            self->_last_frame_seq = snap.frame_seq;
            self->_live_dsc.data = snap.frame_buf;
            lv_image_set_src(self->_lv_img, &self->_live_dsc);
            lv_obj_invalidate(self->_lv_img);
            self->updateReticles(snap);
        }
        self->updateOsdLabels(snap);

        if (self->_lbl_review_pill) {
            if (snap.postview_active) lv_obj_clear_flag(self->_lbl_review_pill, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(self->_lbl_review_pill, LV_OBJ_FLAG_HIDDEN);
        }

        if (snap.shutter_flash_seq != self->_last_flash_seq) {
            self->_last_flash_seq = snap.shutter_flash_seq;
            if (self->_flash_overlay) {
                lv_obj_clear_flag(self->_flash_overlay, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(self->_flash_overlay);
                if (self->_flash_timer) lv_timer_delete(self->_flash_timer);
                self->_flash_timer = lv_timer_create(&AlphaViewUi::onFlashTimer, 120, self);
                lv_timer_set_repeat_count(self->_flash_timer, 1);
            }
        }
    } else if (self->_view == ViewId::SETTINGS) {
        self->updateSettingsUi(snap);
    }
}

} // namespace alphaview
