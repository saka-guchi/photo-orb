#pragma once

#include "orb_sys.hpp"
#include "systems/phone/esp_brookesia_phone_app.hpp"

namespace esp_brookesia::apps {

class SettingsApp : public systems::phone::App {
public:
    static SettingsApp *requestInstance(void);
    ~SettingsApp() override;

protected:
    SettingsApp(void);

    bool run(void) override;
    bool back(void) override;
    bool close(void) override;
    bool cleanResource(void) override;

private:
    enum class ViewId {
        LIST,
        MODAL_BRIGHTNESS,
        MODAL_CLOCK,
        MODAL_SLEEP,
        MODAL_LANGUAGE,
        MODAL_BATTERY,
        MODAL_WIFI,
        MODAL_STORAGE,
    };

    void showView(ViewId view);
    void openBrightnessModal(void);
    void openClockModal(void);
    void openSleepModal(void);
    void openLanguageModal(void);

    void updateDynamicLabels(void);
    void updateLanguageLabels(void);
    void updateClockModalLabels(void);
    void updateSleepModalButtons(void);
    void updateLanguageModalButtons(void);
    void adjustSystemClock(int32_t delta_sec);

    static void onRefreshTimer(lv_timer_t *t);

    static SettingsApp *_instance;

    ViewId _view = ViewId::LIST;
    lv_timer_t *_refresh_timer = nullptr;

    // Draft edit states (committed only on check)
    int _draft_bright = 100;
    bool _draft_clock_24h = true;
    int32_t _draft_clock_delta_sec = 0;
    uint16_t _draft_sleep_sec = 180;
    orb_sys::Language _draft_lang = orb_sys::Language::JA;

    // Independent root view containers
    lv_obj_t *_view_list = nullptr;
    lv_obj_t *_view_modal_bright = nullptr;
    lv_obj_t *_view_modal_clock = nullptr;
    lv_obj_t *_view_modal_sleep = nullptr;
    lv_obj_t *_view_modal_lang = nullptr;
    lv_obj_t *_view_modal_batt = nullptr;
    lv_obj_t *_view_modal_wifi = nullptr;
    lv_obj_t *_view_modal_storage = nullptr;

    // List tile dynamic labels
    lv_obj_t *_tile_bright_val = nullptr;
    lv_obj_t *_tile_bright_meta = nullptr;
    lv_obj_t *_tile_clock_val = nullptr;
    lv_obj_t *_tile_clock_meta = nullptr;
    lv_obj_t *_tile_sleep_val = nullptr;
    lv_obj_t *_tile_sleep_meta = nullptr;
    lv_obj_t *_tile_lang_val = nullptr;
    lv_obj_t *_tile_lang_meta = nullptr;
    lv_obj_t *_tile_batt_val = nullptr;
    lv_obj_t *_tile_batt_meta = nullptr;
    lv_obj_t *_tile_wifi_val = nullptr;
    lv_obj_t *_tile_wifi_meta = nullptr;
    lv_obj_t *_tile_storage_val = nullptr;
    lv_obj_t *_tile_storage_meta = nullptr;

    // Modal widgets
    lv_obj_t *_lbl_modal_bright = nullptr;
    lv_obj_t *_slider_bright = nullptr;

    lv_obj_t *_lbl_modal_clock = nullptr;
    lv_obj_t *_lbl_modal_clock_ampm = nullptr;
    lv_obj_t *_btn_modal_24h = nullptr;

    lv_obj_t *_btn_sleep_opts[4] = {};
    lv_obj_t *_btn_lang_opts[2] = {};
    lv_obj_t *_lbl_modal_lang_hdr = nullptr;

    lv_obj_t *_lbl_modal_batt_hero = nullptr;
    lv_obj_t *_lbl_modal_batt_spec = nullptr;
    lv_obj_t *_lbl_modal_wifi_title = nullptr;
    lv_obj_t *_lbl_modal_storage_spec = nullptr;
};

} // namespace esp_brookesia::apps
