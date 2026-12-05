#include "esp_brookesia_app_settings.hpp"

#include <cstdio>
#include <ctime>
#include <sys/time.h>
#include "esp_idf_version.h"
#include "esp_lib_utils.h"
#include "photo_orb_sys.hpp"

LV_IMG_DECLARE(icon_settings_112_112);

namespace esp_brookesia::apps {

namespace {

constexpr const char *APP_NAME = "Setting";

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

lv_obj_t *createSectionCard(lv_obj_t *parent, const char *title)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x121214), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 0, 0);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_pad_all(card, 12, 0);
    lv_obj_set_style_pad_row(card, 6, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *hdr = lv_label_create(card);
    lv_label_set_text(hdr, title);
    lv_obj_set_style_text_color(hdr, lv_color_hex(0x71717A), 0);
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_12, 0);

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
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    const lv_area_t &va = getVisualArea();
    const lv_coord_t va_h = va.y2 - va.y1 + 1;

    // Pinned top bar (always reachable while scrolling settings below)
    lv_obj_t *top_row = lv_obj_create(scr);
    lv_obj_set_size(top_row, 296, 44);
    lv_obj_align(top_row, LV_ALIGN_TOP_MID, 0, 2);
    lv_obj_set_style_bg_opa(top_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(top_row, 0, 0);
    lv_obj_set_style_pad_all(top_row, 0, 0);
    lv_obj_set_flex_flow(top_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(top_row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(top_row);
    lv_label_set_text(title, "Settings");
    lv_obj_set_style_text_color(title, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);

    lv_obj_t *btn_back = lv_button_create(top_row);
    lv_obj_set_size(btn_back, 84, 36);
    lv_obj_set_style_bg_color(btn_back, lv_color_hex(0x1E1E22), 0);
    lv_obj_set_style_border_width(btn_back, 0, 0);
    lv_obj_set_style_shadow_width(btn_back, 0, 0);
    lv_obj_set_style_radius(btn_back, 18, 0);
    lv_obj_add_event_cb(btn_back, [](lv_event_t *e) {
        auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
        if (self) {
            self->notifyCoreClosed();
        }
    }, LV_EVENT_CLICKED, this);
    lv_obj_t *lbl_back = lv_label_create(btn_back);
    lv_label_set_text(lbl_back, "Back");
    lv_obj_set_style_text_color(lbl_back, lv_color_hex(0xE4E4E7), 0);
    lv_obj_set_style_text_font(lbl_back, &lv_font_montserrat_14, 0);
    lv_obj_center(lbl_back);

    // Centered safe-zone scrollable column below pinned header
    lv_obj_t *panel = lv_obj_create(scr);
    lv_obj_set_size(panel, 300, va_h - 54);
    lv_obj_align(panel, LV_ALIGN_TOP_MID, 0, 50);
    lv_obj_set_style_bg_opa(panel, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(panel, 0, 0);
    lv_obj_set_style_pad_top(panel, 2, 0);
    lv_obj_set_style_pad_bottom(panel, 52, 0);
    lv_obj_set_style_pad_left(panel, 4, 0);
    lv_obj_set_style_pad_right(panel, 4, 0);
    lv_obj_set_style_pad_row(panel, 10, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollbar_mode(panel, LV_SCROLLBAR_MODE_AUTO);

    // 1. Display Brightness
    lv_obj_t *card_disp = createSectionCard(panel, "DISPLAY");
    lv_obj_t *disp_row = lv_obj_create(card_disp);
    lv_obj_set_size(disp_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(disp_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(disp_row, 0, 0);
    lv_obj_set_style_pad_all(disp_row, 0, 0);
    lv_obj_set_flex_flow(disp_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(disp_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(disp_row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lbl_b = lv_label_create(disp_row);
    lv_label_set_text(lbl_b, "Brightness");
    lv_obj_set_style_text_color(lbl_b, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(lbl_b, &lv_font_montserrat_16, 0);

    _lbl_bright_val = lv_label_create(disp_row);
    lv_label_set_text_fmt(_lbl_bright_val, "%d%%", photo_orb_sys::getBrightness());
    lv_obj_set_style_text_color(_lbl_bright_val, lv_color_hex(0xE4E4E7), 0);
    lv_obj_set_style_text_font(_lbl_bright_val, &lv_font_montserrat_16, 0);

    lv_obj_t *slider = lv_slider_create(card_disp);
    lv_obj_set_width(slider, LV_PCT(100));
    lv_slider_set_range(slider, 10, 100);
    lv_slider_set_value(slider, photo_orb_sys::getBrightness(), LV_ANIM_OFF);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0x27272A), LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0xE4E4E7), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0xFFFFFF), LV_PART_KNOB);
    lv_obj_add_event_cb(slider, [](lv_event_t *e) {
        auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
        lv_obj_t *sl = static_cast<lv_obj_t *>(lv_event_get_target(e));
        int val = (lv_slider_get_value(sl) + 5) / 10 * 10;
        if (val < 10) val = 10;
        if (val > 100) val = 100;
        photo_orb_sys::setBrightness(val);
        if (self && self->_lbl_bright_val) {
            lv_label_set_text_fmt(self->_lbl_bright_val, "%d%%", val);
        }
    }, LV_EVENT_VALUE_CHANGED, this);

    // Screen Sleep selector row inside DISPLAY card
    lv_obj_t *sleep_row = lv_obj_create(card_disp);
    lv_obj_set_size(sleep_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(sleep_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(sleep_row, 0, 0);
    lv_obj_set_style_pad_top(sleep_row, 4, 0);
    lv_obj_set_style_pad_bottom(sleep_row, 0, 0);
    lv_obj_set_style_pad_left(sleep_row, 0, 0);
    lv_obj_set_style_pad_right(sleep_row, 0, 0);
    lv_obj_set_flex_flow(sleep_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sleep_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(sleep_row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lbl_sl = lv_label_create(sleep_row);
    lv_label_set_text(lbl_sl, "Screen Sleep");
    lv_obj_set_style_text_color(lbl_sl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(lbl_sl, &lv_font_montserrat_16, 0);

    lv_obj_t *btn_sleep = lv_button_create(sleep_row);
    lv_obj_set_size(btn_sleep, 84, 34);
    lv_obj_set_style_bg_color(btn_sleep, lv_color_hex(0x1E1E22), 0);
    lv_obj_set_style_border_width(btn_sleep, 0, 0);
    lv_obj_set_style_shadow_width(btn_sleep, 0, 0);
    lv_obj_set_style_radius(btn_sleep, 17, 0);
    _lbl_sleep_val = lv_label_create(btn_sleep);
    auto fmtSleep = [](uint16_t s) -> const char * {
        switch (s) {
        case 60: return "1m";
        case 180: return "3m";
        case 600: return "10m";
        default: return "Off";
        }
    };
    lv_label_set_text(_lbl_sleep_val, fmtSleep(photo_orb_sys::getScreenSleepSec()));
    lv_obj_set_style_text_color(_lbl_sleep_val, lv_color_hex(0xE4E4E7), 0);
    lv_obj_set_style_text_font(_lbl_sleep_val, &lv_font_montserrat_16, 0);
    lv_obj_center(_lbl_sleep_val);

    lv_obj_add_event_cb(btn_sleep, [](lv_event_t *e) {
        auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
        if (!self || !self->_lbl_sleep_val) return;
        static const uint16_t kSleepOpts[4] = {0, 60, 180, 600};
        const uint16_t cur = photo_orb_sys::getScreenSleepSec();
        int idx = 0;
        for (int i = 0; i < 4; ++i) {
            if (kSleepOpts[i] == cur) { idx = i; break; }
        }
        const uint16_t next = kSleepOpts[(idx + 1) % 4];
        photo_orb_sys::setScreenSleepSec(next);
        const char *txt = (next == 60) ? "1m" : (next == 180) ? "3m" : (next == 600) ? "10m" : "Off";
        lv_label_set_text(self->_lbl_sleep_val, txt);
    }, LV_EVENT_CLICKED, this);

    // 2. Clock Format & Time Adjust
    lv_obj_t *card_clk = createSectionCard(panel, "CLOCK");
    lv_obj_t *fmt_row = lv_obj_create(card_clk);
    lv_obj_set_size(fmt_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(fmt_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(fmt_row, 0, 0);
    lv_obj_set_style_pad_all(fmt_row, 0, 0);
    lv_obj_set_flex_flow(fmt_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(fmt_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(fmt_row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lbl_24 = lv_label_create(fmt_row);
    lv_label_set_text(lbl_24, "24-Hour Format");
    lv_obj_set_style_text_color(lbl_24, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(lbl_24, &lv_font_montserrat_16, 0);

    lv_obj_t *sw_24 = lv_switch_create(fmt_row);
    lv_obj_set_style_bg_color(sw_24, lv_color_hex(0x27272A), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw_24, lv_color_hex(0xE4E4E7), static_cast<lv_style_selector_t>(LV_PART_INDICATOR) | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw_24, lv_color_hex(0xFFFFFF), LV_PART_KNOB);
    if (photo_orb_sys::isClock24h()) {
        lv_obj_add_state(sw_24, LV_STATE_CHECKED);
    }
    lv_obj_add_event_cb(sw_24, [](lv_event_t *e) {
        auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
        lv_obj_t *sw = static_cast<lv_obj_t *>(lv_event_get_target(e));
        photo_orb_sys::setClock24h(lv_obj_has_state(sw, LV_STATE_CHECKED));
        if (self) {
            self->updateDynamicLabels();
        }
    }, LV_EVENT_VALUE_CHANGED, this);

    _lbl_clock_val = lv_label_create(card_clk);
    lv_obj_set_style_text_color(_lbl_clock_val, lv_color_hex(0xD4D4D8), 0);
    lv_obj_set_style_text_font(_lbl_clock_val, &lv_font_montserrat_16, 0);

    lv_obj_t *clk_btns = lv_obj_create(card_clk);
    lv_obj_set_size(clk_btns, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(clk_btns, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(clk_btns, 0, 0);
    lv_obj_set_style_pad_all(clk_btns, 0, 0);
    lv_obj_set_style_pad_column(clk_btns, 6, 0);
    lv_obj_set_flex_flow(clk_btns, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(clk_btns, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(clk_btns, LV_OBJ_FLAG_SCROLLABLE);

    struct ClkStep { const char *label; int dh; int dm; };
    static const ClkStep kSteps[4] = {
        {"-1h", -1, 0},
        {"+1h",  1, 0},
        {"-1m",  0, -1},
        {"+1m",  0, 1},
    };
    for (int i = 0; i < 4; ++i) {
        lv_obj_t *b = lv_button_create(clk_btns);
        lv_obj_set_size(b, 62, 36);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x1E1E22), 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_radius(b, 18, 0);
        lv_obj_set_user_data(b, const_cast<ClkStep *>(&kSteps[i]));
        lv_obj_add_event_cb(b, [](lv_event_t *e) {
            auto *self = static_cast<SettingsApp *>(lv_event_get_user_data(e));
            lv_obj_t *btn = static_cast<lv_obj_t *>(lv_event_get_target(e));
            auto *step = static_cast<const ClkStep *>(lv_obj_get_user_data(btn));
            if (self && step) {
                self->adjustSystemClock(step->dh, step->dm);
            }
        }, LV_EVENT_CLICKED, this);
        lv_obj_t *bl = lv_label_create(b);
        lv_label_set_text(bl, kSteps[i].label);
        lv_obj_set_style_text_color(bl, lv_color_hex(0xE4E4E7), 0);
        lv_obj_set_style_text_font(bl, &lv_font_montserrat_14, 0);
        lv_obj_center(bl);
    }

    // 3. Battery (AXP2101)
    lv_obj_t *card_bat = createSectionCard(panel, "BATTERY (AXP2101)");
    _lbl_batt = lv_label_create(card_bat);
    lv_obj_set_width(_lbl_batt, LV_PCT(100));
    lv_obj_set_style_text_color(_lbl_batt, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(_lbl_batt, &lv_font_montserrat_16, 0);

    // 4. Wi-Fi Status
    lv_obj_t *card_wifi = createSectionCard(panel, "WI-FI");
    _lbl_wifi = lv_label_create(card_wifi);
    lv_obj_set_width(_lbl_wifi, LV_PCT(100));
    lv_obj_set_style_text_color(_lbl_wifi, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(_lbl_wifi, &lv_font_montserrat_16, 0);

    // 5. Storage & About
    lv_obj_t *card_info = createSectionCard(panel, "STORAGE & ABOUT");
    _lbl_storage = lv_label_create(card_info);
    lv_obj_set_width(_lbl_storage, LV_PCT(100));
    lv_obj_set_style_text_color(_lbl_storage, lv_color_hex(0xD4D4D8), 0);
    lv_obj_set_style_text_font(_lbl_storage, &lv_font_montserrat_12, 0);

    lv_obj_t *lbl_fw = lv_label_create(card_info);
    lv_label_set_text_fmt(lbl_fw, "PhotoOrb v1.0 | IDF %s", IDF_VER);
    lv_obj_set_style_text_color(lbl_fw, lv_color_hex(0x71717A), 0);
    lv_obj_set_style_text_font(lbl_fw, &lv_font_montserrat_12, 0);

    updateDynamicLabels();
    _refresh_timer = lv_timer_create(onRefreshTimer, 1000, this);

    return true;
}

void SettingsApp::adjustSystemClock(int delta_hour, int delta_min)
{
    time_t now = 0;
    time(&now);
    now += static_cast<time_t>(delta_hour) * 3600 + static_cast<time_t>(delta_min) * 60;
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
    }
}

void SettingsApp::updateDynamicLabels(void)
{
    if (_lbl_clock_val) {
        time_t now = 0;
        struct tm ti = {};
        time(&now);
        localtime_r(&now, &ti);
        if (photo_orb_sys::isClock24h()) {
            lv_label_set_text_fmt(_lbl_clock_val, "Time: %02d:%02d:%02d", ti.tm_hour, ti.tm_min, ti.tm_sec);
        } else {
            const bool pm = ti.tm_hour >= 12;
            int h12 = ti.tm_hour % 12;
            if (h12 == 0) h12 = 12;
            lv_label_set_text_fmt(_lbl_clock_val, "Time: %02d:%02d:%02d %s", h12, ti.tm_min, ti.tm_sec, pm ? "PM" : "AM");
        }
    }

    if (_lbl_batt) {
        photo_orb_sys::BatteryInfo bi = photo_orb_sys::getBatteryInfo();
        if (!bi.valid) {
            lv_label_set_text(_lbl_batt, "PMU unavailable");
        } else if (!bi.present) {
            lv_label_set_text(_lbl_batt, bi.status_text);
        } else if (photo_orb_sys::isLowBatteryDimActive()) {
            lv_label_set_text_fmt(_lbl_batt, "%d%% | %umV | %s (Low dim)", bi.percent, bi.voltage_mv, bi.status_text);
        } else {
            lv_label_set_text_fmt(_lbl_batt, "%d%% | %umV | %s", bi.percent, bi.voltage_mv, bi.status_text);
        }
    }

    if (_lbl_wifi) {
        char wbuf[64] = {};
        photo_orb_sys::getWifiDescription(wbuf, sizeof(wbuf));
        lv_label_set_text_fmt(_lbl_wifi, "Status: %s", wbuf);
    }

    if (_lbl_storage) {
        photo_orb_sys::StorageStats st = photo_orb_sys::getStorageStats();
        if (!st.mounted || st.total_bytes == 0) {
            lv_label_set_text(_lbl_storage, "LittleFS: Open PhotoOrb to mount");
        } else {
            const unsigned used_mb_x10 = static_cast<unsigned>((st.used_bytes * 10ULL) / (1024ULL * 1024ULL));
            const unsigned total_mb_x10 = static_cast<unsigned>((st.total_bytes * 10ULL) / (1024ULL * 1024ULL));
            lv_label_set_text_fmt(
                _lbl_storage,
                "Photos: %u | Used: %u.%u / %u.%u MB",
                static_cast<unsigned>(st.photo_count),
                used_mb_x10 / 10U, used_mb_x10 % 10U,
                total_mb_x10 / 10U, total_mb_x10 % 10U
            );
        }
    }
}

bool SettingsApp::back(void)
{
    ESP_UTILS_CHECK_FALSE_RETURN(notifyCoreClosed(), false, "Notify core closed failed");
    return true;
}

bool SettingsApp::close(void)
{
    if (_refresh_timer) {
        lv_timer_del(_refresh_timer);
        _refresh_timer = nullptr;
    }
    _lbl_bright_val = nullptr;
    _lbl_sleep_val = nullptr;
    _lbl_clock_val = nullptr;
    _lbl_batt = nullptr;
    _lbl_wifi = nullptr;
    _lbl_storage = nullptr;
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
