#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_brookesia.hpp"

namespace orb_sys {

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

bool isClock24h(void);
void setClock24h(bool use_24h);

BatteryInfo getBatteryInfo(void);
bool isLowBatteryDimActive(void);

void setWifiStatus(esp_brookesia::systems::phone::StatusBar::WifiState state, const char *desc);
void getWifiDescription(char *buf, size_t buf_size);

void registerStorageStatsProvider(StorageStatsProvider provider);
StorageStats getStorageStats(void);

} // namespace orb_sys
