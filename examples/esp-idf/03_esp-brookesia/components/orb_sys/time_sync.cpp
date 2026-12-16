#include "orb_sys.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sys/time.h>
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_private/esp_clk.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "soc/rtc.h"

namespace orb_sys {

namespace {

constexpr const char *TAG = "OrbTimeSync";
constexpr const char *NVS_NS = "sys_cfg";
constexpr const char *NVS_KEY_WALL_TS = "wall_ts";
constexpr int64_t MIN_VALID_EPOCH = 1700000000LL; // 2023-11-14

std::atomic<bool> s_sync_running{false};
std::atomic<bool> s_fg_wifi_busy{false};

struct SyncTaskArg {
    bool disconnect_after;
};

void sntpSyncWorkerTask(void *arg)
{
    bool disconnect_after = true;
    if (arg) {
        auto *a = static_cast<SyncTaskArg *>(arg);
        disconnect_after = a->disconnect_after;
        delete a;
    }

    // Small settle delay on boot / wake so UI and Wi-Fi state stabilize first
    vTaskDelay(pdMS_TO_TICKS(1500));

    // Never disturb a foreground app that owns Wi-Fi/TCP (e.g. AlphaView) or SoftAP
    if (s_fg_wifi_busy.load()) {
        ESP_LOGI(TAG, "Skip background SNTP: foreground app owns Wi-Fi");
        s_sync_running.store(false);
        vTaskDelete(nullptr);
        return;
    }

    WifiStaInfo sta_info = getWifiStaInfo();
    if (!sta_info.has_saved) {
        ESP_LOGI(TAG, "Skip background SNTP: no saved Wi-Fi profile");
        s_sync_running.store(false);
        vTaskDelete(nullptr);
        return;
    }
    if (isWifiActive() && !sta_info.connected) {
        ESP_LOGI(TAG, "Skip background SNTP: Wi-Fi busy (AP/transfer active)");
        s_sync_running.store(false);
        vTaskDelete(nullptr);
        return;
    }

    bool self_connected = false;
    char sntp_ssid[33] = {};
    if (!sta_info.connected) {
        ESP_LOGI(TAG, "Connecting saved Wi-Fi STA for background SNTP sync...");
        if (!wifiStaConnectSaved(10000, nullptr, 0)) {
            ESP_LOGW(TAG, "Background SNTP skipped: saved Wi-Fi connect failed");
            s_sync_running.store(false);
            vTaskDelete(nullptr);
            return;
        }
        self_connected = true;
        WifiStaInfo after = getWifiStaInfo();
        std::snprintf(sntp_ssid, sizeof(sntp_ssid), "%s", after.connected_ssid);
    }

    if (s_fg_wifi_busy.load()) {
        ESP_LOGI(TAG, "Abort background SNTP before sync: foreground app took Wi-Fi");
        s_sync_running.store(false);
        vTaskDelete(nullptr);
        return;
    }

    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.nict.jp");
    cfg.start = true;
    cfg.renew_servers_after_new_IP = false;

    if (esp_netif_sntp_init(&cfg) == ESP_OK) {
        esp_err_t wait_ret = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(12000));
        if (wait_ret == ESP_OK) {
            time_t now = time(nullptr);
            ESP_LOGI(TAG, "SNTP sync succeeded: epoch=%lld", static_cast<long long>(now));
            saveWallClockToNvs();
        } else {
            ESP_LOGW(TAG, "SNTP sync wait timed out/failed: %s", esp_err_to_name(wait_ret));
        }
        esp_netif_sntp_deinit();
    } else {
        ESP_LOGW(TAG, "esp_netif_sntp_init failed");
    }

    // CRITICAL: Never tear down Wi-Fi/netif if a foreground app (AlphaView etc.) started
    // using Wi-Fi or switched SSID while SNTP was waiting (prevents LWIP panic reboot!).
    if (disconnect_after && self_connected) {
        WifiStaInfo cur = getWifiStaInfo();
        if (!s_fg_wifi_busy.load() && cur.connected &&
            sntp_ssid[0] != '\0' && std::strcmp(cur.connected_ssid, sntp_ssid) == 0) {
            wifiStaDisconnect();
        } else {
            ESP_LOGI(TAG, "Skip SNTP post-disconnect: Wi-Fi now owned by foreground app");
        }
    }

    s_sync_running.store(false);
    vTaskDelete(nullptr);
}

} // namespace

void initWallClockFromNvs(void)
{
    setenv("TZ", "JST-9", 1);
    tzset();

    time_t now = time(nullptr);
    if (now >= MIN_VALID_EPOCH) {
        return;
    }

    initNvsOnce();
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    int64_t saved_ts = 0;
    esp_err_t err = nvs_get_i64(h, NVS_KEY_WALL_TS, &saved_ts);
    nvs_close(h);

    if (err == ESP_OK && saved_ts >= MIN_VALID_EPOCH) {
        struct timeval tv = {};
        tv.tv_sec = static_cast<time_t>(saved_ts);
        tv.tv_usec = 0;
        settimeofday(&tv, nullptr);
        ESP_LOGI(TAG, "Restored wall clock from NVS checkpoint: epoch=%lld", static_cast<long long>(saved_ts));
    }
}

void saveWallClockToNvs(void)
{
    time_t now = time(nullptr);
    if (now < MIN_VALID_EPOCH) {
        return;
    }

    initNvsOnce();
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_i64(h, NVS_KEY_WALL_TS, static_cast<int64_t>(now));
    nvs_commit(h);
    nvs_close(h);
}

void recalibrateRtcBeforeSleep(void)
{
#if CONFIG_RTC_CLK_SRC_INT_8MD256
    uint32_t cal = rtc_clk_cal(RTC_CAL_8MD256, 512);
    if (cal > 0) {
        esp_clk_slowclk_cal_set(cal);
        ESP_LOGI(TAG, "Recalibrated RTC 8MD256 slow clock before sleep: cal=%u", static_cast<unsigned>(cal));
    }
#elif CONFIG_RTC_CLK_SRC_INT_RC
    uint32_t cal = rtc_clk_cal(RTC_CAL_RTC_MUX, 512);
    if (cal > 0) {
        esp_clk_slowclk_cal_set(cal);
        ESP_LOGI(TAG, "Recalibrated RTC INT_RC slow clock before sleep: cal=%u", static_cast<unsigned>(cal));
    }
#endif
}

void setForegroundWifiBusy(bool busy)
{
    s_fg_wifi_busy.store(busy);
}

bool isForegroundWifiBusy(void)
{
    return s_fg_wifi_busy.load();
}

void triggerBackgroundTimeSync(bool disconnect_after)
{
    bool expected = false;
    if (!s_sync_running.compare_exchange_strong(expected, true)) {
        return;
    }

    auto *arg = new SyncTaskArg{disconnect_after};
    if (xTaskCreate(sntpSyncWorkerTask, "orb_sntp", 4096, arg, 2, nullptr) != pdPASS) {
        delete arg;
        s_sync_running.store(false);
    }
}

} // namespace orb_sys
