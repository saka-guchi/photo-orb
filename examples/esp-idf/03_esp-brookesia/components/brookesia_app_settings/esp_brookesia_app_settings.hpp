#pragma once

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
    static void onRefreshTimer(lv_timer_t *t);
    void updateDynamicLabels(void);
    void adjustSystemClock(int delta_hour, int delta_min);

    static SettingsApp *_instance;

    lv_timer_t *_refresh_timer = nullptr;
    lv_obj_t *_lbl_bright_val = nullptr;
    lv_obj_t *_lbl_sleep_val = nullptr;
    lv_obj_t *_lbl_clock_val = nullptr;
    lv_obj_t *_lbl_batt = nullptr;
    lv_obj_t *_lbl_wifi = nullptr;
    lv_obj_t *_lbl_storage = nullptr;
};

} // namespace esp_brookesia::apps
