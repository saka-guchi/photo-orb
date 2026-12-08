#include "esp_brookesia_app_settings.hpp"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_idf_version.h"
#include "esp_lib_utils.h"
#include "orb_sys.hpp"
#include "orb_ui_theme.hpp"

LV_IMG_DECLARE(icon_settings_112_112);

namespace esp_brookesia::apps {

namespace {

constexpr const char *APP_NAME = "Setting";
constexpr uint16_t kSleepOpts[4] = {0, 60, 180, 600};
constexpr const char *kSleepLabels[4] = {"Off", "1m", "3m", "10m"};

const char *formatSleepShort(uint16_t sec)
{
    switch (sec) {
    case 60: return "1m";
    case 180: return "3m";
    case 600: return "10m";
    default: return "Off";
    }
}

systems::base::App::Config makeCoreConfig(void)
{
    return systems::base::App::Config::SIMPLE_CONSTRUCTOR(APP_NAME, &icon_settings_112_112, true);
}

systems::phone::App::Config makePhoneConfig(void)
{
    systems::phone::App::Config cfg = systems::phone::App::Config::SIMPLE_CONSTRUCTOR(nullptr, true, false);
    cfg.app_launcher_page_index = 0;
    cfg.status_bar_visual_mode = systems::phone::StatusBar::VisualMode::SHOW_FIXED;
    cfg.navigation_bar_visual_mode = systems::phone::NavigationBar::VisualMode::HIDE;
    cfg.flags.enable_navigation_gesture = 0;
    return cfg;
}

lv_obj_t *createViewRoot(lv_obj_t *scr, lv_coord_t w, lv_coord_t h)
{
    lv_obj_t *v = lv_obj_create(scr);
    lv_obj_set_size(v, w, h);
    lv_obj_set_pos(v, 0, 0);
    orb_ui::styleFlatContainer(v, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_add_flag(v, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(v, LV_OBJ_FLAG_HIDDEN);
    return v;
}

lv_obj_t *createGridTile(lv_obj_t *parent, const char *icon_utf8, const char *meta_txt,
                         lv_event_cb_t cb, void *user_data,
                         lv_obj_t **out_val, lv_obj_t **out_meta = nullptr)
{
    lv_obj_t *tile = lv_button_create(parent);
    lv_obj_set_size(tile, 145, 104);
    lv_obj_set_style_bg_color(tile, lv_color_hex(orb_ui::COL_SURFACE), 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(tile, lv_color_hex(orb_ui::COL_SURFACE_ALT), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_radius(tile, 22, 0);
    lv_obj_set_style_border_width(tile, 0, 0);
    lv_obj_set_style_shadow_width(tile, 0, 0);
    lv_obj_set_style_outline_width(tile, 0, 0);
    lv_obj_set_style_pad_all(tile, 14, 0);
    lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_clear_flag(tile, LV_OBJ_FLAG_SCROLLABLE);
    if (cb) {
        lv_obj_add_event_cb(tile, cb, LV_EVENT_CLICKED, user_data);
    }

    lv_obj_t *ic = lv_label_create(tile);
    lv_label_set_text(ic, icon_utf8);
    lv_obj_set_style_text_font(ic, &orb_font_icons_22, 0);
    lv_obj_set_style_text_color(ic, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    lv_obj_t *bot = lv_obj_create(tile);
    lv_obj_set_size(bot, LV_PCT(100), LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(bot, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_row(bot, 2, 0);
    lv_obj_set_flex_flow(bot, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(bot, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *val = lv_label_create(bot);
    lv_label_set_text(val, "--");
    lv_obj_set_width(val, LV_PCT(100));
    lv_label_set_long_mode(val, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(val, &orb_font_jp_16, 0);
    lv_obj_set_style_text_color(val, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    if (out_val) *out_val = val;

    lv_obj_t *meta = lv_label_create(bot);
    lv_label_set_text(meta, meta_txt);
    lv_obj_set_width(meta, LV_PCT(100));
    lv_label_set_long_mode(meta, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(meta, &orb_font_jp_12, 0);
    lv_obj_set_style_text_color(meta, lv_color_hex(orb_ui::COL_TEXT_META), 0);
    if (out_meta) *out_meta = meta;

    return tile;
}

void addModalConfirmRow(lv_obj_t *parent, lv_event_cb_t on_cancel, lv_event_cb_t on_apply, void *user_data)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(row, LV_ALIGN_BOTTOM_MID, 0, -24);
    orb_ui::styleFlatContainer(row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(row, 24, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    orb_ui::makeCircleIconBtn(
        row, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_X, orb_ui::COL_TEXT_PRIMARY, on_cancel, user_data);

    orb_ui::makeCircleIconBtn(
        row, 48, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_CHECK, orb_ui::COL_TEXT_PRIMARY, on_apply, user_data);
}

lv_obj_t *createDetailCard(lv_obj_t *parent, const char *icon_utf8, const char *title_txt)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_set_size(card, 304, LV_SIZE_CONTENT);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, -28);
    orb_ui::styleFlatContainer(card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 18);
    lv_obj_set_style_pad_row(card, 8, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *hdr = lv_obj_create(card);
    lv_obj_set_size(hdr, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(hdr, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(hdr, 8, 0);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ic = lv_label_create(hdr);
    lv_label_set_text(ic, icon_utf8);
    lv_obj_set_style_text_font(ic, &orb_font_icons_16, 0);
    lv_obj_set_style_text_color(ic, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    lv_obj_t *lbl = lv_label_create(hdr);
    lv_label_set_text(lbl, title_txt);
    lv_obj_set_style_text_font(lbl, &orb_font_jp_12, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    return card;
}

} // namespace

SettingsApp *SettingsApp::_instance = nullptr;

SettingsApp *SettingsApp::requestInstance(void)
{
    if (_instance == nullptr) {
        _instance = new SettingsApp();
    }
    return _instance;
}

SettingsApp::SettingsApp(void)
    : systems::phone::App(makeCoreConfig(), makePhoneConfig())
{
}

SettingsApp::~SettingsApp() = default;

bool SettingsApp::run(void)
{
    lv_obj_t *scr = lv_screen_active();
    orb_ui::styleFlatContainer(scr, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);

    const lv_area_t &va = getVisualArea();
    const lv_coord_t va_w = va.x2 - va.x1 + 1;
    const lv_coord_t va_h = va.y2 - va.y1 + 1;

    // =========================================================================
    // 1. VIEW_LIST (304px 2-column grid + bottom gradient scrim + 46x46 Back)
    // =========================================================================
    _view_list = createViewRoot(scr, va_w, va_h);

    lv_obj_t *panel = lv_obj_create(_view_list);
    lv_obj_set_size(panel, 304, va_h);
    lv_obj_align(panel, LV_ALIGN_TOP_MID, 0, 0);
    orb_ui::styleFlatContainer(panel, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(panel, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(panel, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_top(panel, 8, 0);
    lv_obj_set_style_pad_bottom(panel, 86, 0);
    lv_obj_set_style_pad_column(panel, 14, 0);
    lv_obj_set_style_pad_row(panel, 14, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    createGridTile(
        panel, ORB_ICON_SUN, "Brightness",
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (self) self->openBrightnessModal();
        }, this, &_tile_bright_val, &_tile_bright_meta);

    createGridTile(
        panel, ORB_ICON_CLOCK, "Clock",
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (self) self->openClockModal();
        }, this, &_tile_clock_val, &_tile_clock_meta);

    createGridTile(
        panel, ORB_ICON_GLOBE, "Language",
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (self) self->openLanguageModal();
        }, this, &_tile_lang_val, &_tile_lang_meta);

    createGridTile(
        panel, ORB_ICON_MOON, "Sleep",
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (self) self->openSleepModal();
        }, this, &_tile_sleep_val, &_tile_sleep_meta);

    createGridTile(
        panel, ORB_ICON_BATTERY, "Battery",
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (self) self->showView(ViewId::MODAL_BATTERY);
        }, this, &_tile_batt_val, &_tile_batt_meta);

    createGridTile(
        panel, ORB_ICON_WIFI, "Wi-Fi",
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (self) self->openWifiModal();
        }, this, &_tile_wifi_val, &_tile_wifi_meta);

    createGridTile(
        panel, ORB_ICON_HARD_DRIVE, "Storage",
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (self) self->showView(ViewId::MODAL_STORAGE);
        }, this, &_tile_storage_val, &_tile_storage_meta);

    // Fixed bottom gradient scrim + 46x46 arrow-left
    static lv_grad_dsc_t s_list_scrim_grad;
    orb_ui::initBottomScrimGrad(s_list_scrim_grad, LV_OPA_COVER);
    lv_obj_t *list_scrim = lv_obj_create(_view_list);
    lv_obj_set_size(list_scrim, va_w, 82);
    lv_obj_align(list_scrim, LV_ALIGN_BOTTOM_MID, 0, 0);
    orb_ui::styleFlatContainer(list_scrim, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_set_style_bg_grad(list_scrim, &s_list_scrim_grad, 0);
    lv_obj_clear_flag(list_scrim, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *btn_list_back = orb_ui::makeCircleIconBtn(
        _view_list, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_ARROW_LEFT, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (self) self->notifyCoreClosed();
        }, this);
    lv_obj_align(btn_list_back, LV_ALIGN_BOTTOM_MID, 0, -16);

    // =========================================================================
    // 2. VIEW_MODAL_BRIGHTNESS (draft + live preview + x/check 48x48)
    // =========================================================================
    _view_modal_bright = createViewRoot(scr, va_w, va_h);

    lv_obj_t *br_col = lv_obj_create(_view_modal_bright);
    lv_obj_set_size(br_col, 296, LV_SIZE_CONTENT);
    lv_obj_align(br_col, LV_ALIGN_CENTER, 0, -34);
    orb_ui::styleFlatContainer(br_col, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_row(br_col, 16, 0);
    lv_obj_set_flex_flow(br_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(br_col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *br_title = lv_label_create(br_col);
    lv_label_set_text(br_title, "Brightness");
    lv_obj_set_style_text_font(br_title, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(br_title, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    _lbl_modal_bright = lv_label_create(br_col);
    lv_label_set_text(_lbl_modal_bright, "100%");
    lv_obj_set_style_text_font(_lbl_modal_bright, &orb_font_hero_68, 0);
    lv_obj_set_style_text_color(_lbl_modal_bright, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

    _slider_bright = lv_slider_create(br_col);
    lv_obj_set_size(_slider_bright, 276, 14);
    lv_slider_set_range(_slider_bright, 10, 100);
    lv_obj_set_style_bg_color(_slider_bright, lv_color_hex(orb_ui::COL_SURFACE_ALT), LV_PART_MAIN);
    lv_obj_set_style_bg_color(_slider_bright, lv_color_hex(orb_ui::COL_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(_slider_bright, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), LV_PART_KNOB);
    lv_obj_set_style_pad_all(_slider_bright, 6, LV_PART_KNOB);
    lv_obj_add_event_cb(_slider_bright, [](lv_event_t *e) {
        auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
        lv_obj_t *sl = static_cast<lv_obj_t *>(lv_event_get_target(e));
        if (!self) return;
        int val = (lv_slider_get_value(sl) + 5) / 10 * 10;
        if (val < 10) val = 10;
        if (val > 100) val = 100;
        self->_draft_bright = val;
        orb_sys::previewBrightness(val);
        if (self->_lbl_modal_bright) {
            lv_label_set_text_fmt(self->_lbl_modal_bright, "%d%%", val);
        }
    }, LV_EVENT_VALUE_CHANGED, this);

    addModalConfirmRow(
        _view_modal_bright,
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            orb_sys::clearBrightnessPreview();
            if (self) self->showView(ViewId::LIST);
        },
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (!self) return;
            orb_sys::setBrightness(self->_draft_bright);
            self->updateDynamicLabels();
            self->showView(ViewId::LIST);
        }, this);

    // =========================================================================
    // 3. VIEW_MODAL_CLOCK (draft time + 24h toggle + x/check 48x48)
    // =========================================================================
    _view_modal_clock = createViewRoot(scr, va_w, va_h);

    lv_obj_t *clk_col = lv_obj_create(_view_modal_clock);
    lv_obj_set_size(clk_col, 304, LV_SIZE_CONTENT);
    lv_obj_align(clk_col, LV_ALIGN_CENTER, 0, -34);
    orb_ui::styleFlatContainer(clk_col, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_row(clk_col, 12, 0);
    lv_obj_set_flex_flow(clk_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(clk_col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *clk_val_row = lv_obj_create(clk_col);
    lv_obj_set_size(clk_val_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(clk_val_row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(clk_val_row, 8, 0);
    lv_obj_set_flex_flow(clk_val_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(clk_val_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);

    _lbl_modal_clock = lv_label_create(clk_val_row);
    lv_label_set_text(_lbl_modal_clock, "12:00");
    lv_obj_set_style_text_font(_lbl_modal_clock, &orb_font_hero_68, 0);
    lv_obj_set_style_text_color(_lbl_modal_clock, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

    _lbl_modal_clock_ampm = lv_label_create(clk_val_row);
    lv_label_set_text(_lbl_modal_clock_ampm, "AM");
    lv_obj_set_style_text_font(_lbl_modal_clock_ampm, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(_lbl_modal_clock_ampm, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);
    lv_obj_set_style_pad_bottom(_lbl_modal_clock_ampm, 8, 0);

    _btn_modal_24h = orb_ui::makeCapsuleBtn(
        clk_col, 148, 44, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_CLOCK, "24-Hour", &lv_font_montserrat_12, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (!self) return;
            self->_draft_clock_24h = !self->_draft_clock_24h;
            self->updateClockModalLabels();
        }, this);

    lv_obj_t *clk_adj_row = lv_obj_create(clk_col);
    lv_obj_set_size(clk_adj_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(clk_adj_row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(clk_adj_row, 12, 0);
    lv_obj_set_flex_flow(clk_adj_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(clk_adj_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    struct ClkStep { const char *label; int32_t delta_sec; };
    static const ClkStep kSteps[4] = {
        {"-1h", -3600}, {"+1h", 3600}, {"-1m", -60}, {"+1m", 60},
    };
    for (int i = 0; i < 4; ++i) {
        lv_obj_t *b = orb_ui::makeCapsuleBtn(
            clk_adj_row, 66, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            nullptr, kSteps[i].label, &lv_font_montserrat_12, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
                lv_obj_t *btn = static_cast<lv_obj_t *>(lv_event_get_target(e));
                auto *step = static_cast<const ClkStep *>(lv_obj_get_user_data(btn));
                if (self && step) {
                    self->_draft_clock_delta_sec += step->delta_sec;
                    self->updateClockModalLabels();
                }
            }, this);
        lv_obj_set_style_pad_hor(b, 8, 0);
        lv_obj_set_user_data(b, const_cast<ClkStep *>(&kSteps[i]));
    }

    addModalConfirmRow(
        _view_modal_clock,
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (self) self->showView(ViewId::LIST);
        },
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (!self) return;
            orb_sys::setClock24h(self->_draft_clock_24h);
            if (self->_draft_clock_delta_sec != 0) {
                self->adjustSystemClock(self->_draft_clock_delta_sec);
            }
            self->updateDynamicLabels();
            self->showView(ViewId::LIST);
        }, this);

    // =========================================================================
    // 4. VIEW_MODAL_SLEEP (draft sleep + 2x2 pills + x/check 48x48)
    // =========================================================================
    _view_modal_sleep = createViewRoot(scr, va_w, va_h);

    lv_obj_t *sl_col = lv_obj_create(_view_modal_sleep);
    lv_obj_set_size(sl_col, 290, LV_SIZE_CONTENT);
    lv_obj_align(sl_col, LV_ALIGN_CENTER, 0, -34);
    orb_ui::styleFlatContainer(sl_col, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_row(sl_col, 16, 0);
    lv_obj_set_flex_flow(sl_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(sl_col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *sl_title = lv_label_create(sl_col);
    lv_label_set_text(sl_title, "Screen Sleep");
    lv_obj_set_style_text_font(sl_title, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(sl_title, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

    lv_obj_t *sl_grid = lv_obj_create(sl_col);
    lv_obj_set_size(sl_grid, 286, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(sl_grid, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(sl_grid, 14, 0);
    lv_obj_set_style_pad_row(sl_grid, 14, 0);
    lv_obj_set_flex_flow(sl_grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(sl_grid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    for (int i = 0; i < 4; ++i) {
        _btn_sleep_opts[i] = orb_ui::makeCapsuleBtn(
            sl_grid, 136, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            nullptr, kSleepLabels[i], &lv_font_montserrat_18, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
                lv_obj_t *btn = static_cast<lv_obj_t *>(lv_event_get_target(e));
                if (!self) return;
                const int idx = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(btn)));
                if (idx >= 0 && idx < 4) {
                    self->_draft_sleep_sec = kSleepOpts[idx];
                    self->updateSleepModalButtons();
                }
            }, this);
        lv_obj_set_user_data(_btn_sleep_opts[i], reinterpret_cast<void *>(static_cast<intptr_t>(i)));
    }

    addModalConfirmRow(
        _view_modal_sleep,
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (self) self->showView(ViewId::LIST);
        },
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (!self) return;
            orb_sys::setScreenSleepSec(self->_draft_sleep_sec);
            self->updateDynamicLabels();
            self->showView(ViewId::LIST);
        }, this);

    // =========================================================================
    // 5. Read-Only Detail Modals (Battery / Wi-Fi / Storage & About)
    // =========================================================================
    auto addDetailBackBtn = [&](lv_obj_t *parent) {
        lv_obj_t *b = orb_ui::makeCircleIconBtn(
            parent, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            ORB_ICON_ARROW_LEFT, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
                if (self) self->showView(ViewId::LIST);
            }, this);
        lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, -24);
    };

    // 5.1 Battery Detail
    _view_modal_batt = createViewRoot(scr, va_w, va_h);
    lv_obj_t *batt_card = createDetailCard(_view_modal_batt, ORB_ICON_BATTERY, "BATTERY (AXP2101)");
    _lbl_modal_batt_hero = lv_label_create(batt_card);
    lv_label_set_text(_lbl_modal_batt_hero, "--%");
    lv_obj_set_style_text_font(_lbl_modal_batt_hero, &orb_font_hero_68, 0);
    lv_obj_set_style_text_color(_lbl_modal_batt_hero, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    _lbl_modal_batt_spec = lv_label_create(batt_card);
    lv_obj_set_width(_lbl_modal_batt_spec, 268);
    lv_obj_set_style_text_align(_lbl_modal_batt_spec, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(_lbl_modal_batt_spec, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(_lbl_modal_batt_spec, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(_lbl_modal_batt_spec, lv_color_hex(orb_ui::COL_TEXT_SPEC), 0);
    addDetailBackBtn(_view_modal_batt);

    // 5.2 Wi-Fi STA Scan & Connect Modal
    _view_modal_wifi = createViewRoot(scr, va_w, va_h);

    lv_obj_t *wifi_scroll = lv_obj_create(_view_modal_wifi);
    lv_obj_set_size(wifi_scroll, 304, va_h);
    lv_obj_align(wifi_scroll, LV_ALIGN_TOP_MID, 0, 0);
    orb_ui::styleFlatContainer(wifi_scroll, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_add_flag(wifi_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(wifi_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(wifi_scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_top(wifi_scroll, 8, 0);
    lv_obj_set_style_pad_bottom(wifi_scroll, 86, 0);
    lv_obj_set_style_pad_row(wifi_scroll, 14, 0);
    lv_obj_set_flex_flow(wifi_scroll, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(wifi_scroll, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    // Status card
    lv_obj_t *wifi_card = lv_obj_create(wifi_scroll);
    lv_obj_set_size(wifi_card, 304, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(wifi_card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 14);
    lv_obj_set_style_pad_row(wifi_card, 6, 0);
    lv_obj_set_flex_flow(wifi_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(wifi_card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *wifi_hdr = lv_obj_create(wifi_card);
    lv_obj_set_size(wifi_hdr, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(wifi_hdr, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(wifi_hdr, 8, 0);
    lv_obj_set_flex_flow(wifi_hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(wifi_hdr, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ic_wf = lv_label_create(wifi_hdr);
    lv_label_set_text(ic_wf, ORB_ICON_WIFI);
    lv_obj_set_style_text_font(ic_wf, &orb_font_icons_16, 0);
    lv_obj_set_style_text_color(ic_wf, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    lv_obj_t *lbl_wf = lv_label_create(wifi_hdr);
    lv_label_set_text(lbl_wf, "WI-FI (2.4GHz)");
    lv_obj_set_style_text_font(lbl_wf, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(lbl_wf, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    _lbl_modal_wifi_title = lv_label_create(wifi_card);
    lv_obj_set_width(_lbl_modal_wifi_title, 272);
    lv_obj_set_style_text_align(_lbl_modal_wifi_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(_lbl_modal_wifi_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(_lbl_modal_wifi_title, &orb_font_jp_16, 0);
    lv_obj_set_style_text_color(_lbl_modal_wifi_title, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

    _lbl_modal_wifi_sub = lv_label_create(wifi_card);
    lv_obj_set_width(_lbl_modal_wifi_sub, 272);
    lv_obj_set_style_text_align(_lbl_modal_wifi_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(_lbl_modal_wifi_sub, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(_lbl_modal_wifi_sub, &orb_font_jp_12, 0);
    lv_obj_set_style_text_color(_lbl_modal_wifi_sub, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    // Action buttons row (Scan + Forget/Disconnect)
    lv_obj_t *wifi_act_row = lv_obj_create(wifi_scroll);
    lv_obj_set_size(wifi_act_row, 304, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(wifi_act_row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(wifi_act_row, 14, 0);
    lv_obj_set_flex_flow(wifi_act_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(wifi_act_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    _btn_wifi_scan = orb_ui::makeCapsuleBtn(
        wifi_act_row, 145, 46, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        ORB_ICON_REFRESH, "Scan", &orb_font_jp_16, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (self) self->startWifiScan();
        }, this, &_lbl_wifi_scan);

    _btn_wifi_forget = orb_ui::makeCapsuleBtn(
        wifi_act_row, 145, 46, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
        ORB_ICON_TRASH_2, "Forget", &orb_font_jp_12, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (!self || self->_wifi_busy) return;
            orb_sys::wifiStaDisconnect();
            orb_sys::wifiStaClearCredentials();
            self->_wifi_op_msg = orb_sys::tr("設定を消去しました", "Wi-Fi cleared");
            self->updateWifiModalUi();
            self->updateDynamicLabels();
        }, this, &_lbl_wifi_forget);

    // Discovered SSIDs list container
    _wifi_list_box = lv_obj_create(wifi_scroll);
    lv_obj_set_size(_wifi_list_box, 304, LV_SIZE_CONTENT);
    orb_ui::styleFlatContainer(_wifi_list_box, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_row(_wifi_list_box, 12, 0);
    lv_obj_set_flex_flow(_wifi_list_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_wifi_list_box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    // Bottom scrim + circular back button
    static lv_grad_dsc_t s_wifi_scrim_grad;
    orb_ui::initBottomScrimGrad(s_wifi_scrim_grad, LV_OPA_COVER);
    lv_obj_t *wifi_scrim = lv_obj_create(_view_modal_wifi);
    lv_obj_set_size(wifi_scrim, va_w, 82);
    lv_obj_align(wifi_scrim, LV_ALIGN_BOTTOM_MID, 0, 0);
    orb_ui::styleFlatContainer(wifi_scrim, orb_ui::COL_BG, LV_OPA_COVER, 0, 0);
    lv_obj_set_style_bg_grad(wifi_scrim, &s_wifi_scrim_grad, 0);
    lv_obj_clear_flag(wifi_scrim, LV_OBJ_FLAG_CLICKABLE);
    addDetailBackBtn(_view_modal_wifi);

    // 5.2b Wi-Fi Password Entry Modal (borderless textarea + mode toggle + dark keyboard + x/check)
    _view_modal_wifi_pass = createViewRoot(scr, va_w, va_h);

    _lbl_wifi_pass_ssid = lv_label_create(_view_modal_wifi_pass);
    lv_obj_set_width(_lbl_wifi_pass_ssid, 280);
    lv_obj_align(_lbl_wifi_pass_ssid, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_text_align(_lbl_wifi_pass_ssid, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(_lbl_wifi_pass_ssid, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(_lbl_wifi_pass_ssid, &orb_font_jp_12, 0);
    lv_obj_set_style_text_color(_lbl_wifi_pass_ssid, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    // Input row: password textarea + large "123 / abc / ABC" mode switch button (h=46)
    lv_obj_t *pw_row = lv_obj_create(_view_modal_wifi_pass);
    lv_obj_set_size(pw_row, 312, 46);
    lv_obj_align(pw_row, LV_ALIGN_TOP_MID, 0, 20);
    orb_ui::styleFlatContainer(pw_row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(pw_row, 10, 0);
    lv_obj_set_flex_flow(pw_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pw_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    _ta_wifi_pass = lv_textarea_create(pw_row);
    lv_obj_set_size(_ta_wifi_pass, 232, 46);
    lv_textarea_set_one_line(_ta_wifi_pass, true);
    lv_textarea_set_max_length(_ta_wifi_pass, 63);
    lv_textarea_set_placeholder_text(_ta_wifi_pass, "Password");
    lv_obj_set_style_bg_color(_ta_wifi_pass, lv_color_hex(orb_ui::COL_SURFACE), 0);
    lv_obj_set_style_bg_opa(_ta_wifi_pass, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(_ta_wifi_pass, 0, 0);
    lv_obj_set_style_shadow_width(_ta_wifi_pass, 0, 0);
    lv_obj_set_style_outline_width(_ta_wifi_pass, 0, 0);
    lv_obj_set_style_radius(_ta_wifi_pass, 16, 0);
    lv_obj_set_style_text_color(_ta_wifi_pass, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);
    lv_obj_set_style_text_font(_ta_wifi_pass, &lv_font_montserrat_16, 0);
    lv_obj_set_style_pad_hor(_ta_wifi_pass, 12, 0);
    lv_obj_set_style_pad_ver(_ta_wifi_pass, 11, 0);

    orb_ui::makeCapsuleBtn(
        pw_row, 70, 46, orb_ui::COL_ACCENT, orb_ui::COL_ACCENT_PRESSED,
        nullptr, "123", &lv_font_montserrat_16, orb_ui::COL_TEXT_PRIMARY,
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (!self || !self->_kb_wifi_pass) return;
            lv_keyboard_mode_t m = lv_keyboard_get_mode(self->_kb_wifi_pass);
            if (m == LV_KEYBOARD_MODE_TEXT_LOWER) {
                lv_keyboard_set_mode(self->_kb_wifi_pass, LV_KEYBOARD_MODE_SPECIAL);
                if (self->_lbl_kb_mode) lv_label_set_text(self->_lbl_kb_mode, "ABC");
            } else if (m == LV_KEYBOARD_MODE_SPECIAL) {
                lv_keyboard_set_mode(self->_kb_wifi_pass, LV_KEYBOARD_MODE_TEXT_UPPER);
                if (self->_lbl_kb_mode) lv_label_set_text(self->_lbl_kb_mode, "abc");
            } else {
                lv_keyboard_set_mode(self->_kb_wifi_pass, LV_KEYBOARD_MODE_TEXT_LOWER);
                if (self->_lbl_kb_mode) lv_label_set_text(self->_lbl_kb_mode, "123");
            }
        }, this, &_lbl_kb_mode);

    _kb_wifi_pass = lv_keyboard_create(_view_modal_wifi_pass);
    lv_obj_set_size(_kb_wifi_pass, 360, 200);
    lv_obj_align(_kb_wifi_pass, LV_ALIGN_TOP_MID, 0, 74);
    lv_keyboard_set_textarea(_kb_wifi_pass, _ta_wifi_pass);
    lv_obj_set_style_bg_color(_kb_wifi_pass, lv_color_hex(orb_ui::COL_BG), 0);
    lv_obj_set_style_bg_opa(_kb_wifi_pass, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(_kb_wifi_pass, 0, 0);
    lv_obj_set_style_shadow_width(_kb_wifi_pass, 0, 0);
    lv_obj_set_style_pad_all(_kb_wifi_pass, 2, 0);
    lv_obj_set_style_pad_gap(_kb_wifi_pass, 4, 0);
    lv_obj_set_style_bg_color(_kb_wifi_pass, lv_color_hex(orb_ui::COL_SURFACE_ALT), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(_kb_wifi_pass, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_text_color(_kb_wifi_pass, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), LV_PART_ITEMS);
    lv_obj_set_style_text_opa(_kb_wifi_pass, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_text_font(_kb_wifi_pass, &lv_font_montserrat_16, LV_PART_ITEMS);
    // LVGL 9 marks control keys (1#, ABC, Backspace, symbols) with LV_STATE_CHECKED:
    // keep them high-contrast and Sky Blue so they never look grayed out or disabled.
    const lv_style_selector_t kb_checked_sel =
        static_cast<lv_style_selector_t>(LV_PART_ITEMS) | static_cast<lv_style_selector_t>(LV_STATE_CHECKED);
    const lv_style_selector_t kb_pressed_sel =
        static_cast<lv_style_selector_t>(LV_PART_ITEMS) | static_cast<lv_style_selector_t>(LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(_kb_wifi_pass, lv_color_hex(orb_ui::COL_SURFACE_PRESSED), kb_checked_sel);
    lv_obj_set_style_bg_opa(_kb_wifi_pass, LV_OPA_COVER, kb_checked_sel);
    lv_obj_set_style_text_color(_kb_wifi_pass, lv_color_hex(orb_ui::COL_ACCENT_TEXT), kb_checked_sel);
    lv_obj_set_style_text_opa(_kb_wifi_pass, LV_OPA_COVER, kb_checked_sel);
    lv_obj_set_style_bg_color(_kb_wifi_pass, lv_color_hex(orb_ui::COL_ACCENT), kb_pressed_sel);
    lv_obj_set_style_bg_opa(_kb_wifi_pass, LV_OPA_COVER, kb_pressed_sel);
    lv_obj_set_style_text_color(_kb_wifi_pass, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), kb_pressed_sel);
    lv_obj_set_style_border_width(_kb_wifi_pass, 0, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(_kb_wifi_pass, 0, LV_PART_ITEMS);
    lv_obj_set_style_radius(_kb_wifi_pass, 10, LV_PART_ITEMS);
    lv_obj_add_event_cb(_kb_wifi_pass, [](lv_event_t *e) {
        auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
        if (!self || !self->_ta_wifi_pass) return;
        const lv_event_code_t code = lv_event_get_code(e);
        if (code == LV_EVENT_READY) {
            std::string pw = lv_textarea_get_text(self->_ta_wifi_pass);
            self->startWifiConnect(self->_draft_wifi_ssid, pw);
            self->showView(ViewId::MODAL_WIFI);
        } else if (code == LV_EVENT_CANCEL) {
            self->showView(ViewId::MODAL_WIFI);
        } else if (code == LV_EVENT_VALUE_CHANGED && self->_kb_wifi_pass && self->_lbl_kb_mode) {
            lv_keyboard_mode_t m = lv_keyboard_get_mode(self->_kb_wifi_pass);
            if (m == LV_KEYBOARD_MODE_SPECIAL) lv_label_set_text(self->_lbl_kb_mode, "ABC");
            else if (m == LV_KEYBOARD_MODE_TEXT_UPPER) lv_label_set_text(self->_lbl_kb_mode, "abc");
            else lv_label_set_text(self->_lbl_kb_mode, "123");
        }
    }, LV_EVENT_ALL, this);

    addModalConfirmRow(
        _view_modal_wifi_pass,
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (self) self->showView(ViewId::MODAL_WIFI);
        },
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (!self || !self->_ta_wifi_pass) return;
            std::string pw = lv_textarea_get_text(self->_ta_wifi_pass);
            self->startWifiConnect(self->_draft_wifi_ssid, pw);
            self->showView(ViewId::MODAL_WIFI);
        }, this);

    // 5.3 Storage & About Detail
    _view_modal_storage = createViewRoot(scr, va_w, va_h);
    lv_obj_t *st_card = createDetailCard(_view_modal_storage, ORB_ICON_HARD_DRIVE, "STORAGE & ABOUT");
    _lbl_modal_storage_spec = lv_label_create(st_card);
    lv_obj_set_width(_lbl_modal_storage_spec, 268);
    lv_obj_set_style_text_align(_lbl_modal_storage_spec, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(_lbl_modal_storage_spec, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(_lbl_modal_storage_spec, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(_lbl_modal_storage_spec, lv_color_hex(orb_ui::COL_TEXT_SPEC), 0);
    lv_obj_t *lbl_fw = lv_label_create(st_card);
    lv_label_set_text_fmt(lbl_fw, "Orb v2.0 | IDF %s", IDF_VER);
    lv_obj_set_style_text_font(lbl_fw, &orb_font_jp_12, 0);
    lv_obj_set_style_text_color(lbl_fw, lv_color_hex(orb_ui::COL_TEXT_META), 0);
    addDetailBackBtn(_view_modal_storage);

    // =========================================================================
    // 8. MODAL_LANGUAGE (JA / EN + x / check)
    // =========================================================================
    _view_modal_lang = createViewRoot(scr, va_w, va_h);

    lv_obj_t *lg_hdr = lv_obj_create(_view_modal_lang);
    lv_obj_set_size(lg_hdr, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(lg_hdr, LV_ALIGN_TOP_MID, 0, 26);
    orb_ui::styleFlatContainer(lg_hdr, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(lg_hdr, 8, 0);
    lv_obj_set_flex_flow(lg_hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(lg_hdr, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ic_lg = lv_label_create(lg_hdr);
    lv_label_set_text(ic_lg, ORB_ICON_GLOBE);
    lv_obj_set_style_text_font(ic_lg, &orb_font_icons_16, 0);
    lv_obj_set_style_text_color(ic_lg, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);

    _lbl_modal_lang_hdr = lv_label_create(lg_hdr);
    lv_label_set_text(_lbl_modal_lang_hdr, orb_sys::tr("言語", "LANGUAGE"));
    lv_obj_set_style_text_font(_lbl_modal_lang_hdr, &orb_font_jp_12, 0);
    lv_obj_set_style_text_color(_lbl_modal_lang_hdr, lv_color_hex(orb_ui::COL_TEXT_META), 0);

    lv_obj_t *lg_row = lv_obj_create(_view_modal_lang);
    lv_obj_set_size(lg_row, 294, LV_SIZE_CONTENT);
    lv_obj_align(lg_row, LV_ALIGN_CENTER, 0, -14);
    orb_ui::styleFlatContainer(lg_row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
    lv_obj_set_style_pad_column(lg_row, 14, 0);
    lv_obj_set_flex_flow(lg_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(lg_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    static const char *kLangLabels[2] = {"日本語", "English"};
    for (int i = 0; i < 2; ++i) {
        _btn_lang_opts[i] = orb_ui::makeCapsuleBtn(
            lg_row, 140, 52, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            nullptr, kLangLabels[i], &orb_font_jp_16, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
                lv_obj_t *btn = static_cast<lv_obj_t *>(lv_event_get_target(e));
                if (!self) return;
                const int idx = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(btn)));
                self->_draft_lang = (idx == 1) ? orb_sys::Language::EN : orb_sys::Language::JA;
                self->updateLanguageModalButtons();
            }, this);
        lv_obj_set_user_data(_btn_lang_opts[i], reinterpret_cast<void *>(static_cast<intptr_t>(i)));
    }

    addModalConfirmRow(
        _view_modal_lang,
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (self) self->showView(ViewId::LIST);
        },
        [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            if (!self) return;
            orb_sys::setLanguage(self->_draft_lang);
            self->updateLanguageLabels();
            self->updateDynamicLabels();
            self->showView(ViewId::LIST);
        }, this);

    updateLanguageLabels();
    updateDynamicLabels();
    showView(ViewId::LIST);
    _refresh_timer = lv_timer_create(onRefreshTimer, 1000, this);

    return true;
}

void SettingsApp::showView(ViewId view)
{
    _view = view;
    lv_obj_t *scr = lv_screen_active();
    auto setHidden = [](lv_obj_t *obj, bool hide) {
        if (!obj) return;
        if (hide) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    };

    setHidden(_view_list, view != ViewId::LIST);
    setHidden(_view_modal_bright, view != ViewId::MODAL_BRIGHTNESS);
    setHidden(_view_modal_clock, view != ViewId::MODAL_CLOCK);
    setHidden(_view_modal_sleep, view != ViewId::MODAL_SLEEP);
    setHidden(_view_modal_lang, view != ViewId::MODAL_LANGUAGE);
    setHidden(_view_modal_batt, view != ViewId::MODAL_BATTERY);
    setHidden(_view_modal_wifi, view != ViewId::MODAL_WIFI);
    setHidden(_view_modal_wifi_pass, view != ViewId::MODAL_WIFI_PASS);
    setHidden(_view_modal_storage, view != ViewId::MODAL_STORAGE);

    lv_obj_t *active = nullptr;
    switch (view) {
    case ViewId::LIST:             active = _view_list; break;
    case ViewId::MODAL_BRIGHTNESS: active = _view_modal_bright; break;
    case ViewId::MODAL_CLOCK:      active = _view_modal_clock; break;
    case ViewId::MODAL_SLEEP:      active = _view_modal_sleep; break;
    case ViewId::MODAL_LANGUAGE:   active = _view_modal_lang; break;
    case ViewId::MODAL_BATTERY:    active = _view_modal_batt; break;
    case ViewId::MODAL_WIFI:       active = _view_modal_wifi; break;
    case ViewId::MODAL_WIFI_PASS:  active = _view_modal_wifi_pass; break;
    case ViewId::MODAL_STORAGE:    active = _view_modal_storage; break;
    }
    if (active) {
        lv_obj_move_foreground(active);
    }
    if (scr) {
        lv_obj_invalidate(scr);
    }
}

void SettingsApp::openBrightnessModal(void)
{
    _draft_bright = orb_sys::getBrightness();
    if (_slider_bright) {
        lv_slider_set_value(_slider_bright, _draft_bright, LV_ANIM_OFF);
    }
    if (_lbl_modal_bright) {
        lv_label_set_text_fmt(_lbl_modal_bright, "%d%%", _draft_bright);
    }
    showView(ViewId::MODAL_BRIGHTNESS);
}

void SettingsApp::openClockModal(void)
{
    _draft_clock_24h = orb_sys::isClock24h();
    _draft_clock_delta_sec = 0;
    updateClockModalLabels();
    showView(ViewId::MODAL_CLOCK);
}

void SettingsApp::openSleepModal(void)
{
    _draft_sleep_sec = orb_sys::getScreenSleepSec();
    updateSleepModalButtons();
    showView(ViewId::MODAL_SLEEP);
}

void SettingsApp::openLanguageModal(void)
{
    _draft_lang = orb_sys::getLanguage();
    updateLanguageModalButtons();
    showView(ViewId::MODAL_LANGUAGE);
}

void SettingsApp::openWifiModal(void)
{
    _wifi_op_msg.clear();
    updateWifiModalUi();
    showView(ViewId::MODAL_WIFI);
}

void SettingsApp::openWifiPassModal(const std::string &ssid)
{
    _draft_wifi_ssid = ssid;
    if (_lbl_wifi_pass_ssid) {
        lv_label_set_text(_lbl_wifi_pass_ssid, ssid.c_str());
    }
    if (_ta_wifi_pass) {
        char saved_pw[65] = {};
        if (orb_sys::wifiStaGetSavedPassword(ssid.c_str(), saved_pw, sizeof(saved_pw))) {
            lv_textarea_set_text(_ta_wifi_pass, saved_pw);
        } else {
            lv_textarea_set_text(_ta_wifi_pass, "");
        }
    }
    if (_kb_wifi_pass) {
        lv_keyboard_set_mode(_kb_wifi_pass, LV_KEYBOARD_MODE_TEXT_LOWER);
    }
    if (_lbl_kb_mode) {
        lv_label_set_text(_lbl_kb_mode, "123");
    }
    showView(ViewId::MODAL_WIFI_PASS);
}

void SettingsApp::updateWifiModalUi(void)
{
    if (_lbl_wifi_scan) {
        lv_label_set_text(_lbl_wifi_scan,
            _wifi_busy ? orb_sys::tr("処理中...", "Busy...") : orb_sys::tr("スキャン", "Scan"));
    }
    if (_lbl_wifi_forget) {
        lv_label_set_text(_lbl_wifi_forget, orb_sys::tr("消去", "Forget"));
    }

    const orb_sys::WifiStaInfo st = orb_sys::getWifiStaInfo();
    if (_lbl_modal_wifi_title) {
        if (st.connected) {
            lv_label_set_text(_lbl_modal_wifi_title, st.connected_ssid);
        } else if (st.has_saved) {
            lv_label_set_text(_lbl_modal_wifi_title, st.saved_ssid);
        } else {
            lv_label_set_text(_lbl_modal_wifi_title, orb_sys::tr("未設定", "Not Set"));
        }
    }
    if (_lbl_modal_wifi_sub) {
        if (!_wifi_op_msg.empty()) {
            lv_label_set_text(_lbl_modal_wifi_sub, _wifi_op_msg.c_str());
        } else if (st.connected) {
            lv_label_set_text_fmt(_lbl_modal_wifi_sub, "%s (%s)",
                orb_sys::tr("接続中", "Connected"), st.ip_str);
        } else if (st.has_saved) {
            lv_label_set_text(_lbl_modal_wifi_sub, orb_sys::tr("保存済 / 待機中", "Saved / Idle"));
        } else {
            lv_label_set_text(_lbl_modal_wifi_sub, orb_sys::tr("スキャンして選択", "Tap Scan to search"));
        }
    }
    if (_btn_wifi_forget) {
        if (st.connected || st.has_saved) {
            lv_obj_clear_flag(_btn_wifi_forget, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(_btn_wifi_forget, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void SettingsApp::populateWifiScanList(void)
{
    if (!_wifi_list_box) return;
    lv_obj_clean(_wifi_list_box);

    if (_wifi_scan_results.empty()) {
        lv_obj_t *empty = lv_label_create(_wifi_list_box);
        lv_label_set_text(empty, orb_sys::tr("検出なし", "No networks found"));
        lv_obj_set_style_text_font(empty, &orb_font_jp_12, 0);
        lv_obj_set_style_text_color(empty, lv_color_hex(orb_ui::COL_TEXT_META), 0);
        return;
    }

    for (size_t i = 0; i < _wifi_scan_results.size(); ++i) {
        const auto &ap = _wifi_scan_results[i];
        lv_obj_t *btn = lv_button_create(_wifi_list_box);
        lv_obj_set_size(btn, 304, 48);
        lv_obj_set_style_bg_color(btn, lv_color_hex(orb_ui::COL_SURFACE), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(btn, lv_color_hex(orb_ui::COL_SURFACE_ALT), LV_STATE_PRESSED);
        lv_obj_set_style_radius(btn, 22, 0);
        lv_obj_set_style_border_width(btn, 0, 0);
        lv_obj_set_style_shadow_width(btn, 0, 0);
        lv_obj_set_style_outline_width(btn, 0, 0);
        lv_obj_set_style_pad_hor(btn, 16, 0);
        lv_obj_set_style_pad_ver(btn, 0, 0);
        lv_obj_set_style_pad_column(btn, 10, 0);
        lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_user_data(btn, reinterpret_cast<void *>(static_cast<intptr_t>(i)));

        lv_obj_t *lbl = lv_label_create(btn);
        lv_label_set_text(lbl, ap.ssid);
        lv_obj_set_flex_grow(lbl, 1);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

        const bool has_saved_pw = orb_sys::wifiStaGetSavedPassword(ap.ssid, nullptr, 0);
        if (has_saved_pw) {
            lv_obj_t *ck = lv_label_create(btn);
            lv_label_set_text(ck, ORB_ICON_CHECK);
            lv_obj_set_style_text_font(ck, &orb_font_icons_16, 0);
            lv_obj_set_style_text_color(ck, lv_color_hex(orb_ui::COL_ACCENT_TEXT), 0);
        } else if (!ap.open) {
            lv_obj_t *lk = lv_label_create(btn);
            lv_label_set_text(lk, ORB_ICON_LOCK);
            lv_obj_set_style_text_font(lk, &orb_font_icons_16, 0);
            lv_obj_set_style_text_color(lk, lv_color_hex(orb_ui::COL_TEXT_META), 0);
        }

        lv_obj_add_event_cb(btn, [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            lv_obj_t *b = static_cast<lv_obj_t *>(lv_event_get_target(e));
            if (!self || self->_wifi_busy) return;
            const size_t idx = static_cast<size_t>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(b)));
            if (idx >= self->_wifi_scan_results.size()) return;
            const auto &entry = self->_wifi_scan_results[idx];
            if (entry.open) {
                self->startWifiConnect(entry.ssid, "");
            } else {
                self->openWifiPassModal(entry.ssid);
            }
        }, LV_EVENT_CLICKED, this);
    }
}

struct WifiScanAsyncRes {
    SettingsApp *app;
    uint32_t gen;
    bool ok;
    std::vector<orb_sys::WifiApEntry> list;
};

void SettingsApp::wifiScanTask(void *arg)
{
    auto *ctx = static_cast<std::pair<SettingsApp *, uint32_t> *>(arg);
    SettingsApp *app = ctx->first;
    uint32_t gen = ctx->second;
    delete ctx;

    orb_sys::WifiApEntry entries[12] = {};
    size_t count = 0;
    bool ok = orb_sys::wifiStaScan(entries, 12, &count);

    auto *res = new WifiScanAsyncRes{app, gen, ok, {}};
    for (size_t i = 0; i < count; ++i) {
        res->list.push_back(entries[i]);
    }
    lv_async_call([](void *p) {
        auto *r = static_cast<WifiScanAsyncRes *>(p);
        if (r->app && r->app == SettingsApp::_instance && r->app->_session_gen.load() == r->gen) {
            r->app->_wifi_busy = false;
            if (r->ok) {
                r->app->_wifi_scan_results = std::move(r->list);
                r->app->_wifi_op_msg = r->app->_wifi_scan_results.empty()
                    ? orb_sys::tr("検出なし", "No networks")
                    : orb_sys::tr("接続先を選択", "Select a network");
                r->app->populateWifiScanList();
            } else {
                r->app->_wifi_op_msg = orb_sys::tr("スキャン失敗", "Scan failed");
            }
            r->app->updateWifiModalUi();
            r->app->updateDynamicLabels();
        }
        delete r;
    }, res);

    vTaskDelete(nullptr);
}

void SettingsApp::startWifiScan(void)
{
    if (_wifi_busy) return;
    _wifi_busy = true;
    _wifi_op_msg = orb_sys::tr("周辺を検索中...", "Scanning...");
    updateWifiModalUi();
    auto *ctx = new std::pair<SettingsApp *, uint32_t>(this, _session_gen.load());
    if (xTaskCreate(wifiScanTask, "orb_wifi_scan", 4096, ctx, 3, nullptr) != pdPASS) {
        delete ctx;
        _wifi_busy = false;
        _wifi_op_msg = orb_sys::tr("起動失敗", "Task error");
        updateWifiModalUi();
    }
}

struct WifiConnTaskArg {
    SettingsApp *app;
    uint32_t gen;
    std::string ssid;
    std::string pass;
};

struct WifiConnAsyncRes {
    SettingsApp *app;
    uint32_t gen;
    bool ok;
    std::string err;
};

void SettingsApp::wifiConnectTask(void *arg)
{
    auto *req = static_cast<WifiConnTaskArg *>(arg);
    char err_buf[48] = {};
    bool ok = orb_sys::wifiStaConnect(req->ssid.c_str(), req->pass.c_str(), 15000, err_buf, sizeof(err_buf));
    if (ok) {
        orb_sys::wifiStaSaveCredentials(req->ssid.c_str(), req->pass.c_str());
    }

    auto *res = new WifiConnAsyncRes{req->app, req->gen, ok, err_buf};
    delete req;

    lv_async_call([](void *p) {
        auto *r = static_cast<WifiConnAsyncRes *>(p);
        if (r->app && r->app == SettingsApp::_instance && r->app->_session_gen.load() == r->gen) {
            r->app->_wifi_busy = false;
            if (r->ok) {
                r->app->_wifi_op_msg.clear();
            } else {
                r->app->_wifi_op_msg = r->err.empty()
                    ? orb_sys::tr("接続失敗", "Connect failed")
                    : r->err;
            }
            r->app->updateWifiModalUi();
            r->app->updateDynamicLabels();
        }
        delete r;
    }, res);

    vTaskDelete(nullptr);
}

void SettingsApp::startWifiConnect(const std::string &ssid, const std::string &pass)
{
    if (_wifi_busy || ssid.empty()) return;
    _wifi_busy = true;
    _wifi_op_msg = orb_sys::tr("接続中...", "Connecting...");
    updateWifiModalUi();
    auto *req = new WifiConnTaskArg{this, _session_gen.load(), ssid, pass};
    if (xTaskCreate(wifiConnectTask, "orb_wifi_conn", 4096, req, 3, nullptr) != pdPASS) {
        delete req;
        _wifi_busy = false;
        _wifi_op_msg = orb_sys::tr("起動失敗", "Task error");
        updateWifiModalUi();
    }
}

void SettingsApp::updateLanguageModalButtons(void)
{
    for (int i = 0; i < 2; ++i) {
        if (!_btn_lang_opts[i]) continue;
        const bool sel = ((i == 0 && _draft_lang == orb_sys::Language::JA) ||
                          (i == 1 && _draft_lang == orb_sys::Language::EN));
        lv_obj_set_style_bg_color(
            _btn_lang_opts[i],
            lv_color_hex(sel ? orb_ui::COL_ACCENT : orb_ui::COL_SURFACE_ALT), 0);
        lv_obj_set_style_bg_color(
            _btn_lang_opts[i],
            lv_color_hex(sel ? orb_ui::COL_ACCENT_PRESSED : orb_ui::COL_SURFACE_PRESSED), LV_STATE_PRESSED);
    }
}

void SettingsApp::updateLanguageLabels(void)
{
    if (_tile_bright_meta) lv_label_set_text(_tile_bright_meta, orb_sys::tr("画面輝度", "Brightness"));
    if (_tile_sleep_meta) lv_label_set_text(_tile_sleep_meta, orb_sys::tr("スリープ", "Sleep"));
    if (_tile_lang_meta) lv_label_set_text(_tile_lang_meta, orb_sys::tr("言語", "Language"));
    if (_tile_lang_val) lv_label_set_text(_tile_lang_val, orb_sys::getLanguage() == orb_sys::Language::JA ? "日本語" : "English");
    if (_tile_wifi_meta) lv_label_set_text(_tile_wifi_meta, "Wi-Fi");
    if (_lbl_modal_lang_hdr) lv_label_set_text(_lbl_modal_lang_hdr, orb_sys::tr("言語", "LANGUAGE"));
}

void SettingsApp::updateClockModalLabels(void)
{
    if (_lbl_modal_clock) {
        time_t t = 0;
        time(&t);
        t += static_cast<time_t>(_draft_clock_delta_sec);
        if (t < 0) t = 0;
        struct tm ti = {};
        localtime_r(&t, &ti);

        if (_draft_clock_24h) {
            lv_label_set_text_fmt(_lbl_modal_clock, "%02d:%02d", ti.tm_hour, ti.tm_min);
            if (_lbl_modal_clock_ampm) lv_obj_add_flag(_lbl_modal_clock_ampm, LV_OBJ_FLAG_HIDDEN);
        } else {
            const bool pm = ti.tm_hour >= 12;
            int h12 = ti.tm_hour % 12;
            if (h12 == 0) h12 = 12;
            lv_label_set_text_fmt(_lbl_modal_clock, "%02d:%02d", h12, ti.tm_min);
            if (_lbl_modal_clock_ampm) {
                lv_label_set_text(_lbl_modal_clock_ampm, pm ? "PM" : "AM");
                lv_obj_clear_flag(_lbl_modal_clock_ampm, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }

    if (_btn_modal_24h) {
        lv_obj_set_style_bg_color(
            _btn_modal_24h,
            lv_color_hex(_draft_clock_24h ? orb_ui::COL_ACCENT : orb_ui::COL_SURFACE_ALT), 0);
        lv_obj_set_style_bg_color(
            _btn_modal_24h,
            lv_color_hex(_draft_clock_24h ? orb_ui::COL_ACCENT_PRESSED : orb_ui::COL_SURFACE_PRESSED), LV_STATE_PRESSED);
    }
}

void SettingsApp::updateSleepModalButtons(void)
{
    for (int i = 0; i < 4; ++i) {
        if (!_btn_sleep_opts[i]) continue;
        const bool sel = (kSleepOpts[i] == _draft_sleep_sec);
        lv_obj_set_style_bg_color(
            _btn_sleep_opts[i],
            lv_color_hex(sel ? orb_ui::COL_ACCENT : orb_ui::COL_SURFACE_ALT), 0);
        lv_obj_set_style_bg_color(
            _btn_sleep_opts[i],
            lv_color_hex(sel ? orb_ui::COL_ACCENT_PRESSED : orb_ui::COL_SURFACE_PRESSED), LV_STATE_PRESSED);
    }
}

void SettingsApp::adjustSystemClock(int32_t delta_sec)
{
    time_t now = 0;
    time(&now);
    now += static_cast<time_t>(delta_sec);
    if (now < 0) {
        now = 0;
    }
    struct timeval tv = {
        .tv_sec = now,
        .tv_usec = 0,
    };
    settimeofday(&tv, nullptr);
    updateDynamicLabels();
}

void SettingsApp::onRefreshTimer(lv_timer_t *t)
{
    auto *self = static_cast<SettingsApp *>(lv_timer_get_user_data(t));
    if (self) {
        self->updateDynamicLabels();
        if (self->_view == ViewId::MODAL_CLOCK) {
            self->updateClockModalLabels();
        }
    }
}

void SettingsApp::updateDynamicLabels(void)
{
    if (_tile_bright_val) {
        lv_label_set_text_fmt(_tile_bright_val, "%d%%", orb_sys::getBrightness());
    }

    if (_tile_clock_val) {
        time_t now = 0;
        struct tm ti = {};
        time(&now);
        localtime_r(&now, &ti);
        const bool is_24 = orb_sys::isClock24h();
        if (is_24) {
            lv_label_set_text_fmt(_tile_clock_val, "%02d:%02d", ti.tm_hour, ti.tm_min);
        } else {
            const bool pm = ti.tm_hour >= 12;
            int h12 = ti.tm_hour % 12;
            if (h12 == 0) h12 = 12;
            lv_label_set_text_fmt(_tile_clock_val, "%02d:%02d %s", h12, ti.tm_min, pm ? "PM" : "AM");
        }
        if (_tile_clock_meta) {
            lv_label_set_text(_tile_clock_meta,
                is_24 ? orb_sys::tr("時計 " ORB_BULLET " 24h", "Clock " ORB_BULLET " 24h")
                      : orb_sys::tr("時計 " ORB_BULLET " 12h", "Clock " ORB_BULLET " 12h"));
        }
    }

    if (_tile_lang_val) {
        lv_label_set_text(_tile_lang_val, orb_sys::getLanguage() == orb_sys::Language::JA ? "日本語" : "English");
    }

    if (_tile_sleep_val) {
        lv_label_set_text(_tile_sleep_val, formatSleepShort(orb_sys::getScreenSleepSec()));
    }

    const orb_sys::BatteryInfo bi = orb_sys::getBatteryInfo();
    const bool low_dim = orb_sys::isLowBatteryDimActive();
    if (_tile_batt_val) {
        if (!bi.valid || !bi.present) {
            lv_label_set_text(_tile_batt_val, "N/A");
        } else {
            lv_label_set_text_fmt(_tile_batt_val, "%d%%", bi.percent);
        }
    }
    if (_tile_batt_meta) {
        if (!bi.valid) lv_label_set_text(_tile_batt_meta, "PMU N/A");
        else if (!bi.present) lv_label_set_text(_tile_batt_meta, bi.status_text);
        else if (low_dim) lv_label_set_text(_tile_batt_meta, "Low dim");
        else lv_label_set_text(_tile_batt_meta, bi.status_text);
    }
    if (_lbl_modal_batt_hero && _lbl_modal_batt_spec) {
        if (!bi.valid) {
            lv_label_set_text(_lbl_modal_batt_hero, "--%");
            lv_label_set_text(_lbl_modal_batt_spec, "PMU unavailable");
        } else if (!bi.present) {
            lv_label_set_text(_lbl_modal_batt_hero, "USB");
            lv_label_set_text(_lbl_modal_batt_spec, bi.status_text);
        } else {
            lv_label_set_text_fmt(_lbl_modal_batt_hero, "%d%%", bi.percent);
            if (low_dim) {
                lv_label_set_text_fmt(_lbl_modal_batt_spec, "%umV | %s (Low dim)", bi.voltage_mv, bi.status_text);
            } else {
                lv_label_set_text_fmt(_lbl_modal_batt_spec, "%umV | %s", bi.voltage_mv, bi.status_text);
            }
        }
    }

    char wbuf[64] = {};
    orb_sys::getWifiDescription(wbuf, sizeof(wbuf));
    const orb_sys::WifiStaInfo wst = orb_sys::getWifiStaInfo();
    if (_tile_wifi_val) {
        if (wst.connected) {
            lv_label_set_text(_tile_wifi_val, wst.connected_ssid);
        } else if (std::strncmp(wbuf, "AP:", 3) == 0) {
            lv_label_set_text(_tile_wifi_val, "AP On");
        } else if (wst.has_saved) {
            lv_label_set_text(_tile_wifi_val, wst.saved_ssid);
        } else {
            lv_label_set_text(_tile_wifi_val, orb_sys::tr("未接続", "Idle"));
        }
    }
    if (_view == ViewId::MODAL_WIFI && !_wifi_busy) {
        updateWifiModalUi();
    }

    const orb_sys::StorageStats st = orb_sys::getStorageStats();
    if (!st.mounted || st.total_bytes == 0) {
        if (_tile_storage_val) lv_label_set_text(_tile_storage_val, "Unmounted");
        if (_tile_storage_meta) lv_label_set_text(_tile_storage_meta, "Storage");
        if (_lbl_modal_storage_spec) lv_label_set_text(_lbl_modal_storage_spec, "LittleFS: Open Photo to mount");
    } else {
        const unsigned used_mb_x10 = static_cast<unsigned>((st.used_bytes * 10ULL) / (1024ULL * 1024ULL));
        const unsigned total_mb_x10 = static_cast<unsigned>((st.total_bytes * 10ULL) / (1024ULL * 1024ULL));
        if (_tile_storage_val) {
            lv_label_set_text_fmt(_tile_storage_val, "%u.%u MB", used_mb_x10 / 10U, used_mb_x10 % 10U);
        }
        if (_tile_storage_meta) {
            lv_label_set_text_fmt(_tile_storage_meta, "%u photos", static_cast<unsigned>(st.photo_count));
        }
        if (_lbl_modal_storage_spec) {
            lv_label_set_text_fmt(
                _lbl_modal_storage_spec,
                "Photos: %u | Used: %u.%u / %u.%u MB",
                static_cast<unsigned>(st.photo_count),
                used_mb_x10 / 10U, used_mb_x10 % 10U,
                total_mb_x10 / 10U, total_mb_x10 % 10U);
        }
    }
}

bool SettingsApp::back(void)
{
    if (_view == ViewId::MODAL_WIFI_PASS) {
        showView(ViewId::MODAL_WIFI);
        return true;
    }
    if (_view != ViewId::LIST) {
        orb_sys::clearBrightnessPreview();
        showView(ViewId::LIST);
        return true;
    }
    ESP_UTILS_CHECK_FALSE_RETURN(notifyCoreClosed(), false, "Notify core closed failed");
    return true;
}

bool SettingsApp::close(void)
{
    _session_gen.fetch_add(1);
    _wifi_busy = false;
    _wifi_scan_results.clear();
    orb_sys::wifiStaDisconnect(); // On-demand STA: release radio when leaving Settings
    orb_sys::clearBrightnessPreview();
    if (_refresh_timer) {
        lv_timer_del(_refresh_timer);
        _refresh_timer = nullptr;
    }
    _view_list = nullptr;
    _view_modal_bright = nullptr;
    _view_modal_clock = nullptr;
    _view_modal_sleep = nullptr;
    _view_modal_lang = nullptr;
    _view_modal_batt = nullptr;
    _view_modal_wifi = nullptr;
    _view_modal_wifi_pass = nullptr;
    _view_modal_storage = nullptr;
    _tile_bright_val = nullptr;
    _tile_bright_meta = nullptr;
    _tile_clock_val = nullptr;
    _tile_clock_meta = nullptr;
    _tile_sleep_val = nullptr;
    _tile_sleep_meta = nullptr;
    _tile_lang_val = nullptr;
    _tile_lang_meta = nullptr;
    _tile_batt_val = nullptr;
    _tile_batt_meta = nullptr;
    _tile_wifi_val = nullptr;
    _tile_wifi_meta = nullptr;
    _tile_storage_val = nullptr;
    _tile_storage_meta = nullptr;
    _lbl_modal_bright = nullptr;
    _slider_bright = nullptr;
    _lbl_modal_clock = nullptr;
    _lbl_modal_clock_ampm = nullptr;
    _btn_modal_24h = nullptr;
    for (int i = 0; i < 4; ++i) {
        _btn_sleep_opts[i] = nullptr;
    }
    for (int i = 0; i < 2; ++i) {
        _btn_lang_opts[i] = nullptr;
    }
    _lbl_modal_lang_hdr = nullptr;
    _lbl_modal_batt_hero = nullptr;
    _lbl_modal_batt_spec = nullptr;
    _lbl_modal_wifi_title = nullptr;
    _lbl_modal_wifi_sub = nullptr;
    _btn_wifi_scan = nullptr;
    _lbl_wifi_scan = nullptr;
    _btn_wifi_forget = nullptr;
    _lbl_wifi_forget = nullptr;
    _wifi_list_box = nullptr;
    _lbl_wifi_pass_ssid = nullptr;
    _ta_wifi_pass = nullptr;
    _kb_wifi_pass = nullptr;
    _lbl_kb_mode = nullptr;
    _lbl_modal_storage_spec = nullptr;
    return true;
}

bool SettingsApp::cleanResource(void)
{
    return close();
}

ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR(systems::base::App, SettingsApp, APP_NAME, []() {
    return std::shared_ptr<SettingsApp>(SettingsApp::requestInstance(), [](SettingsApp *) {});
})

} // namespace esp_brookesia::apps
