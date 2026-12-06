#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_brookesia.hpp"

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

using StorageStatsProvider = StorageStats (*)();

void initNvsOnce(void);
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

Language getLanguage(void);
void setLanguage(Language lang);
inline const char *tr(const char *ja, const char *en)
{
    return (getLanguage() == Language::JA) ? ja : en;
}

ImuState getImuState(void);

BatteryInfo getBatteryInfo(void);
bool isLowBatteryDimActive(void);

void setWifiStatus(esp_brookesia::systems::phone::StatusBar::WifiState state, const char *desc);
void getWifiDescription(char *buf, size_t buf_size);

void registerStorageStatsProvider(StorageStatsProvider provider);
StorageStats getStorageStats(void);

} // namespace orb_sys
