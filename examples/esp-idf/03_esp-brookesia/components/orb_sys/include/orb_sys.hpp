#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_brookesia.hpp"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"

namespace orb_sys {

enum class Language : uint8_t {
    JA = 0,
    EN = 1,
};

enum class ImuPosture : uint8_t {
    FLAT = 0,     // Desk / flat (|az| > 0.85g)
    VERTICAL = 1, // Bag hanging / handheld (hypot(ax, ay) > 0.70g)
};

struct ImuState {
    bool valid;
    float ax;
    float ay;
    float az;
    float gx;
    float gy;
    float gz;
    float roll_deg;
    float pitch_deg;
    float gravity_angle_deg;
    ImuPosture posture;
};

struct BatteryInfo {
    bool valid;
    bool present;
    bool charging;
    bool vbus_in;
    int percent;
    uint16_t voltage_mv;
    const char *status_text;
};

struct StorageStats {
    bool mounted;
    size_t total_bytes;
    size_t used_bytes;
    size_t photo_count;
};

struct WifiApEntry {
    char ssid[33];
    int8_t rssi;
    bool open;
};

struct WifiStaInfo {
    bool connected;
    bool has_saved;
    char saved_ssid[33];
    char connected_ssid[33];
    char ip_str[20];
    char gw_str[20];
    int8_t rssi;
};

using StorageStatsProvider = StorageStats (*)();

void initNvsOnce(void);
void registerDisplayHandles(esp_lcd_panel_handle_t panel, esp_lcd_panel_io_handle_t io, lv_indev_t *indev);
void configureInternalDmaDrawBuffers(lv_display_t *disp);
bool applyRoundStylesheet(esp_brookesia::systems::phone::Phone &phone);
void startSystemServices(esp_brookesia::systems::phone::Phone &phone);

int getBrightness(void);
void setBrightness(int percent);
void previewBrightness(int percent);
void clearBrightnessPreview(void);

uint16_t getScreenSleepSec(void);
void setScreenSleepSec(uint16_t sec);
bool isManualSleepActive(void);
bool isDisplaySleeping(void);

bool isClock24h(void);
void setClock24h(bool use_24h);

void initWallClockFromNvs(void);
void saveWallClockToNvs(void);
void recalibrateRtcBeforeSleep(void);
void triggerBackgroundTimeSync(bool disconnect_after = true);

Language getLanguage(void);
void setLanguage(Language lang);
inline const char *tr(const char *ja, const char *en)
{
    return (getLanguage() == Language::JA) ? ja : en;
}

ImuState getImuState(void);
void setImuSuspended(bool suspend);

BatteryInfo getBatteryInfo(void);
bool isLowBatteryDimActive(void);

using PreSleepCallback = void (*)(void *ctx);
void registerPreSleepCallback(PreSleepCallback cb, void *ctx);

void setWifiStatus(esp_brookesia::systems::phone::StatusBar::WifiState state, const char *desc);
void getWifiDescription(char *buf, size_t buf_size);
bool isWifiActive(void);

void setPowerSaveInhibit(bool inhibit);
void setForegroundWifiBusy(bool busy);
bool isForegroundWifiBusy(void);

// Wi-Fi STA credentials & runtime control (coexists cleanly with PhotoApp AP mode)
WifiStaInfo getWifiStaInfo(void);
bool wifiStaSaveCredentials(const char *ssid, const char *password);
bool wifiStaGetSavedPassword(const char *ssid, char *pass_buf, size_t pass_buf_size);
void wifiStaClearCredentials(void);
void wifiStaStartAutoConnect(void);
bool wifiStaScan(WifiApEntry *out_list, size_t max_entries, size_t *out_count);
bool wifiStaConnect(const char *ssid, const char *password, uint32_t timeout_ms,
                    char *out_err = nullptr, size_t out_err_size = 0);
bool wifiStaConnectSaved(uint32_t timeout_ms, char *out_err = nullptr, size_t out_err_size = 0);
void wifiStaDisconnect(void);

// Google Photos shared album URL (NVS + optional Kconfig build-time default)
bool getGooglePhotosUrl(char *buf, size_t buf_size);
bool setGooglePhotosUrl(const char *url);
bool hasDefaultGooglePhotosUrl(void);

void registerStorageStatsProvider(StorageStatsProvider provider);
StorageStats getStorageStats(void);

} // namespace orb_sys
