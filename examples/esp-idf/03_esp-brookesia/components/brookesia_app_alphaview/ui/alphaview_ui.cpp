#include "ui/alphaview_ui.hpp"

#include <cstdio>
#include <cstring>
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "orb_ui_theme.hpp"
#include "storage/alphaview_gallery.hpp"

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

    // Keep only CONNECT and LIVE resident before Wi-Fi init to preserve internal SRAM.
    // All secondary views (GALLERY, SETTINGS, WIFI_LIST, WIFI_PASS, IP_INPUT) are
    // lazily created in showView() and asynchronously deleted when leaving them.
    buildConnectView();
    buildLiveView();

    showView(ViewId::CONNECT);
    orb_sys::setForegroundWifiBusy(true);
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
    orb_sys::setForegroundWifiBusy(false);
    if (_tick_timer) {
        lv_timer_delete(_tick_timer);
        _tick_timer = nullptr;
    }
    if (_dock_timer) {
        lv_timer_delete(_dock_timer);
        _dock_timer = nullptr;
    }
    if (_toast_timer) {
        lv_timer_delete(_toast_timer);
        _toast_timer = nullptr;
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
    if (_gal_img) {
        lv_image_set_src(_gal_img, nullptr);
    }
    releaseGalleryPreviewBuf();
    _gal_files.clear();

    _ctrl.stop(true);

    if (_scan_mux) {
        vSemaphoreDelete(_scan_mux);
        _scan_mux = nullptr;
    }

    _screen = nullptr;
    _v_connect = _v_live = _v_gallery = _v_settings = _v_wifi_list = _v_wifi_pass = _v_ip_input = nullptr;
    _lbl_conn_title = _lbl_conn_status = _lbl_conn_sub = nullptr;
    _lv_img = nullptr;
    for (auto &r : _reticles) r = nullptr;
    _osd_top_grad = _osd_top_wrap = _mode_grp = nullptr;
    _ol_cam_icon.reset();
    _ol_mode.reset();
    _ol_bat_icon.reset();
    _ol_bat_pct.reset();
    _ol_remain.reset();
    _ol_af_mode.reset();
    _ol_area.reset();
    _osd_bot_grad = _osd_bot_wrap = nullptr;
    _ol_ss.reset();
    _ol_ap.reset();
    _ol_ev_pm.reset();
    _ol_ev.reset();
    _ol_iso.reset();
    _ol_wb.reset();
    _ol_dro.reset();
    _lbl_review_pill = _lbl_toast = _flash_overlay = nullptr;
    _dock_bar = _btn_dock_osd = _btn_dock_ovl = nullptr;
    _gal_img = _gal_touch_layer = _lbl_gal_count = _lbl_gal_ref_badge = _lbl_gal_empty = _lbl_gal_hint = nullptr;
    _btn_gal_prev = _btn_gal_next = _btn_gal_use = _btn_gal_del = _gal_del_modal = nullptr;
    _lbl_set_ip = _lbl_set_wifi = _lbl_set_info = _btn_set_osd = _btn_set_frames = nullptr;
    for (auto &b : _btn_qual) b = nullptr;
    for (auto &b : _btn_ovl_mode) b = nullptr;
    for (auto &b : _btn_ovl_opa) b = nullptr;
    for (auto &b : _btn_ovl_eth) b = nullptr;
    for (auto &b : _btn_ovl_ecol) b = nullptr;
    _btn_set_clear_ref = nullptr;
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
    if (_view == ViewId::GALLERY) {
        if (_gal_del_modal && !lv_obj_has_flag(_gal_del_modal, LV_OBJ_FLAG_HIDDEN)) {
            showGalleryDeleteModal(false);
            return true;
        }
        UiSnapshot snap = {};
        _ctrl.getSnapshot(snap);
        if (_gal_return_view == ViewId::SETTINGS) {
            showView(ViewId::SETTINGS);
        } else {
            showView(snap.phase == ConnPhase::STREAMING ? ViewId::LIVE : ViewId::CONNECT);
        }
        return true;
    }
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

void AlphaViewUi::destroyGalleryView(void)
{
    if (_gal_img) {
        lv_image_set_src(_gal_img, nullptr);
    }
    releaseGalleryPreviewBuf();
    _ctrl.setGalleryActive(false);
    if (_v_gallery) {
        lv_obj_add_flag(_v_gallery, LV_OBJ_FLAG_HIDDEN);
        lv_obj_delete_async(_v_gallery);
        _v_gallery = nullptr;
    }
    _gal_img = _gal_touch_layer = _lbl_gal_count = _lbl_gal_ref_badge = _lbl_gal_empty = _lbl_gal_hint = nullptr;
    _btn_gal_prev = _btn_gal_next = _btn_gal_use = _btn_gal_del = _gal_del_modal = nullptr;
}

void AlphaViewUi::destroySettingsView(void)
{
    if (_v_settings) {
        lv_obj_add_flag(_v_settings, LV_OBJ_FLAG_HIDDEN);
        lv_obj_delete_async(_v_settings);
        _v_settings = nullptr;
    }
    _lbl_set_ip = _lbl_set_wifi = _lbl_set_info = _btn_set_osd = _btn_set_frames = nullptr;
    for (auto &b : _btn_qual) b = nullptr;
    for (auto &b : _btn_ovl_mode) b = nullptr;
    for (auto &b : _btn_ovl_opa) b = nullptr;
    for (auto &b : _btn_ovl_eth) b = nullptr;
    for (auto &b : _btn_ovl_ecol) b = nullptr;
    _btn_set_clear_ref = nullptr;
}

void AlphaViewUi::destroyWifiListView(void)
{
    if (_v_wifi_list) {
        lv_obj_add_flag(_v_wifi_list, LV_OBJ_FLAG_HIDDEN);
        lv_obj_delete_async(_v_wifi_list);
        _v_wifi_list = nullptr;
    }
    _wifi_list_cont = _lbl_wifi_scan_status = nullptr;
}

void AlphaViewUi::destroyWifiPassView(void)
{
    if (_v_wifi_pass) {
        lv_obj_add_flag(_v_wifi_pass, LV_OBJ_FLAG_HIDDEN);
        lv_obj_delete_async(_v_wifi_pass);
        _v_wifi_pass = nullptr;
    }
    _lbl_pass_ssid = _ta_pass = _kb_pass = nullptr;
}

void AlphaViewUi::destroyIpInputView(void)
{
    if (_v_ip_input) {
        lv_obj_add_flag(_v_ip_input, LV_OBJ_FLAG_HIDDEN);
        lv_obj_delete_async(_v_ip_input);
        _v_ip_input = nullptr;
    }
    _lbl_ip_val = nullptr;
}

void AlphaViewUi::showView(ViewId v)
{
    _view = v;

    // Hide resident views
    if (_v_connect) lv_obj_add_flag(_v_connect, LV_OBJ_FLAG_HIDDEN);
    if (_v_live) lv_obj_add_flag(_v_live, LV_OBJ_FLAG_HIDDEN);
    if (v != ViewId::LIVE && _lv_img) {
        lv_image_set_src(_lv_img, nullptr);
    }

    // Destroy any non-target lazy subviews immediately (async-safe inside LVGL click callbacks)
    if (v != ViewId::GALLERY && _v_gallery) destroyGalleryView();
    if (v != ViewId::SETTINGS && _v_settings) destroySettingsView();
    if (v != ViewId::WIFI_LIST && _v_wifi_list) destroyWifiListView();
    if (v != ViewId::WIFI_PASS && _v_wifi_pass) destroyWifiPassView();
    if (v != ViewId::IP_INPUT && _v_ip_input) destroyIpInputView();

    // Lazily create target subview if needed
    lv_obj_t *target = nullptr;
    switch (v) {
    case ViewId::CONNECT:
        target = _v_connect;
        break;
    case ViewId::LIVE:
        target = _v_live;
        break;
    case ViewId::GALLERY:
        if (!_v_gallery) buildGalleryView();
        target = _v_gallery;
        break;
    case ViewId::SETTINGS:
        if (!_v_settings) buildSettingsView();
        target = _v_settings;
        break;
    case ViewId::WIFI_LIST:
        if (!_v_wifi_list) buildWifiListView();
        target = _v_wifi_list;
        break;
    case ViewId::WIFI_PASS:
        if (!_v_wifi_pass) buildWifiPassView();
        target = _v_wifi_pass;
        break;
    case ViewId::IP_INPUT:
        if (!_v_ip_input) buildIpInputView();
        target = _v_ip_input;
        break;
    }

    if (target) {
        lv_obj_clear_flag(target, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(target);
    }
    if (v == ViewId::LIVE) {
        _last_frame_seq = 0; // Force immediate redraw of latest frame upon returning to LIVE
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
    lv_obj_set_size(card, 326, 196);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, -38);
    orb_ui::styleFlatContainer(card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 16);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(card, 8, 0);

    _lbl_conn_title = lv_label_create(card);
    lv_label_set_text(_lbl_conn_title, "AlphaView");
    lv_obj_set_style_text_font(_lbl_conn_title, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(_lbl_conn_title, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    _lbl_conn_status = lv_label_create(card);
    lv_label_set_text(_lbl_conn_status, "Starting...");
    lv_obj_set_width(_lbl_conn_status, 294);
    lv_obj_set_style_text_align(_lbl_conn_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(_lbl_conn_status, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(_lbl_conn_status, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

    _lbl_conn_sub = lv_label_create(card);
    lv_label_set_text(_lbl_conn_sub, "Wi-Fi PTP-IP");
    lv_obj_set_width(_lbl_conn_sub, 294);
    lv_obj_set_style_text_align(_lbl_conn_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(_lbl_conn_sub, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(_lbl_conn_sub, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    // Primary action row
    lv_obj_t *row = lv_obj_create(_v_connect);
    lv_obj_set_size(row, 316, 54);
    lv_obj_align(row, LV_ALIGN_CENTER, 0, 98);
    orb_ui::styleFlatContainer(row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 14, 0);

    orb_ui::makeCapsuleBtn(
        row, 148, 50, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_REFRESH, "Connect", &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->_ctrl.reconnect();
        },
        this);

    orb_ui::makeCapsuleBtn(
        row, 148, 50, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_WIFI, "Setup", &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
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
    lv_obj_set_size(_osd_top_grad, orb_ui::SCREEN_SIZE, 108);
    lv_obj_set_pos(_osd_top_grad, 0, 0);
    orb_ui::styleFlatContainer(_osd_top_grad, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_set_style_bg_grad(_osd_top_grad, &s_top_grad, 0);
    lv_obj_clear_flag(_osd_top_grad, LV_OBJ_FLAG_CLICKABLE);

    _osd_bot_grad = lv_obj_create(_v_live);
    lv_obj_set_size(_osd_bot_grad, orb_ui::SCREEN_SIZE, 116);
    lv_obj_set_pos(_osd_bot_grad, 0, orb_ui::SCREEN_SIZE - 116);
    orb_ui::styleFlatContainer(_osd_bot_grad, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_set_style_bg_grad(_osd_bot_grad, &s_bot_grad, 0);
    lv_obj_clear_flag(_osd_bot_grad, LV_OBJ_FLAG_CLICKABLE);

    // Top HUD (>= 20px):
    //   Row 1: Battery + Remaining shots
    //   Row 2: Camera icon + Exposure mode + AF mode + Focus area
    _osd_top_wrap = lv_obj_create(_v_live);
    lv_obj_set_size(_osd_top_wrap, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(_osd_top_wrap, LV_ALIGN_TOP_MID, 0, 26);
    orb_ui::styleFlatContainer(_osd_top_wrap, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_clear_flag(_osd_top_wrap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(_osd_top_wrap, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_osd_top_wrap, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(_osd_top_wrap, 4, 0);

    lv_obj_t *top_row1 = makeHudRow(_osd_top_wrap, 12);
    lv_obj_t *bat_grp = makeHudRow(top_row1, 3);
    _ol_bat_icon.create(bat_grp, &orb_font_icons_22, 0xFFFFFF, ORB_ICON_BATTERY);
    _ol_bat_pct.create(bat_grp, &lv_font_montserrat_20, 0xFFFFFF, "--%");
    _ol_remain.create(top_row1, &lv_font_montserrat_20, 0xFFFFFF, "---");

    lv_obj_t *top_row2 = makeHudRow(_osd_top_wrap, 10);
    _mode_grp = makeHudRow(top_row2, 3);
    _ol_cam_icon.create(_mode_grp, &orb_font_icons_22, 0xFFFFFF, ORB_ICON_CAMERA);
    _ol_mode.create(_mode_grp, &lv_font_montserrat_20, 0xFFFFFF, "M");
    _ol_af_mode.create(top_row2, &lv_font_montserrat_20, 0xFFFFFF, "AF");
    _ol_area.create(top_row2, &lv_font_montserrat_20, orb_ui::COL_TEXT_SPEC, "--");

    // Bottom HUD (>= 20px):
    //   Row 1: Shutter speed + F-stop + EV (±0.0) + ISO
    //   Row 2: White balance + DRO
    _osd_bot_wrap = lv_obj_create(_v_live);
    lv_obj_set_size(_osd_bot_wrap, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(_osd_bot_wrap, LV_ALIGN_BOTTOM_MID, 0, -34);
    orb_ui::styleFlatContainer(_osd_bot_wrap, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_clear_flag(_osd_bot_wrap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(_osd_bot_wrap, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_osd_bot_wrap, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(_osd_bot_wrap, 4, 0);

    lv_obj_t *bot_row1 = makeHudRow(_osd_bot_wrap, 10);
    _ol_ss.create(bot_row1, &lv_font_montserrat_20, 0xFFFFFF, "--");
    _ol_ap.create(bot_row1, &lv_font_montserrat_20, 0xFFFFFF, "F--");
    lv_obj_t *ev_grp = makeHudRow(bot_row1, 0);
    _ol_ev_pm.create(ev_grp, &orb_font_icons_22, 0xFFFFFF, ORB_ICON_PLUS_MINUS);
    _ol_ev.create(ev_grp, &lv_font_montserrat_20, 0xFFFFFF, "0.0");
    _ol_iso.create(bot_row1, &lv_font_montserrat_20, 0xFFFFFF, "ISO --");

    lv_obj_t *bot_row2 = makeHudRow(_osd_bot_wrap, 12);
    _ol_wb.create(bot_row2, &lv_font_montserrat_20, orb_ui::COL_TEXT_SPEC, "--");
    _ol_dro.create(bot_row2, &lv_font_montserrat_20, orb_ui::COL_TEXT_SPEC, "DRO --");

    // Post-shot review pill (hidden unless postview_active, placed clear of 2-row top HUD)
    _lbl_review_pill = lv_label_create(_v_live);
    lv_label_set_text(_lbl_review_pill, "REVIEW");
    lv_obj_set_style_bg_color(_lbl_review_pill, lv_color_hex(orb_ui::COL_ACCENT), 0);
    lv_obj_set_style_bg_opa(_lbl_review_pill, LV_OPA_80, 0);
    lv_obj_set_style_radius(_lbl_review_pill, 12, 0);
    lv_obj_set_style_pad_hor(_lbl_review_pill, 12, 0);
    lv_obj_set_style_pad_ver(_lbl_review_pill, 4, 0);
    lv_obj_set_style_text_font(_lbl_review_pill, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(_lbl_review_pill, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(_lbl_review_pill, LV_ALIGN_TOP_MID, 0, 96);
    lv_obj_add_flag(_lbl_review_pill, LV_OBJ_FLAG_HIDDEN);

    // Tap-to-show 2-row spacious dock (54x54 buttons, wide gap between Settings and Home to prevent mis-taps)
    _dock_bar = lv_obj_create(_v_live);
    lv_obj_set_size(_dock_bar, 256, 148);
    lv_obj_align(_dock_bar, LV_ALIGN_BOTTOM_MID, 0, -40);
    orb_ui::styleFlatContainer(_dock_bar, 0x000000, LV_OPA_70, 28, 12);
    lv_obj_set_flex_flow(_dock_bar, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_dock_bar, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(_dock_bar, 16, 0);
    lv_obj_add_flag(_dock_bar, LV_OBJ_FLAG_HIDDEN);

    // Row 1: OSD / OVL / Gallery (54x54, gap 24)
    lv_obj_t *dock_r1 = lv_obj_create(_dock_bar);
    lv_obj_set_size(dock_r1, 232, 56);
    orb_ui::styleFlatContainer(dock_r1, 0x000000, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(dock_r1, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dock_r1, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(dock_r1, 24, 0);

    _btn_dock_osd = orb_ui::makeCircleIconBtn(
        dock_r1, 54, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_SUN, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->_ctrl.setOsdEnabled(!self->_ctrl.prefs().osd_on);
            self->updateDockButtons();
            UiSnapshot snap = {};
            self->_ctrl.getSnapshot(snap);
            self->updateReticles(snap);
            self->showDock(true);
        },
        this);

    // Overlay pure ON/OFF toggle (never navigates; shows toast if no reference is set)
    _btn_dock_ovl = orb_ui::makeCapsuleBtn(
        dock_r1, 62, 54, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        nullptr, "OVL", &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            if (!self->_ctrl.hasReferencePhoto()) {
                self->showLiveToast("Set OVL Image\nin Settings");
                self->showDock(true);
                return;
            }
            self->_ctrl.setOverlayEnabled(!self->_ctrl.isOverlayEnabled());
            self->updateDockButtons();
            self->showDock(true);
        },
        this);
    lv_obj_set_style_radius(_btn_dock_ovl, LV_RADIUS_CIRCLE, 0);

    // AlphaView-only capture gallery (VIEW_GALLERY in BROWSE mode)
    orb_ui::makeCircleIconBtn(
        dock_r1, 54, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_IMAGE_PLUS, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->openGallery(ViewId::LIVE, GalleryMode::BROWSE);
        },
        this);

    // Row 2: Settings / Home (54x54, wide 64px separation + danger tint on Home)
    lv_obj_t *dock_r2 = lv_obj_create(_dock_bar);
    lv_obj_set_size(dock_r2, 232, 56);
    orb_ui::styleFlatContainer(dock_r2, 0x000000, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(dock_r2, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dock_r2, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(dock_r2, 64, 0);

    orb_ui::makeCircleIconBtn(
        dock_r2, 54, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_SETTINGS, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->showView(ViewId::SETTINGS);
        },
        this);

    orb_ui::makeCircleIconBtn(
        dock_r2, 54, orb_ui::COL_DANGER_BG, orb_ui::COL_DANGER_PRESSED,
        ORB_ICON_HOME, orb_ui::COL_DANGER_TEXT,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            if (self->_on_exit) self->_on_exit(self->_exit_ctx);
        },
        this);

    // Live toast pill (guidance when tapping OVL without a reference image)
    _lbl_toast = lv_label_create(_v_live);
    lv_label_set_text(_lbl_toast, "");
    lv_obj_set_style_bg_color(_lbl_toast, lv_color_hex(orb_ui::COL_SURFACE), 0);
    lv_obj_set_style_bg_opa(_lbl_toast, LV_OPA_90, 0);
    lv_obj_set_style_radius(_lbl_toast, 16, 0);
    lv_obj_set_style_pad_hor(_lbl_toast, 18, 0);
    lv_obj_set_style_pad_ver(_lbl_toast, 10, 0);
    lv_obj_set_style_text_align(_lbl_toast, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(_lbl_toast, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(_lbl_toast, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    lv_obj_align(_lbl_toast, LV_ALIGN_CENTER, 0, -24);
    lv_obj_clear_flag(_lbl_toast, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_lbl_toast, LV_OBJ_FLAG_HIDDEN);

    // Shutter flash overlay (full-screen white translucent flash)
    _flash_overlay = lv_obj_create(_v_live);
    lv_obj_set_size(_flash_overlay, orb_ui::SCREEN_SIZE, orb_ui::SCREEN_SIZE);
    lv_obj_set_pos(_flash_overlay, 0, 0);
    orb_ui::styleFlatContainer(_flash_overlay, 0xFFFFFF, LV_OPA_50, 0, 0);
    lv_obj_clear_flag(_flash_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_flash_overlay, LV_OBJ_FLAG_HIDDEN);
}

void AlphaViewUi::buildGalleryView(void)
{
    _v_gallery = makeViewRoot(_screen);

    // Full-screen 466x466 preview image
    _gal_img = lv_image_create(_v_gallery);
    lv_obj_set_size(_gal_img, orb_ui::SCREEN_SIZE, orb_ui::SCREEN_SIZE);
    lv_obj_set_pos(_gal_img, 0, 0);
    lv_obj_clear_flag(_gal_img, LV_OBJ_FLAG_CLICKABLE);

    // Full-screen transparent gesture layer (handles left/right swipe + center tap cleanly)
    _gal_touch_layer = lv_obj_create(_v_gallery);
    lv_obj_set_size(_gal_touch_layer, orb_ui::SCREEN_SIZE, orb_ui::SCREEN_SIZE);
    lv_obj_set_pos(_gal_touch_layer, 0, 0);
    orb_ui::styleFlatContainer(_gal_touch_layer, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_add_flag(_gal_touch_layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(_gal_touch_layer, &AlphaViewUi::onGalleryTouch, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(_gal_touch_layer, &AlphaViewUi::onGalleryTouch, LV_EVENT_RELEASED, this);

    _gal_dsc = {};
    _gal_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    _gal_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    _gal_dsc.header.w = LiveViewDecoder::OUT_DIM;
    _gal_dsc.header.h = LiveViewDecoder::OUT_DIM;
    _gal_dsc.header.stride = LiveViewDecoder::OUT_DIM * 2;
    _gal_dsc.data_size = LiveViewDecoder::OUT_BYTES;
    _gal_dsc.data = nullptr;

    // Top counter + REF badge
    lv_obj_t *top_bar = lv_obj_create(_v_gallery);
    lv_obj_set_size(top_bar, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(top_bar, LV_ALIGN_TOP_MID, 0, 32);
    orb_ui::styleFlatContainer(top_bar, 0x000000, LV_OPA_60, 14, 0);
    lv_obj_set_style_pad_hor(top_bar, 12, 0);
    lv_obj_set_style_pad_ver(top_bar, 4, 0);
    lv_obj_set_flex_flow(top_bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_bar, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(top_bar, 8, 0);
    lv_obj_clear_flag(top_bar, LV_OBJ_FLAG_CLICKABLE);

    _lbl_gal_count = lv_label_create(top_bar);
    lv_label_set_text(_lbl_gal_count, "0 / 0");
    lv_obj_set_style_text_font(_lbl_gal_count, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(_lbl_gal_count, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

    _lbl_gal_ref_badge = lv_label_create(top_bar);
    lv_label_set_text(_lbl_gal_ref_badge, "OVL");
    lv_obj_set_style_bg_color(_lbl_gal_ref_badge, lv_color_hex(orb_ui::COL_ACCENT), 0);
    lv_obj_set_style_bg_opa(_lbl_gal_ref_badge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(_lbl_gal_ref_badge, 8, 0);
    lv_obj_set_style_pad_hor(_lbl_gal_ref_badge, 6, 0);
    lv_obj_set_style_pad_ver(_lbl_gal_ref_badge, 2, 0);
    lv_obj_set_style_text_font(_lbl_gal_ref_badge, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(_lbl_gal_ref_badge, lv_color_hex(0xFFFFFF), 0);
    lv_obj_add_flag(_lbl_gal_ref_badge, LV_OBJ_FLAG_HIDDEN);

    // Empty state label
    _lbl_gal_empty = lv_label_create(_v_gallery);
    lv_label_set_text(_lbl_gal_empty, "No photos\nPress PWR to shoot");
    lv_obj_set_width(_lbl_gal_empty, 300);
    lv_obj_set_style_text_align(_lbl_gal_empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(_lbl_gal_empty, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(_lbl_gal_empty, lv_color_hex(orb_ui::COL_TEXT_META), 0);
    lv_obj_center(_lbl_gal_empty);

    // Tap hint pill
    _lbl_gal_hint = lv_label_create(_v_gallery);
    lv_label_set_text(_lbl_gal_hint, "Tap or Use");
    lv_obj_set_style_bg_color(_lbl_gal_hint, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(_lbl_gal_hint, LV_OPA_60, 0);
    lv_obj_set_style_radius(_lbl_gal_hint, 12, 0);
    lv_obj_set_style_pad_hor(_lbl_gal_hint, 12, 0);
    lv_obj_set_style_pad_ver(_lbl_gal_hint, 4, 0);
    lv_obj_set_style_text_font(_lbl_gal_hint, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(_lbl_gal_hint, lv_color_hex(orb_ui::COL_TEXT_SPEC), 0);
    lv_obj_align(_lbl_gal_hint, LV_ALIGN_BOTTOM_MID, 0, -108);
    lv_obj_clear_flag(_lbl_gal_hint, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_lbl_gal_hint, LV_OBJ_FLAG_HIDDEN);

    // Left / Right navigation buttons
    _btn_gal_prev = orb_ui::makeCapsuleBtn(
        _v_gallery, 46, 46, 0x000000, orb_ui::COL_SURFACE_PRESSED,
        nullptr, "<", &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            if (self->_gal_files.size() > 1) {
                const size_t next = (self->_gal_index == 0) ? (self->_gal_files.size() - 1) : (self->_gal_index - 1);
                self->showGalleryIndex(next);
            }
        },
        this);
    lv_obj_set_style_radius(_btn_gal_prev, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(_btn_gal_prev, LV_OPA_60, 0);
    lv_obj_align(_btn_gal_prev, LV_ALIGN_LEFT_MID, 14, 0);

    _btn_gal_next = orb_ui::makeCapsuleBtn(
        _v_gallery, 46, 46, 0x000000, orb_ui::COL_SURFACE_PRESSED,
        nullptr, ">", &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            if (self->_gal_files.size() > 1) {
                const size_t next = (self->_gal_index + 1) % self->_gal_files.size();
                self->showGalleryIndex(next);
            }
        },
        this);
    lv_obj_set_style_radius(_btn_gal_next, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(_btn_gal_next, LV_OPA_60, 0);
    lv_obj_align(_btn_gal_next, LV_ALIGN_RIGHT_MID, -14, 0);

    // Bottom action bar: Back / Use as Overlay (PICK_REF only) / Delete (BROWSE only)
    lv_obj_t *bot = lv_obj_create(_v_gallery);
    lv_obj_set_size(bot, 256, 64);
    lv_obj_align(bot, LV_ALIGN_BOTTOM_MID, 0, -34);
    orb_ui::styleFlatContainer(bot, 0x000000, LV_OPA_70, 32, 6);
    lv_obj_set_flex_flow(bot, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bot, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bot, 18, 0);

    orb_ui::makeCircleIconBtn(
        bot, 50, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_ARROW_LEFT, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->handleBack();
        },
        this);

    _btn_gal_use = orb_ui::makeCapsuleBtn(
        bot, 114, 50, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_CHECK, "Use", &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->applyCurrentGalleryAsOverlay();
        },
        this);

    _btn_gal_del = orb_ui::makeCircleIconBtn(
        bot, 50, orb_ui::COL_DANGER_BG, orb_ui::COL_DANGER_PRESSED,
        ORB_ICON_TRASH_2, orb_ui::COL_DANGER_TEXT,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            if (!self->_gal_files.empty()) {
                self->showGalleryDeleteModal(true);
            }
        },
        this);

    // Delete confirmation modal (466x466 backdrop inside VIEW_GALLERY)
    _gal_del_modal = lv_obj_create(_v_gallery);
    lv_obj_set_size(_gal_del_modal, orb_ui::SCREEN_SIZE, orb_ui::SCREEN_SIZE);
    lv_obj_set_pos(_gal_del_modal, 0, 0);
    orb_ui::styleFlatContainer(_gal_del_modal, 0x000000, LV_OPA_80, 0, 0);
    lv_obj_add_flag(_gal_del_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(_gal_del_modal, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *mcard = lv_obj_create(_gal_del_modal);
    lv_obj_set_size(mcard, 296, 174);
    lv_obj_center(mcard);
    orb_ui::styleFlatContainer(mcard, orb_ui::COL_SURFACE, LV_OPA_COVER, 28, 20);
    lv_obj_set_flex_flow(mcard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(mcard, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(mcard, 18, 0);

    lv_obj_t *mtitle = lv_label_create(mcard);
    lv_label_set_text(mtitle, "Delete photo?");
    lv_obj_set_style_text_font(mtitle, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(mtitle, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

    lv_obj_t *mbtns = lv_obj_create(mcard);
    lv_obj_set_size(mbtns, 160, 52);
    orb_ui::styleFlatContainer(mbtns, orb_ui::COL_SURFACE, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(mbtns, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(mbtns, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(mbtns, 28, 0);

    orb_ui::makeCircleIconBtn(
        mbtns, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_X, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->showGalleryDeleteModal(false);
        },
        this);

    orb_ui::makeCircleIconBtn(
        mbtns, 48, orb_ui::COL_DANGER_BG, orb_ui::COL_DANGER_PRESSED,
        ORB_ICON_CHECK, orb_ui::COL_DANGER_TEXT,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->confirmGalleryDelete();
        },
        this);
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
    lv_label_set_text(title, "Settings");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

    // Camera IP & Wi-Fi card
    lv_obj_t *net_card = lv_obj_create(scroll);
    lv_obj_set_size(net_card, 328, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(net_card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 16);
    lv_obj_set_flex_flow(net_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(net_card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(net_card, 10, 0);

    _lbl_set_wifi = lv_label_create(net_card);
    lv_label_set_text(_lbl_set_wifi, "Wi-Fi: --");
    lv_obj_set_width(_lbl_set_wifi, 296);
    lv_obj_set_style_text_align(_lbl_set_wifi, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(_lbl_set_wifi, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(_lbl_set_wifi, lv_color_hex(orb_ui::COL_TEXT_SPEC), 0);

    _lbl_set_ip = lv_label_create(net_card);
    lv_label_set_text(_lbl_set_ip, "IP: Auto");
    lv_obj_set_width(_lbl_set_ip, 296);
    lv_obj_set_style_text_align(_lbl_set_ip, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(_lbl_set_ip, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(_lbl_set_ip, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    lv_obj_t *net_btns = lv_obj_create(net_card);
    lv_obj_set_size(net_btns, 296, 52);
    orb_ui::styleFlatContainer(net_btns, orb_ui::COL_SURFACE, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(net_btns, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(net_btns, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(net_btns, 12, 0);

    orb_ui::makeCapsuleBtn(
        net_btns, 142, 50, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_WIFI, "Wi-Fi", &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->showView(ViewId::WIFI_LIST);
            self->startWifiScan();
        },
        this);

    orb_ui::makeCapsuleBtn(
        net_btns, 142, 50, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_GLOBE, "Set IP", &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->openIpInput();
        },
        this);

    orb_ui::makeCapsuleBtn(
        net_card, 296, 50, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_REFRESH, "Reconnect", &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->_ctrl.reconnect();
            self->showView(ViewId::CONNECT);
        },
        this);

    // Display toggles card
    lv_obj_t *disp_card = lv_obj_create(scroll);
    lv_obj_set_size(disp_card, 328, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(disp_card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 16);
    lv_obj_set_flex_flow(disp_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(disp_card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(disp_card, 12, 0);

    lv_obj_t *tog_row = lv_obj_create(disp_card);
    lv_obj_set_size(tog_row, 296, 52);
    orb_ui::styleFlatContainer(tog_row, orb_ui::COL_SURFACE, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(tog_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tog_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(tog_row, 12, 0);

    _btn_set_osd = orb_ui::makeCapsuleBtn(
        tog_row, 142, 50, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_SUN, "OSD", &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->_ctrl.setOsdEnabled(!self->_ctrl.prefs().osd_on);
            UiSnapshot snap = {};
            self->_ctrl.getSnapshot(snap);
            self->updateSettingsUi(snap);
        },
        this);

    _btn_set_frames = orb_ui::makeCapsuleBtn(
        tog_row, 142, 50, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_COMPASS, "Frames", &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->_ctrl.setFramesEnabled(!self->_ctrl.prefs().frames_on);
            UiSnapshot snap = {};
            self->_ctrl.getSnapshot(snap);
            self->updateSettingsUi(snap);
        },
        this);

    // Live View Quality pills (0xD26A: 0x01=Low, 0x02=High)
    lv_obj_t *q_lbl = lv_label_create(disp_card);
    lv_label_set_text(q_lbl, "LV QUALITY");
    lv_obj_set_style_text_font(q_lbl, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(q_lbl, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    lv_obj_t *q_row = lv_obj_create(disp_card);
    lv_obj_set_size(q_row, 296, 50);
    orb_ui::styleFlatContainer(q_row, orb_ui::COL_SURFACE, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(q_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(q_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(q_row, 12, 0);

    static constexpr const char *QLABELS[2] = {"Low", "High"};
    for (uint8_t i = 0; i < 2; ++i) {
        _btn_qual[i] = orb_ui::makeCapsuleBtn(
            q_row, 142, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            nullptr, QLABELS[i], &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
                lv_obj_t *t = static_cast<lv_obj_t *>(lv_event_get_target(e));
                for (uint8_t idx = 0; idx < 2; ++idx) {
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

    // Alignment Overlay card (Ghost opacity / Edge sensitivity / Edge color / Select Ref)
    lv_obj_t *ovl_card = lv_obj_create(scroll);
    lv_obj_set_size(ovl_card, 328, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(ovl_card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 16);
    lv_obj_set_flex_flow(ovl_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(ovl_card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(ovl_card, 10, 0);

    auto makeSubLbl = [&](const char *txt) {
        lv_obj_t *l = lv_label_create(ovl_card);
        lv_label_set_text(l, txt);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(orb_ui::COL_TEXT_META), 0);
    };
    auto makeBtnRow = [&](lv_coord_t h, lv_coord_t col_gap) {
        lv_obj_t *r = lv_obj_create(ovl_card);
        lv_obj_set_size(r, 296, h);
        orb_ui::styleFlatContainer(r, orb_ui::COL_SURFACE, LV_OPA_TRANSP, 0, 0);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(r, col_gap, 0);
        return r;
    };

    makeSubLbl("OVL IMAGE");
    lv_obj_t *ovl_act = makeBtnRow(52, 12);
    orb_ui::makeCapsuleBtn(
        ovl_act, 142, 50, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_IMAGE_PLUS, "Select", &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->openGallery(ViewId::SETTINGS, GalleryMode::PICK_REF);
        },
        this);

    _btn_set_clear_ref = orb_ui::makeCapsuleBtn(
        ovl_act, 142, 50, orb_ui::COL_DANGER_BG, orb_ui::COL_DANGER_PRESSED,
        ORB_ICON_X, "Clear", &lv_font_montserrat_20, orb_ui::COL_DANGER_TEXT,
        [](lv_event_t *e) {
            auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
            self->_ctrl.clearReferencePhoto();
            UiSnapshot snap = {};
            self->_ctrl.getSnapshot(snap);
            self->updateSettingsUi(snap);
        },
        this);

    makeSubLbl("OVERLAY MODE");
    lv_obj_t *mode_row = makeBtnRow(50, 12);
    static constexpr const char *OVL_MODES[2] = {"Ghost", "Edge"};
    for (uint8_t i = 0; i < 2; ++i) {
        _btn_ovl_mode[i] = orb_ui::makeCapsuleBtn(
            mode_row, 142, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            nullptr, OVL_MODES[i], &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
                lv_obj_t *t = static_cast<lv_obj_t *>(lv_event_get_target(e));
                for (uint8_t idx = 0; idx < 2; ++idx) {
                    if (self->_btn_ovl_mode[idx] == t) {
                        self->_ctrl.setOverlayMode(idx);
                        UiSnapshot snap = {};
                        self->_ctrl.getSnapshot(snap);
                        self->updateSettingsUi(snap);
                        break;
                    }
                }
            },
            this);
    }

    makeSubLbl("OPACITY");
    lv_obj_t *opa_row = makeBtnRow(50, 10);
    static constexpr const char *OPA_LABELS[3] = {"25%", "50%", "75%"};
    for (uint8_t i = 0; i < 3; ++i) {
        _btn_ovl_opa[i] = orb_ui::makeCapsuleBtn(
            opa_row, 92, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            nullptr, OPA_LABELS[i], &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
                lv_obj_t *t = static_cast<lv_obj_t *>(lv_event_get_target(e));
                for (uint8_t idx = 0; idx < 3; ++idx) {
                    if (self->_btn_ovl_opa[idx] == t) {
                        self->_ctrl.setOverlayOpacity(idx);
                        UiSnapshot snap = {};
                        self->_ctrl.getSnapshot(snap);
                        self->updateSettingsUi(snap);
                        break;
                    }
                }
            },
            this);
    }

    makeSubLbl("EDGE LEVEL");
    lv_obj_t *eth_row = makeBtnRow(50, 10);
    static constexpr const char *ETH_LABELS[3] = {"Low", "Mid", "High"};
    for (uint8_t i = 0; i < 3; ++i) {
        _btn_ovl_eth[i] = orb_ui::makeCapsuleBtn(
            eth_row, 92, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            nullptr, ETH_LABELS[i], &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
                lv_obj_t *t = static_cast<lv_obj_t *>(lv_event_get_target(e));
                for (uint8_t idx = 0; idx < 3; ++idx) {
                    if (self->_btn_ovl_eth[idx] == t) {
                        self->_ctrl.setOverlayEdgeThresh(idx);
                        UiSnapshot snap = {};
                        self->_ctrl.getSnapshot(snap);
                        self->updateSettingsUi(snap);
                        break;
                    }
                }
            },
            this);
    }

    makeSubLbl("EDGE COLOR");
    lv_obj_t *ecol_row1 = makeBtnRow(50, 12);
    lv_obj_t *ecol_row2 = makeBtnRow(50, 12);
    static constexpr const char *ECOL_LABELS[4] = {"Yellow", "Red", "Cyan", "White"};
    for (uint8_t i = 0; i < 4; ++i) {
        lv_obj_t *parent_row = (i < 2) ? ecol_row1 : ecol_row2;
        _btn_ovl_ecol[i] = orb_ui::makeCapsuleBtn(
            parent_row, 142, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            nullptr, ECOL_LABELS[i], &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
                lv_obj_t *t = static_cast<lv_obj_t *>(lv_event_get_target(e));
                for (uint8_t idx = 0; idx < 4; ++idx) {
                    if (self->_btn_ovl_ecol[idx] == t) {
                        self->_ctrl.setOverlayEdgeColor(idx);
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
    lv_obj_set_size(info_card, 328, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(info_card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 14);
    _lbl_set_info = lv_label_create(info_card);
    lv_label_set_text(_lbl_set_info, "WB: --  Area: --\nRes: --  FPS: --");
    lv_obj_set_width(_lbl_set_info, 296);
    lv_obj_set_style_text_align(_lbl_set_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(_lbl_set_info, &lv_font_montserrat_20, 0);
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
    lv_label_set_text(hdr, "Camera Wi-Fi");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(hdr, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 38);

    _lbl_wifi_scan_status = lv_label_create(_v_wifi_list);
    lv_label_set_text(_lbl_wifi_scan_status, "Scanning...");
    lv_obj_set_style_text_font(_lbl_wifi_scan_status, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(_lbl_wifi_scan_status, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);
    lv_obj_align(_lbl_wifi_scan_status, LV_ALIGN_TOP_MID, 0, 68);

    _wifi_list_cont = lv_obj_create(_v_wifi_list);
    lv_obj_set_size(_wifi_list_cont, 336, 266);
    lv_obj_align(_wifi_list_cont, LV_ALIGN_CENTER, 0, 14);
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
    lv_label_set_text(_lbl_pass_ssid, "Password");
    lv_obj_set_style_text_font(_lbl_pass_ssid, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(_lbl_pass_ssid, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);
    lv_obj_align(_lbl_pass_ssid, LV_ALIGN_TOP_MID, 0, 34);

    _ta_pass = lv_textarea_create(_v_wifi_pass);
    lv_obj_set_size(_ta_pass, 292, 48);
    lv_obj_align(_ta_pass, LV_ALIGN_TOP_MID, 0, 64);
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
    lv_obj_set_style_pad_ver(_ta_pass, 9, 0);
    lv_obj_set_style_text_color(_ta_pass, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    lv_obj_set_style_text_font(_ta_pass, &lv_font_montserrat_20, 0);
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
    lv_obj_set_size(mode_row, 336, 44);
    lv_obj_align(mode_row, LV_ALIGN_TOP_MID, 0, 118);
    orb_ui::styleFlatContainer(mode_row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(mode_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(mode_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(mode_row, 8, 0);

    auto addModeBtn = [&](const char *lbl, lv_keyboard_mode_t mode) {
        lv_obj_t *b = orb_ui::makeCapsuleBtn(
            mode_row, 76, 42, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            nullptr, lbl, &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY, nullptr, nullptr);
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
        mode_row, 72, 42, orb_ui::COL_DANGER_BG, orb_ui::COL_DANGER_PRESSED,
        nullptr, "Clr", &lv_font_montserrat_20, orb_ui::COL_DANGER_TEXT,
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
    lv_obj_set_size(_kb_pass, 360, 198);
    lv_obj_align(_kb_pass, LV_ALIGN_TOP_MID, 0, 168);
    lv_keyboard_set_textarea(_kb_pass, _ta_pass);
    lv_obj_set_style_bg_color(_kb_pass, lv_color_hex(orb_ui::COL_BG), 0);
    lv_obj_set_style_border_width(_kb_pass, 0, 0);
    lv_obj_set_style_bg_color(_kb_pass, lv_color_hex(orb_ui::COL_SURFACE), LV_PART_ITEMS);
    lv_obj_set_style_text_color(_kb_pass, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), LV_PART_ITEMS);
    lv_obj_set_style_text_font(_kb_pass, &lv_font_montserrat_20, LV_PART_ITEMS);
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
    lv_label_set_text(hdr, "Camera IP");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(hdr, lv_color_hex(orb_ui::COL_TEXT_META), 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 34);

    _lbl_ip_val = lv_label_create(_v_ip_input);
    lv_label_set_text(_lbl_ip_val, "192.168.122.1");
    lv_obj_set_style_text_font(_lbl_ip_val, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(_lbl_ip_val, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    lv_obj_align(_lbl_ip_val, LV_ALIGN_TOP_MID, 0, 64);

    // 3x4 keypad grid (1..9, ., 0, BS)
    lv_obj_t *grid = lv_obj_create(_v_ip_input);
    lv_obj_set_size(grid, 276, 232);
    lv_obj_align(grid, LV_ALIGN_CENTER, 0, 24);
    orb_ui::styleFlatContainer(grid, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(grid, 10, 0);
    lv_obj_set_style_pad_column(grid, 12, 0);

    static constexpr const char *KEYS[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", ".", "0", "BS"};
    for (int i = 0; i < 12; ++i) {
        lv_obj_t *b = orb_ui::makeCapsuleBtn(
            grid, 80, 48, orb_ui::COL_SURFACE, orb_ui::COL_SURFACE_ALT,
            nullptr, KEYS[i], &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY, nullptr, nullptr);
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

void AlphaViewUi::showLiveToast(const char *msg)
{
    if (!_lbl_toast || !msg) return;
    lv_label_set_text(_lbl_toast, msg);
    lv_obj_clear_flag(_lbl_toast, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(_lbl_toast);
    if (_toast_timer) {
        lv_timer_delete(_toast_timer);
        _toast_timer = nullptr;
    }
    _toast_timer = lv_timer_create(&AlphaViewUi::onToastTimer, 2200, this);
    lv_timer_set_repeat_count(_toast_timer, 1);
}

void AlphaViewUi::onToastTimer(lv_timer_t *t)
{
    auto *self = static_cast<AlphaViewUi *>(lv_timer_get_user_data(t));
    self->_toast_timer = nullptr;
    if (self->_lbl_toast) {
        lv_obj_add_flag(self->_lbl_toast, LV_OBJ_FLAG_HIDDEN);
    }
}

void AlphaViewUi::updateDockButtons(void)
{
    styleTogglePill(_btn_dock_osd, _ctrl.prefs().osd_on);
    styleTogglePill(_btn_dock_ovl, _ctrl.isOverlayEnabled());
}

void AlphaViewUi::openGallery(ViewId return_view, GalleryMode mode)
{
    _gal_return_view = return_view;
    _gal_mode = mode;
    _gal_pressing = false;
    _ctrl.setGalleryActive(true);
    showView(ViewId::GALLERY);
    refreshGallery(false);
}

void AlphaViewUi::stepGallery(int delta)
{
    if (_gal_files.size() <= 1) return;
    if (delta > 0) {
        showGalleryIndex((_gal_index + 1) % _gal_files.size());
    } else {
        showGalleryIndex((_gal_index == 0) ? (_gal_files.size() - 1) : (_gal_index - 1));
    }
}

void AlphaViewUi::applyCurrentGalleryAsOverlay(void)
{
    if (_gal_files.empty() || _gal_index >= _gal_files.size() || !_gal_decoded_ok || !_gal_slot_ptr) {
        return;
    }
    const std::string chosen = _gal_files[_gal_index];
    if (_ctrl.selectReferenceRgb565(chosen, _gal_slot_ptr)) {
        UiSnapshot snap = {};
        _ctrl.getSnapshot(snap);
        showView(snap.phase == ConnPhase::STREAMING ? ViewId::LIVE : _gal_return_view);
    }
}

void AlphaViewUi::onGalleryTouch(lv_event_t *e)
{
    auto *self = static_cast<AlphaViewUi *>(lv_event_get_user_data(e));
    if (!self) return;
    const lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;

    if (code == LV_EVENT_PRESSED) {
        lv_indev_get_point(indev, &self->_gal_press_pt);
        self->_gal_pressing = true;
    } else if (code == LV_EVENT_RELEASED && self->_gal_pressing) {
        self->_gal_pressing = false;
        lv_point_t pt = {};
        lv_indev_get_point(indev, &pt);
        const int dx = pt.x - self->_gal_press_pt.x;
        const int dy = pt.y - self->_gal_press_pt.y;
        const int adx = (dx < 0) ? -dx : dx;
        const int ady = (dy < 0) ? -dy : dy;

        if (adx >= 45 && adx * 2 > ady * 3) {
            self->stepGallery(dx < 0 ? 1 : -1);
        } else if (adx < 24 && ady < 24) {
            if (self->_gal_mode == GalleryMode::PICK_REF) {
                self->applyCurrentGalleryAsOverlay();
            }
        }
    }
}

void AlphaViewUi::releaseGalleryPreviewBuf(void)
{
    _gal_slot_ptr = nullptr;
    _gal_dsc.data = nullptr;
}

void AlphaViewUi::refreshGallery(bool keep_index)
{
    _gal_files = AlphaViewGallery::listPhotos();
    if (!keep_index) {
        _gal_index = 0;
        // If a reference photo is currently active, jump directly to it
        const std::string &ref = _ctrl.referencePhotoName();
        if (!ref.empty()) {
            for (size_t i = 0; i < _gal_files.size(); ++i) {
                if (_gal_files[i] == ref) {
                    _gal_index = i;
                    break;
                }
            }
        }
    } else if (_gal_index >= _gal_files.size() && !_gal_files.empty()) {
        _gal_index = _gal_files.size() - 1;
    }
    showGalleryIndex(_gal_index);
    // In PICK_REF mode, if the initially selected file is corrupt, auto-advance to first valid photo
    if (_gal_mode == GalleryMode::PICK_REF && !_gal_decoded_ok && _gal_files.size() > 1) {
        const size_t start = _gal_index;
        for (size_t step = 1; step < _gal_files.size(); ++step) {
            showGalleryIndex((start + step) % _gal_files.size());
            if (_gal_decoded_ok) break;
        }
    }
}

void AlphaViewUi::showGalleryIndex(size_t idx)
{
    if (!_v_gallery) return;
    const bool has_photos = !_gal_files.empty();
    if (!has_photos) {
        _gal_decoded_ok = false;
        if (_gal_img) lv_image_set_src(_gal_img, nullptr);
        if (_lbl_gal_count) lv_label_set_text(_lbl_gal_count, "0 / 0");
        if (_lbl_gal_ref_badge) lv_obj_add_flag(_lbl_gal_ref_badge, LV_OBJ_FLAG_HIDDEN);
        if (_lbl_gal_empty) {
            lv_label_set_text(_lbl_gal_empty, "No captured photos\nPress PWR button to shoot");
            lv_obj_clear_flag(_lbl_gal_empty, LV_OBJ_FLAG_HIDDEN);
        }
        if (_lbl_gal_hint) lv_obj_add_flag(_lbl_gal_hint, LV_OBJ_FLAG_HIDDEN);
        if (_btn_gal_prev) lv_obj_add_flag(_btn_gal_prev, LV_OBJ_FLAG_HIDDEN);
        if (_btn_gal_next) lv_obj_add_flag(_btn_gal_next, LV_OBJ_FLAG_HIDDEN);
        if (_btn_gal_use) lv_obj_add_flag(_btn_gal_use, LV_OBJ_FLAG_HIDDEN);
        if (_btn_gal_del) lv_obj_add_flag(_btn_gal_del, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    _gal_index = (idx < _gal_files.size()) ? idx : 0;
    const std::string &name = _gal_files[_gal_index];

    bool decoded = false;
    _gal_slot_ptr = nullptr;
    uint8_t *jpg_buf = nullptr;
    size_t jlen = 0;
    if (AlphaViewGallery::readJpegAllocPsram(name, &jpg_buf, &jlen) && jpg_buf) {
        decoded = _ctrl.decodeGalleryPreviewIntoSlot(jpg_buf, jlen, &_gal_slot_ptr);
        heap_caps_free(jpg_buf);
    } else {
        ESP_LOGW(TAG, "Gallery read failed for %s (PSRAM free=%u B)",
                 name.c_str(),
                 static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
    }

    _gal_decoded_ok = decoded && (_gal_slot_ptr != nullptr);
    if (_gal_decoded_ok && _gal_img) {
        _gal_dsc.data = reinterpret_cast<const uint8_t *>(_gal_slot_ptr);
        lv_image_set_src(_gal_img, &_gal_dsc);
        lv_obj_invalidate(_gal_img);
        if (_lbl_gal_empty) lv_obj_add_flag(_lbl_gal_empty, LV_OBJ_FLAG_HIDDEN);
    } else {
        if (_gal_img) lv_image_set_src(_gal_img, nullptr);
        if (_lbl_gal_empty) {
            lv_label_set_text(_lbl_gal_empty,
                              _gal_mode == GalleryMode::PICK_REF
                                  ? "Invalid image\nSwipe to pick another"
                                  : "Corrupt image\nTap trash to delete");
            lv_obj_clear_flag(_lbl_gal_empty, LV_OBJ_FLAG_HIDDEN);
        }
    }

    char cnt_buf[32];
    if (_gal_mode == GalleryMode::PICK_REF) {
        std::snprintf(cnt_buf, sizeof(cnt_buf), "OVL %u / %u",
                      static_cast<unsigned>(_gal_index + 1),
                      static_cast<unsigned>(_gal_files.size()));
    } else {
        std::snprintf(cnt_buf, sizeof(cnt_buf), "%u / %u",
                      static_cast<unsigned>(_gal_index + 1),
                      static_cast<unsigned>(_gal_files.size()));
    }
    if (_lbl_gal_count) lv_label_set_text(_lbl_gal_count, cnt_buf);

    const bool is_ref = (_ctrl.hasReferencePhoto() && _ctrl.referencePhotoName() == name);
    if (_lbl_gal_ref_badge) {
        if (is_ref) lv_obj_clear_flag(_lbl_gal_ref_badge, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(_lbl_gal_ref_badge, LV_OBJ_FLAG_HIDDEN);
    }
    if (_lbl_gal_hint) {
        if (decoded && _gal_mode == GalleryMode::PICK_REF) {
            lv_label_set_text(_lbl_gal_hint, "Tap or Use");
            lv_obj_clear_flag(_lbl_gal_hint, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(_lbl_gal_hint, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (_btn_gal_use) {
        if (decoded && _gal_mode == GalleryMode::PICK_REF) lv_obj_clear_flag(_btn_gal_use, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(_btn_gal_use, LV_OBJ_FLAG_HIDDEN);
    }
    if (_btn_gal_del) {
        if (_gal_mode == GalleryMode::BROWSE) lv_obj_clear_flag(_btn_gal_del, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(_btn_gal_del, LV_OBJ_FLAG_HIDDEN);
    }
    const bool multi = (_gal_files.size() > 1);
    if (_btn_gal_prev) {
        if (multi) lv_obj_clear_flag(_btn_gal_prev, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(_btn_gal_prev, LV_OBJ_FLAG_HIDDEN);
    }
    if (_btn_gal_next) {
        if (multi) lv_obj_clear_flag(_btn_gal_next, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(_btn_gal_next, LV_OBJ_FLAG_HIDDEN);
    }
}

void AlphaViewUi::showGalleryDeleteModal(bool show)
{
    if (!_gal_del_modal) return;
    if (show) {
        lv_obj_clear_flag(_gal_del_modal, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(_gal_del_modal);
    } else {
        lv_obj_add_flag(_gal_del_modal, LV_OBJ_FLAG_HIDDEN);
    }
}

void AlphaViewUi::confirmGalleryDelete(void)
{
    showGalleryDeleteModal(false);
    if (_gal_files.empty() || _gal_index >= _gal_files.size()) return;
    const std::string target = _gal_files[_gal_index];
    if (_ctrl.hasReferencePhoto() && _ctrl.referencePhotoName() == target) {
        _ctrl.clearReferencePhoto();
    }
    AlphaViewGallery::deletePhoto(target);
    refreshGallery(true);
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
    for (uint8_t i = 0; i < 2; ++i) {
        styleTogglePill(_btn_qual[i], _ctrl.prefs().lv_quality == i);
    }
    for (uint8_t i = 0; i < 2; ++i) {
        styleTogglePill(_btn_ovl_mode[i], _ctrl.prefs().ovl_mode == i);
    }
    for (uint8_t i = 0; i < 3; ++i) {
        styleTogglePill(_btn_ovl_opa[i], _ctrl.prefs().ovl_opacity == i);
    }
    for (uint8_t i = 0; i < 3; ++i) {
        styleTogglePill(_btn_ovl_eth[i], _ctrl.prefs().ovl_edge_th == i);
    }
    for (uint8_t i = 0; i < 4; ++i) {
        styleTogglePill(_btn_ovl_ecol[i], _ctrl.prefs().ovl_edge_col == i);
    }
    if (_btn_set_clear_ref) {
        if (_ctrl.hasReferencePhoto()) lv_obj_clear_state(_btn_set_clear_ref, LV_STATE_DISABLED);
        else lv_obj_add_state(_btn_set_clear_ref, LV_STATE_DISABLED);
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

    // Top row 1: Camera battery + Remaining shots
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

    // Top row 2: Camera icon + Exposure mode + AF mode + Focus area
    const char *em = formatExpMode(snap.osd);
    if (_mode_grp) {
        if (em[0] != '\0') {
            lv_obj_clear_flag(_mode_grp, LV_OBJ_FLAG_HIDDEN);
            _ol_mode.setText(em);
        } else {
            lv_obj_add_flag(_mode_grp, LV_OBJ_FLAG_HIDDEN);
        }
    }
    const char *fm = formatFocusMode(snap.osd);
    _ol_af_mode.setText(fm);
    _ol_af_mode.setColor((std::strcmp(fm, "MF") == 0) ? 0xFACC15 : 0xFFFFFF);
    _ol_area.setText(formatFocusAreaShort(snap.osd));

    // Bottom row 1: Shutter speed + F-stop + EV (±0.0) + ISO
    char ss[16], ap[16], ev[12], iso[20];
    formatShutter(snap.osd, ss, sizeof(ss));
    formatAperture(snap.osd, ap, sizeof(ap));
    formatEv(snap.osd, ev, sizeof(ev));
    formatIso(snap.osd, iso, sizeof(iso));
    _ol_ss.setText(ss);
    _ol_ap.setText(ap);
    const bool ev_zero = (!snap.osd.has_ev || snap.osd.ev_x1000 == 0);
    if (_ol_ev_pm.lbl) {
        if (ev_zero) lv_obj_clear_flag(_ol_ev_pm.lbl, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(_ol_ev_pm.lbl, LV_OBJ_FLAG_HIDDEN);
    }
    _ol_ev.setText(ev);
    _ol_ev.setColor(ev_zero ? 0xFFFFFF : 0xFACC15);
    _ol_iso.setText(iso);

    // Bottom row 2: White balance + DRO
    _ol_wb.setText(formatWbShort(snap.osd));
    char dro[20];
    formatDroShort(snap.osd, dro, sizeof(dro));
    _ol_dro.setText(dro);
}

void AlphaViewUi::updateReticles(const UiSnapshot &snap)
{
    const bool show = _ctrl.prefs().osd_on && _ctrl.prefs().frames_on && !snap.postview_active;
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
        std::snprintf(label, sizeof(label), "%s", ap.ssid);
        lv_obj_t *btn_lbl = nullptr;
        lv_obj_t *btn = orb_ui::makeCapsuleBtn(
            _wifi_list_cont, 320, 52, orb_ui::COL_SURFACE, orb_ui::COL_SURFACE_ALT,
            ap.open ? ORB_ICON_WIFI : ORB_ICON_LOCK, label,
            &lv_font_montserrat_20, orb_ui::COL_TEXT_PRIMARY, nullptr, nullptr, &btn_lbl);
        if (btn_lbl) {
            lv_obj_set_width(btn_lbl, 240);
            lv_label_set_long_mode(btn_lbl, LV_LABEL_LONG_DOT);
        }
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
    showView(ViewId::WIFI_PASS);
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
}

void AlphaViewUi::openIpInput(void)
{
    std::snprintf(_ip_edit_buf, sizeof(_ip_edit_buf), "%s", _ctrl.prefs().cam_ip);
    showView(ViewId::IP_INPUT);
    if (_lbl_ip_val) {
        lv_label_set_text(_lbl_ip_val, _ip_edit_buf[0] ? _ip_edit_buf : "Auto (SSDP)");
    }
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
