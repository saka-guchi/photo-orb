#include "orb_sys.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "bsp/esp-bsp.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"
#include "esp_pm.h"
#include "esp_sleep.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "orb_ui_theme.hpp"
#include "systems/phone/assets/esp_brookesia_phone_assets.h"
#include "systems/phone/stylesheets/esp_brookesia_phone_stylesheets.hpp"

namespace orb_sys {

bool initAxp2101Monitor(void);
BatteryInfo pollAxp2101Battery(void);
void startImuService(void);

namespace {

constexpr const char *TAG = "OrbSys";
constexpr const char *NVS_NAMESPACE = "sys_cfg";
constexpr const char *NVS_KEY_BRIGHTNESS = "bright";
constexpr const char *NVS_KEY_CLOCK_24H = "clk24h";
constexpr const char *NVS_KEY_SLEEP_SEC = "sleep_s";
constexpr const char *NVS_KEY_LANG = "lang";
constexpr const char *NVS_KEY_GPHOTO_URL = "gphoto_url";

using namespace esp_brookesia::gui;
using namespace esp_brookesia::systems::phone;

Stylesheet buildRoundStylesheet(void)
{
    Stylesheet sheet = ESP_BROOKESIA_PHONE_DEFAULT_DARK_STYLESHEET();

    sheet.core.name = "Orb Round 466x466";
    sheet.core.screen_size = StyleSize::RECT(466, 466);
    sheet.core.display.background.color = StyleColor::COLOR(0x000000);

    // Top-center single-cluster StatusBar sized to stay well inside 466x466 circular bezel
    sheet.display.status_bar.visual_mode = StatusBar::VisualMode::SHOW_FIXED;
    StatusBar::Data &sb = sheet.display.status_bar.data;
    sb.main.size = StyleSize::RECT_W_PERCENT(100, 64);
    sb.main.background_color = StyleColor::COLOR(0x000000); // Pure AMOLED black
    sb.main.text_font = StyleFont::SIZE(16);
    sb.main.text_color = StyleColor::COLOR(0xFFFFFF);

    sb.area.num = 1;
    sb.area.data[0] = {
        .size = StyleSize::RECT_PERCENT(100, 100),
        .layout_column_align = StatusBar::AreaAlign::CENTER,
        .layout_column_start_offset = 0,
        .layout_column_pad = 6,
    };

    sb.icon_common_size = StyleSize::SQUARE(20);
    sb.battery.area_index = 0;
    sb.battery.icon_data = {
        .icon = {
            .image_num = 5,
            .images = {
                StyleImage::IMAGE_RECOLOR_WHITE(&esp_brookesia_image_small_status_bar_battery_level1_20_20),
                StyleImage::IMAGE_RECOLOR_WHITE(&esp_brookesia_image_small_status_bar_battery_level2_20_20),
                StyleImage::IMAGE_RECOLOR_WHITE(&esp_brookesia_image_small_status_bar_battery_level3_20_20),
                StyleImage::IMAGE_RECOLOR_WHITE(&esp_brookesia_image_small_status_bar_battery_level4_20_20),
                StyleImage::IMAGE_RECOLOR_WHITE(&esp_brookesia_image_small_status_bar_battery_charge_20_20),
            },
        },
    };
    sb.wifi.area_index = 0;
    sb.wifi.icon_data = {
        .icon = {
            .image_num = 4,
            .images = {
                StyleImage::IMAGE_RECOLOR_WHITE(&esp_brookesia_image_small_status_bar_wifi_close_20_20),
                StyleImage::IMAGE_RECOLOR_WHITE(&esp_brookesia_image_small_status_bar_wifi_level1_20_20),
                StyleImage::IMAGE_RECOLOR_WHITE(&esp_brookesia_image_small_status_bar_wifi_level2_20_20),
                StyleImage::IMAGE_RECOLOR_WHITE(&esp_brookesia_image_small_status_bar_wifi_level3_20_20),
            },
        },
    };
    sb.clock.area_index = 0;

    sb.flags.enable_main_size_min = 0;
    sb.flags.enable_main_size_max = 0;
    sb.flags.enable_battery_icon = 1;
    sb.flags.enable_battery_icon_common_size = 1;
    sb.flags.enable_battery_label = 1;
    sb.flags.enable_wifi_icon = 1;
    sb.flags.enable_wifi_icon_common_size = 1;
    sb.flags.enable_clock = 1;

    // AppLauncher tuned for circular safe area: 2x2 grid (4 icons per page)
    AppLauncherData &al = sheet.display.app_launcher.data;
    al.table.default_num = 1;
    al.table.size = StyleSize::RECT(312, 312);
    al.indicator.main_size = StyleSize::RECT_W_PERCENT(100, 32);
    al.indicator.main_layout_bottom_offset = 18;
    al.icon.main.size = StyleSize::SQUARE(136);
    al.icon.main.layout_row_pad = 6;
    al.icon.image.default_size = StyleSize::SQUARE(88);
    al.icon.image.press_size = StyleSize::SQUARE(80);
    al.icon.label.text_font = StyleFont::SIZE(16);

    return sheet;
}

const Stylesheet s_round_stylesheet = buildRoundStylesheet();

SemaphoreHandle_t s_mutex = nullptr;
SemaphoreHandle_t s_i2c_mutex = nullptr;
Phone *s_phone = nullptr;
int s_brightness = 100;
int s_preview_brightness = -1;
int s_applied_brightness = -1;
uint16_t s_sleep_sec = 180;
bool s_low_batt_dim = false;
bool s_clock_24h = true;
Language s_lang = Language::JA;
bool s_manual_sleep = false;
bool s_auto_sleeping = false;
volatile bool s_sleep_task_active = false;
volatile bool s_batt_mon_paused = false;
volatile bool s_batt_mon_in_i2c = false;
bool s_power_save_inhibit = false;
#if CONFIG_PM_ENABLE
esp_pm_lock_handle_t s_usb_pm_lock = nullptr;
bool s_usb_pm_locked = false;
#endif
lv_obj_t *s_wake_shield = nullptr;
lv_obj_t *s_manual_sleep_shield = nullptr;
lv_obj_t *s_sleep_caution = nullptr;
lv_obj_t *s_lbl_caution_title = nullptr;
lv_obj_t *s_lbl_caution_msg = nullptr;
esp_lcd_panel_handle_t s_lcd_panel = nullptr;
esp_lcd_panel_io_handle_t s_lcd_io = nullptr;
lv_indev_t *s_touch_indev = nullptr;
PreSleepCallback s_pre_sleep_cb = nullptr;
void *s_pre_sleep_ctx = nullptr;
uint8_t s_boot_low_ticks = 0;
uint8_t s_boot_high_ticks = 0;
bool s_boot_latched = false;
BatteryInfo s_battery = {
    .valid = false,
    .present = false,
    .charging = false,
    .vbus_in = false,
    .percent = 100,
    .voltage_mv = 0,
    .status_text = "Unavailable",
};
StatusBar::WifiState s_wifi_state = StatusBar::WifiState::DISCONNECTED;
char s_wifi_desc[64] = "Off (Idle)";
StorageStatsProvider s_storage_provider = nullptr;
bool s_nvs_inited = false;
bool s_services_started = false;

void ensureMutex(void)
{
    if (!s_mutex) {
        s_mutex = xSemaphoreCreateMutex();
    }
    if (!s_i2c_mutex) {
        s_i2c_mutex = xSemaphoreCreateMutex();
    }
}

void loadNvsSettings(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint8_t br = 100;
    if (nvs_get_u8(h, NVS_KEY_BRIGHTNESS, &br) == ESP_OK) {
        if (br < 10) br = 10;
        if (br > 100) br = 100;
        s_brightness = br;
    }
    uint8_t c24 = 1;
    if (nvs_get_u8(h, NVS_KEY_CLOCK_24H, &c24) == ESP_OK) {
        s_clock_24h = (c24 != 0);
    }
    uint16_t sl = 180;
    if (nvs_get_u16(h, NVS_KEY_SLEEP_SEC, &sl) == ESP_OK) {
        if (sl == 0 || sl == 60 || sl == 180 || sl == 600) {
            s_sleep_sec = sl;
        }
    }
    uint8_t lg = 0;
    if (nvs_get_u8(h, NVS_KEY_LANG, &lg) == ESP_OK) {
        s_lang = (lg == 1) ? Language::EN : Language::JA;
    }
    nvs_close(h);
}

void saveNvsU8(const char *key, uint8_t val)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_u8(h, key, val);
    nvs_commit(h);
    nvs_close(h);
}

void saveNvsU16(const char *key, uint16_t val)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_u16(h, key, val);
    nvs_commit(h);
    nvs_close(h);
}

void waitBootButtonReleased(void)
{
    // Wait until BOOT (GPIO 0, Active Low) is released + 40ms debounce
    int high_cnt = 0;
    for (int i = 0; i < 300; ++i) {
        if (gpio_get_level(GPIO_NUM_0) != 0) {
            high_cnt++;
            if (high_cnt >= 4) break;
        } else {
            high_cnt = 0;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    s_boot_low_ticks = 0;
    s_boot_high_ticks = 10;
    s_boot_latched = false;
}

void hideSleepCautionModal(void)
{
    if (s_sleep_caution) {
        lv_obj_add_flag(s_sleep_caution, LV_OBJ_FLAG_HIDDEN);
    }
}

void showSleepCautionModal(void)
{
    if (!s_sleep_caution) return;
    if (s_lbl_caution_title) {
        lv_label_set_text(s_lbl_caution_title, tr("Wi-Fi 通信中", "Wi-Fi Active"));
    }
    if (s_lbl_caution_msg) {
        lv_label_set_text(s_lbl_caution_msg,
            tr("スリープすると Wi-Fi が切断されます", "Sleep will disconnect Wi-Fi"));
    }
    lv_obj_clear_flag(s_sleep_caution, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_sleep_caution);
}

void sendCo5300Cmd(uint8_t cmd)
{
    if (!s_lcd_io) return;
    uint32_t lcd_cmd = (0x02U << 24) | (static_cast<uint32_t>(cmd) << 8);
    esp_lcd_panel_io_tx_param(s_lcd_io, static_cast<int>(lcd_cmd), nullptr, 0);
}

void lightSleepWorkerTask(void *arg)
{
    (void)arg;

    // 0. Pause background AXP2101 I2C0 polling before touching LVGL/I2C/Light Sleep
    s_batt_mon_paused = true;
    for (int i = 0; i < 50 && s_batt_mon_in_i2c; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    // 1. Acquire LVGL lock: stop active Wi-Fi UI/services, show pure-black shield, disable touch
    PreSleepCallback cb = nullptr;
    void *ctx = nullptr;
    if (bsp_display_lock(2000) == ESP_OK) {
        hideSleepCautionModal();
        ensureMutex();
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        cb = s_pre_sleep_cb;
        ctx = s_pre_sleep_ctx;
        s_manual_sleep = true;
        s_auto_sleeping = false;
        xSemaphoreGive(s_mutex);

        if (cb) {
            cb(ctx);
        }

        if (s_wake_shield) {
            lv_obj_add_flag(s_wake_shield, LV_OBJ_FLAG_HIDDEN);
        }
        if (s_manual_sleep_shield) {
            lv_obj_clear_flag(s_manual_sleep_shield, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(s_manual_sleep_shield);
        }

        lv_indev_t *indev = s_touch_indev ? s_touch_indev : bsp_display_get_input_dev();
        if (indev) {
            lv_indev_enable(indev, false);
        }
        // Suppress onPowerSaveTimer from issuing concurrent SPI brightness commands
        s_applied_brightness = 0;
        bsp_display_unlock();
    }

    // Let LVGL's own 40 KB task render the pure-black shield before pausing
    vTaskDelay(pdMS_TO_TICKS(60));

    // 2. Officially pause esp_lv_adapter FIRST so ZERO QSPI DMA is in flight before direct CO5300 cmds
    esp_err_t pause_ret = esp_lv_adapter_pause(2000);
    ESP_LOGI(TAG, "esp_lv_adapter_pause: %s", esp_err_to_name(pause_ret));
    if (pause_ret != ESP_OK) {
        // Abort sleep cleanly rather than racing with an unpaused LVGL worker
        if (bsp_display_lock(2000) == ESP_OK) {
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_manual_sleep = false;
            const int br = s_low_batt_dim ? std::min(s_brightness, 25) : s_brightness;
            xSemaphoreGive(s_mutex);
            if (s_manual_sleep_shield) {
                lv_obj_add_flag(s_manual_sleep_shield, LV_OBJ_FLAG_HIDDEN);
            }
            lv_indev_t *indev = s_touch_indev ? s_touch_indev : bsp_display_get_input_dev();
            if (indev) {
                lv_indev_enable(indev, true);
            }
            s_applied_brightness = br;
            bsp_display_brightness_set(br);
            bsp_display_unlock();
        }
        s_batt_mon_paused = false;
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_sleep_task_active = false;
        xSemaphoreGive(s_mutex);
        vTaskDelete(nullptr);
        return;
    }

    // 2.5 Now that LVGL worker is parked (zero SPI contention), set brightness 0 and put CO5300 into DISPOFF + SLPIN
    bsp_display_brightness_set(0);
    if (s_lcd_io) {
        sendCo5300Cmd(0x28); // DISPOFF
        vTaskDelay(pdMS_TO_TICKS(20));
        sendCo5300Cmd(0x10); // SLPIN
        vTaskDelay(pdMS_TO_TICKS(120));
    }

    // 3. Stop Wi-Fi STA and power down QMI8658 IMU, then drain shared I2C0 bus
    wifiStaDisconnect();
    setPowerSaveInhibit(false);
    setImuSuspended(true);
    vTaskDelay(pdMS_TO_TICKS(40));
    if (s_i2c_mutex) {
        xSemaphoreTake(s_i2c_mutex, portMAX_DELAY);
        xSemaphoreGive(s_i2c_mutex);
    }

    // 4. Wait for BOOT button release before arming low-level GPIO wakeup
    waitBootButtonReleased();

    // Hold LCD/Touch reset, QSPI CS, I2C0 SDA/SCL, and Touch INT pins across Light Sleep
    // so CONFIG_PM_SLP_DISABLE_GPIO does not isolate/glitch powered peripherals.
    gpio_hold_en(BSP_LCD_RST);
    gpio_hold_en(BSP_LCD_TOUCH_RST);
    gpio_hold_en(BSP_LCD_CS);
    gpio_hold_en(BSP_I2C_SCL);
    gpio_hold_en(BSP_I2C_SDA);
    gpio_hold_en(BSP_LCD_TOUCH_INT);
    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);

    // Save wall clock checkpoint and recalibrate slow RTC clock right before Light Sleep
    saveWallClockToNvs();
    recalibrateRtcBeforeSleep();

    ESP_LOGI(TAG, "Entering ESP32-S3 hardware Light Sleep (wake via BOOT GPIO 0)...");
    gpio_wakeup_enable(GPIO_NUM_0, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    esp_err_t sleep_err = esp_light_sleep_start();
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
    gpio_wakeup_disable(GPIO_NUM_0);

    gpio_hold_dis(BSP_LCD_TOUCH_INT);
    gpio_hold_dis(BSP_I2C_SDA);
    gpio_hold_dis(BSP_I2C_SCL);
    gpio_hold_dis(BSP_LCD_CS);
    gpio_hold_dis(BSP_LCD_TOUCH_RST);
    gpio_hold_dis(BSP_LCD_RST);
    ESP_LOGI(TAG, "Woke from hardware Light Sleep (ret=%s)", esp_err_to_name(sleep_err));

    // 5. Wait for wake button release and wake CO5300 cleanly with brightness kept at 0%
    waitBootButtonReleased();
    vTaskDelay(pdMS_TO_TICKS(20));

    if (s_lcd_io) {
        sendCo5300Cmd(0x11); // SLPOUT
        vTaskDelay(pdMS_TO_TICKS(120));
        bsp_display_brightness_set(0);
        sendCo5300Cmd(0x29); // DISPON (brightness is still 0%)
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    // 6. Resume esp_lv_adapter
    esp_lv_adapter_resume();
    vTaskDelay(pdMS_TO_TICKS(20));

    // 7. Invalidate active screen while brightness is still 0%, let LVGL's 40 KB task redraw it, then restore brightness
    int restore_br = 80;
    if (bsp_display_lock(-1) == ESP_OK) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_manual_sleep = false;
        s_auto_sleeping = false;
        restore_br = s_low_batt_dim ? std::min(s_brightness, 25) : s_brightness;
        xSemaphoreGive(s_mutex);

        if (s_manual_sleep_shield) {
            lv_obj_add_flag(s_manual_sleep_shield, LV_OBJ_FLAG_HIDDEN);
        }
        if (s_wake_shield) {
            lv_obj_add_flag(s_wake_shield, LV_OBJ_FLAG_HIDDEN);
        }
        lv_indev_t *indev = s_touch_indev ? s_touch_indev : bsp_display_get_input_dev();
        if (indev) {
            lv_indev_enable(indev, true);
        }
        lv_display_trigger_activity(nullptr);

        if (lv_obj_t *scr = lv_screen_active()) {
            lv_obj_invalidate(scr);
        }
        lv_obj_invalidate(lv_layer_top());
        bsp_display_unlock();
    }

    // Wait for LVGL task (40 KB stack) to finish flushing the restored frame while brightness is 0%
    vTaskDelay(pdMS_TO_TICKS(100));
    if (bsp_display_lock(-1) == ESP_OK) {
        s_applied_brightness = restore_br;
        bsp_display_brightness_set(restore_br);
        bsp_display_unlock();
    }

    // 8. Resume background I2C0 tasks (IMU + AXP2101) only after display & touch are back up
    setImuSuspended(false);
    s_batt_mon_paused = false;

    // Trigger background SNTP sync on wake to correct any residual sleep drift
    triggerBackgroundTimeSync(true);

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_sleep_task_active = false;
    xSemaphoreGive(s_mutex);
    vTaskDelete(nullptr);
}

void enterHardwareLightSleep(void)
{
    hideSleepCautionModal();
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_sleep_task_active) {
        xSemaphoreGive(s_mutex);
        return;
    }
    s_sleep_task_active = true;
    xSemaphoreGive(s_mutex);

    if (xTaskCreate(lightSleepWorkerTask, "orb_sleep", 6144, nullptr, 5, nullptr) != pdPASS) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_sleep_task_active = false;
        xSemaphoreGive(s_mutex);
    }
}

void wakeFromAutoSleep(void)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_auto_sleeping = false;
    const int br = s_low_batt_dim ? std::min(s_brightness, 25) : s_brightness;
    xSemaphoreGive(s_mutex);

    setImuSuspended(false);
    if (s_wake_shield) {
        lv_obj_add_flag(s_wake_shield, LV_OBJ_FLAG_HIDDEN);
    }
    lv_display_trigger_activity(nullptr);
    s_applied_brightness = br;
    bsp_display_brightness_set(br);
    if (lv_obj_t *scr = lv_screen_active()) {
        lv_obj_invalidate(scr);
    }
}

void onBootButtonTimer(lv_timer_t *t)
{
    (void)t;
    if (s_sleep_task_active) {
        return;
    }
    const bool pressed = (gpio_get_level(GPIO_NUM_0) == 0);
    if (pressed) {
        s_boot_high_ticks = 0;
        if (s_boot_low_ticks < 255) {
            s_boot_low_ticks++;
        }
        // 40ms debounce (2 x 20ms ticks) on falling edge
        if (s_boot_low_ticks == 2 && !s_boot_latched) {
            s_boot_latched = true;
            ensureMutex();
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            const bool auto_sl = s_auto_sleeping;
            xSemaphoreGive(s_mutex);

            if (auto_sl) {
                wakeFromAutoSleep();
            } else if (s_sleep_caution && !lv_obj_has_flag(s_sleep_caution, LV_OBJ_FLAG_HIDDEN)) {
                hideSleepCautionModal();
            } else if (isWifiActive()) {
                showSleepCautionModal();
            } else {
                enterHardwareLightSleep();
            }
        }
    } else {
        s_boot_low_ticks = 0;
        if (s_boot_high_ticks < 255) {
            s_boot_high_ticks++;
        }
        if (s_boot_high_ticks >= 2) {
            s_boot_latched = false;
        }
    }
}

void onPowerSaveTimer(lv_timer_t *t)
{
    (void)t;
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const int br = s_brightness;
    const int preview_br = s_preview_brightness;
    const uint16_t sleep_sec = s_sleep_sec;
    const BatteryInfo batt = s_battery;
    const bool manual_sleep = s_manual_sleep;
    const bool ps_inhibit = s_power_save_inhibit;
    const bool low_batt = batt.valid && batt.present && !batt.charging && !batt.vbus_in && batt.percent <= 15;
    s_low_batt_dim = low_batt;
    xSemaphoreGive(s_mutex);

#if CONFIG_PM_ENABLE
    if (s_usb_pm_lock) {
        const bool want_usb_lock = (!batt.valid) || batt.vbus_in;
        if (want_usb_lock && !s_usb_pm_locked) {
            if (esp_pm_lock_acquire(s_usb_pm_lock) == ESP_OK) {
                s_usb_pm_locked = true;
            }
        } else if (!want_usb_lock && s_usb_pm_locked) {
            if (esp_pm_lock_release(s_usb_pm_lock) == ESP_OK) {
                s_usb_pm_locked = false;
            }
        }
    }
#endif

    if (manual_sleep) {
        if (s_applied_brightness != 0) {
            s_applied_brightness = 0;
            bsp_display_brightness_set(0);
        }
        return;
    }

    if (preview_br >= 10) {
        if (preview_br != s_applied_brightness) {
            s_applied_brightness = preview_br;
            bsp_display_brightness_set(preview_br);
        }
        return;
    }

    const int base_br = low_batt ? std::min(br, 25) : br;
    int target_br = base_br;
    bool want_shield = false;

    if (!ps_inhibit && sleep_sec > 0) {
        const uint32_t idle_ms = lv_display_get_inactive_time(nullptr);
        const uint32_t sleep_ms = static_cast<uint32_t>(sleep_sec) * 1000U;
        const uint32_t dim_ms = (sleep_ms > 20000U) ? (sleep_ms - 20000U) : (sleep_ms / 2U);
        if (idle_ms >= sleep_ms) {
            target_br = 0;
            want_shield = true;
        } else if (idle_ms >= dim_ms) {
            target_br = std::min(base_br, 15);
        }
    }

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const bool prev_auto = s_auto_sleeping;
    s_auto_sleeping = want_shield;
    xSemaphoreGive(s_mutex);

    if (want_shield != prev_auto) {
        setImuSuspended(want_shield);
    }

    if (s_wake_shield) {
        const bool is_hidden = lv_obj_has_flag(s_wake_shield, LV_OBJ_FLAG_HIDDEN);
        if (want_shield && is_hidden) {
            lv_obj_clear_flag(s_wake_shield, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(s_wake_shield);
        } else if (!want_shield && !is_hidden) {
            lv_obj_add_flag(s_wake_shield, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (target_br != s_applied_brightness) {
        s_applied_brightness = target_br;
        bsp_display_brightness_set(target_br);
    }
}

void asyncApplyStatusBar(void *arg)
{
    (void)arg;
    if (!s_phone || !s_phone->getDisplay().getStatusBar()) {
        return;
    }
    StatusBar *sb = s_phone->getDisplay().getStatusBar();

    BatteryInfo batt;
    StatusBar::WifiState wifi;
    bool c24;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    batt = s_battery;
    wifi = s_wifi_state;
    c24 = s_clock_24h;
    xSemaphoreGive(s_mutex);

    sb->setClockFormat(c24 ? StatusBar::ClockFormat::FORMAT_24H : StatusBar::ClockFormat::FORMAT_12H);
    sb->setWifiIconState(wifi);
    if (batt.valid) {
        sb->setBatteryPercent(batt.charging, batt.percent);
    }
}

void batteryMonitorTask(void *arg)
{
    (void)arg;
    initAxp2101Monitor();

    while (true) {
        if (!s_batt_mon_paused) {
            s_batt_mon_in_i2c = true;
            BatteryInfo polled = pollAxp2101Battery();
            s_batt_mon_in_i2c = false;

            ensureMutex();
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_battery = polled;
            xSemaphoreGive(s_mutex);

            if (!s_batt_mon_paused && bsp_display_lock(200) == ESP_OK) {
                lv_async_call(asyncApplyStatusBar, nullptr);
                bsp_display_unlock();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

} // namespace

void initNvsOnce(void)
{
    if (s_nvs_inited) {
        return;
    }
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "nvs_flash_init failed: %s", esp_err_to_name(ret));
        return;
    }
    s_nvs_inited = true;
}

void registerDisplayHandles(esp_lcd_panel_handle_t panel, esp_lcd_panel_io_handle_t io, lv_indev_t *indev)
{
    s_lcd_panel = panel;
    s_lcd_io = io;
    s_touch_indev = indev;
}

void configureInternalDmaDrawBuffers(lv_display_t *disp)
{
    if (!disp) {
        return;
    }
    // CO5300 rounder aligns heights to multiples of 2 px; 24 lines * 466 * 2B = 22,368 B (64B aligned -> 22,400 B).
    // Placing both draw buffers in internal DMA SRAM eliminates per-flush spi_master bounce allocations
    // that fail with ESP_ERR_NO_MEM when Wi-Fi SoftAP fragments internal RAM.
    constexpr size_t kRawBytes = 466 * 24 * sizeof(uint16_t);
    constexpr size_t kAlignedBytes = (kRawBytes + 63) & ~static_cast<size_t>(63);
    void *buf1 = heap_caps_aligned_alloc(64, kAlignedBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    void *buf2 = heap_caps_aligned_alloc(64, kAlignedBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buf1 || !buf2) {
        ESP_LOGW(TAG, "Internal DMA draw buffer alloc failed (%p, %p); keeping BSP default", buf1, buf2);
        if (buf1) {
            heap_caps_free(buf1);
        }
        if (buf2) {
            heap_caps_free(buf2);
        }
        return;
    }
    lv_display_set_buffers(disp, buf1, buf2, kRawBytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    ESP_LOGI(TAG, "LVGL internal DMA draw buffers configured: 2 x %u B (24 lines)", static_cast<unsigned>(kAlignedBytes));
}

bool applyRoundStylesheet(Phone &phone)
{
    initNvsOnce();
    ensureMutex();
    loadNvsSettings();

    if (!phone.addStylesheet(s_round_stylesheet)) {
        ESP_LOGE(TAG, "Failed to add round stylesheet");
        return false;
    }
    if (!phone.activateStylesheet(s_round_stylesheet)) {
        ESP_LOGE(TAG, "Failed to activate round stylesheet");
        return false;
    }
    return true;
}

void startSystemServices(Phone &phone)
{
    if (s_services_started) {
        return;
    }
    s_services_started = true;
    ensureMutex();
    s_phone = &phone;

    // Apply persisted brightness and clock format immediately (caller holds LVGL lock)
    s_applied_brightness = s_brightness;
    bsp_display_brightness_set(s_brightness);
    if (StatusBar *sb = phone.getDisplay().getStatusBar()) {
        sb->setClockFormat(s_clock_24h ? StatusBar::ClockFormat::FORMAT_24H : StatusBar::ClockFormat::FORMAT_12H);
        sb->setWifiIconState(s_wifi_state);
    }

    if (!s_wake_shield) {
        s_wake_shield = lv_obj_create(lv_layer_top());
        lv_obj_set_size(s_wake_shield, 466, 466);
        lv_obj_set_pos(s_wake_shield, 0, 0);
        lv_obj_set_style_bg_opa(s_wake_shield, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(s_wake_shield, 0, 0);
        lv_obj_set_style_pad_all(s_wake_shield, 0, 0);
        lv_obj_clear_flag(s_wake_shield, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(s_wake_shield, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_wake_shield, LV_OBJ_FLAG_HIDDEN);

        lv_obj_add_event_cb(s_wake_shield, [](lv_event_t *e) {
            (void)e;
            lv_display_trigger_activity(nullptr);
            const int br = isLowBatteryDimActive() ? std::min(getBrightness(), 25) : getBrightness();
            s_applied_brightness = br;
            bsp_display_brightness_set(br);
        }, LV_EVENT_PRESSED, nullptr);

        lv_obj_add_event_cb(s_wake_shield, [](lv_event_t *e) {
            (void)e;
            lv_display_trigger_activity(nullptr);
            ensureMutex();
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_auto_sleeping = false;
            xSemaphoreGive(s_mutex);
            setImuSuspended(false);
            if (s_wake_shield) {
                lv_obj_add_flag(s_wake_shield, LV_OBJ_FLAG_HIDDEN);
            }
        }, LV_EVENT_RELEASED, nullptr);
    }

    if (!s_manual_sleep_shield) {
        s_manual_sleep_shield = lv_obj_create(lv_layer_top());
        lv_obj_set_size(s_manual_sleep_shield, 466, 466);
        lv_obj_set_pos(s_manual_sleep_shield, 0, 0);
        lv_obj_set_style_bg_color(s_manual_sleep_shield, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(s_manual_sleep_shield, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(s_manual_sleep_shield, 0, 0);
        lv_obj_set_style_pad_all(s_manual_sleep_shield, 0, 0);
        lv_obj_clear_flag(s_manual_sleep_shield, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(s_manual_sleep_shield, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_manual_sleep_shield, LV_OBJ_FLAG_HIDDEN);
    }

    // Global Wi-Fi Active Sleep Caution Modal (DESIGN_SYSTEM.md: border=0, 48x48 x/check)
    if (!s_sleep_caution) {
        s_sleep_caution = lv_obj_create(lv_layer_top());
        lv_obj_set_size(s_sleep_caution, 466, 466);
        lv_obj_set_pos(s_sleep_caution, 0, 0);
        orb_ui::styleFlatContainer(s_sleep_caution, orb_ui::COL_BG, LV_OPA_80, 0, 0);
        lv_obj_add_flag(s_sleep_caution, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_sleep_caution, LV_OBJ_FLAG_HIDDEN);

        lv_obj_t *card = lv_obj_create(s_sleep_caution);
        lv_obj_set_size(card, 304, LV_SIZE_CONTENT);
        lv_obj_center(card);
        orb_ui::styleFlatContainer(card, orb_ui::COL_SURFACE, LV_OPA_COVER, 22, 20);
        lv_obj_set_style_pad_row(card, 10, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *ic = lv_label_create(card);
        lv_label_set_text(ic, ORB_ICON_WIFI);
        lv_obj_set_style_text_font(ic, &orb_font_icons_22, 0);
        lv_obj_set_style_text_color(ic, lv_color_hex(orb_ui::COL_DANGER_TEXT), 0);

        s_lbl_caution_title = lv_label_create(card);
        lv_label_set_text(s_lbl_caution_title, "Wi-Fi 通信中");
        lv_obj_set_style_text_font(s_lbl_caution_title, &orb_font_jp_16, 0);
        lv_obj_set_style_text_color(s_lbl_caution_title, lv_color_hex(orb_ui::COL_TEXT_PRIMARY), 0);

        s_lbl_caution_msg = lv_label_create(card);
        lv_obj_set_width(s_lbl_caution_msg, 264);
        lv_obj_set_style_text_align(s_lbl_caution_msg, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(s_lbl_caution_msg, LV_LABEL_LONG_WRAP);
        lv_label_set_text(s_lbl_caution_msg, "スリープすると Wi-Fi が切断されます");
        lv_obj_set_style_text_font(s_lbl_caution_msg, &orb_font_jp_12, 0);
        lv_obj_set_style_text_color(s_lbl_caution_msg, lv_color_hex(orb_ui::COL_DANGER_TEXT), 0);

        lv_obj_t *btn_row = lv_obj_create(card);
        lv_obj_set_size(btn_row, LV_PCT(100), LV_SIZE_CONTENT);
        orb_ui::styleFlatContainer(btn_row, orb_ui::COL_BG, LV_OPA_TRANSP, 0, 0);
        lv_obj_set_style_pad_top(btn_row, 8, 0);
        lv_obj_set_style_pad_column(btn_row, 24, 0);
        lv_obj_set_flex_flow(btn_row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(btn_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        // Cancel (x)
        orb_ui::makeCircleIconBtn(
            btn_row, 48, orb_ui::COL_SURFACE_ALT, orb_ui::COL_SURFACE_PRESSED,
            ORB_ICON_X, orb_ui::COL_TEXT_PRIMARY,
            [](lv_event_t *e) {
                (void)e;
                hideSleepCautionModal();
            }, nullptr);

        // Yes / Confirm Sleep (check)
        orb_ui::makeCircleIconBtn(
            btn_row, 48, orb_ui::COL_DANGER_BG, orb_ui::COL_DANGER_PRESSED,
            ORB_ICON_CHECK, orb_ui::COL_DANGER_TEXT,
            [](lv_event_t *e) {
                (void)e;
                enterHardwareLightSleep();
            }, nullptr);
    }

    // Configure ESP-IDF Dynamic Frequency Scaling (240 MHz active -> 80 MHz idle)
#if CONFIG_PM_ENABLE
    esp_pm_config_t pm_cfg = {
        .max_freq_mhz = 240,
        .min_freq_mhz = 80,
        .light_sleep_enable = false,
    };
    esp_err_t pm_ret = esp_pm_configure(&pm_cfg);
    ESP_LOGI(TAG, "ESP-PM DFS (240/80 MHz) configure: %s", esp_err_to_name(pm_ret));
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "usb_jtag", &s_usb_pm_lock) == ESP_OK && s_usb_pm_lock) {
        if (esp_pm_lock_acquire(s_usb_pm_lock) == ESP_OK) {
            s_usb_pm_locked = true;
        }
    }
#endif

    // Initialize BOOT button (GPIO 0, Active Low with internal pull-up) for global sleep toggle
    gpio_config_t boot_cfg = {};
    boot_cfg.pin_bit_mask = (1ULL << GPIO_NUM_0);
    boot_cfg.mode = GPIO_MODE_INPUT;
    boot_cfg.pull_up_en = GPIO_PULLUP_ENABLE;
    boot_cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
    boot_cfg.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&boot_cfg);

    lv_timer_create(onBootButtonTimer, 20, nullptr);
    lv_timer_create(onPowerSaveTimer, 150, nullptr);
    xTaskCreate(batteryMonitorTask, "orb_batt_mon", 3072, nullptr, 2, nullptr);
    startImuService();
    initWallClockFromNvs();
    triggerBackgroundTimeSync(true);
}

void lockSharedI2c(void)
{
    if (s_i2c_mutex) {
        xSemaphoreTake(s_i2c_mutex, portMAX_DELAY);
    }
}

void unlockSharedI2c(void)
{
    if (s_i2c_mutex) {
        xSemaphoreGive(s_i2c_mutex);
    }
}

int getBrightness(void)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int val = s_brightness;
    xSemaphoreGive(s_mutex);
    return val;
}

void setBrightness(int percent)
{
    if (percent < 10) percent = 10;
    if (percent > 100) percent = 100;
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_brightness = percent;
    s_preview_brightness = -1;
    xSemaphoreGive(s_mutex);

    s_applied_brightness = percent;
    bsp_display_brightness_set(percent);
    saveNvsU8(NVS_KEY_BRIGHTNESS, static_cast<uint8_t>(percent));
}

void previewBrightness(int percent)
{
    if (percent < 10) percent = 10;
    if (percent > 100) percent = 100;
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_preview_brightness = percent;
    xSemaphoreGive(s_mutex);

    s_applied_brightness = percent;
    bsp_display_brightness_set(percent);
}

void clearBrightnessPreview(void)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const bool had_preview = (s_preview_brightness >= 0);
    s_preview_brightness = -1;
    const int br = s_low_batt_dim ? std::min(s_brightness, 25) : s_brightness;
    xSemaphoreGive(s_mutex);

    if (had_preview) {
        s_applied_brightness = br;
        bsp_display_brightness_set(br);
    }
}

uint16_t getScreenSleepSec(void)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint16_t val = s_sleep_sec;
    xSemaphoreGive(s_mutex);
    return val;
}

void setScreenSleepSec(uint16_t sec)
{
    if (sec != 0 && sec != 60 && sec != 180 && sec != 600) {
        sec = 180;
    }
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_sleep_sec = sec;
    xSemaphoreGive(s_mutex);

    saveNvsU16(NVS_KEY_SLEEP_SEC, sec);
}

bool isManualSleepActive(void)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool val = s_manual_sleep;
    xSemaphoreGive(s_mutex);
    return val;
}

bool isDisplaySleeping(void)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool val = s_manual_sleep || s_auto_sleeping;
    xSemaphoreGive(s_mutex);
    return val;
}

bool isClock24h(void)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool val = s_clock_24h;
    xSemaphoreGive(s_mutex);
    return val;
}

void setClock24h(bool use_24h)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_clock_24h = use_24h;
    xSemaphoreGive(s_mutex);

    saveNvsU8(NVS_KEY_CLOCK_24H, use_24h ? 1 : 0);
    lv_async_call(asyncApplyStatusBar, nullptr);
}

Language getLanguage(void)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    Language val = s_lang;
    xSemaphoreGive(s_mutex);
    return val;
}

void setLanguage(Language lang)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_lang = lang;
    xSemaphoreGive(s_mutex);

    saveNvsU8(NVS_KEY_LANG, lang == Language::EN ? 1 : 0);
}

BatteryInfo getBatteryInfo(void)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    BatteryInfo copy = s_battery;
    xSemaphoreGive(s_mutex);
    return copy;
}

bool isLowBatteryDimActive(void)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool active = s_low_batt_dim;
    xSemaphoreGive(s_mutex);
    return active;
}

void setWifiStatus(StatusBar::WifiState state, const char *desc)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_wifi_state = state;
    if (desc) {
        std::snprintf(s_wifi_desc, sizeof(s_wifi_desc), "%s", desc);
    }
    xSemaphoreGive(s_mutex);

    lv_async_call(asyncApplyStatusBar, nullptr);
}

void getWifiDescription(char *buf, size_t buf_size)
{
    if (!buf || buf_size == 0) {
        return;
    }
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    std::snprintf(buf, buf_size, "%s", s_wifi_desc);
    xSemaphoreGive(s_mutex);
}

bool isWifiActive(void)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool active = (s_wifi_state != StatusBar::WifiState::DISCONNECTED) || s_power_save_inhibit;
    xSemaphoreGive(s_mutex);
    return active;
}

void registerPreSleepCallback(PreSleepCallback cb, void *ctx)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pre_sleep_cb = cb;
    s_pre_sleep_ctx = ctx;
    xSemaphoreGive(s_mutex);
}

void setPowerSaveInhibit(bool inhibit)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_power_save_inhibit = inhibit;
    xSemaphoreGive(s_mutex);
}

bool hasDefaultGooglePhotosUrl(void)
{
#ifdef CONFIG_ORB_DEFAULT_GPHOTO_URL
    return CONFIG_ORB_DEFAULT_GPHOTO_URL[0] != '\0';
#else
    return false;
#endif
}

bool getGooglePhotosUrl(char *buf, size_t buf_size)
{
    if (!buf || buf_size == 0) {
        return false;
    }
    buf[0] = '\0';
    initNvsOnce();

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        size_t len = buf_size;
        esp_err_t ret = nvs_get_str(h, NVS_KEY_GPHOTO_URL, buf, &len);
        nvs_close(h);
        if (ret == ESP_OK && buf[0] != '\0') {
            return true;
        }
    }

#ifdef CONFIG_ORB_DEFAULT_GPHOTO_URL
    if (CONFIG_ORB_DEFAULT_GPHOTO_URL[0] != '\0') {
        std::snprintf(buf, buf_size, "%s", CONFIG_ORB_DEFAULT_GPHOTO_URL);
        return true;
    }
#endif
    return false;
}

bool setGooglePhotosUrl(const char *url)
{
    initNvsOnce();
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    esp_err_t ret = ESP_OK;
    if (!url || url[0] == '\0') {
        ret = nvs_erase_key(h, NVS_KEY_GPHOTO_URL);
        if (ret == ESP_ERR_NVS_NOT_FOUND) {
            ret = ESP_OK;
        }
    } else {
        ret = nvs_set_str(h, NVS_KEY_GPHOTO_URL, url);
    }
    if (ret == ESP_OK) {
        ret = nvs_commit(h);
    }
    nvs_close(h);
    return ret == ESP_OK;
}

void registerStorageStatsProvider(StorageStatsProvider provider)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_storage_provider = provider;
    xSemaphoreGive(s_mutex);
}

StorageStats getStorageStats(void)
{
    ensureMutex();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    StorageStatsProvider fn = s_storage_provider;
    xSemaphoreGive(s_mutex);

    if (fn) {
        return fn();
    }
    return StorageStats{false, 0, 0, 0};
}

} // namespace orb_sys
