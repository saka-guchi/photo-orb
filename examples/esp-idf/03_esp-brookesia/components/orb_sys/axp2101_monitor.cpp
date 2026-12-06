#include "orb_sys.hpp"

#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

namespace orb_sys {

void lockSharedI2c(void);
void unlockSharedI2c(void);

namespace {

constexpr const char *TAG = "AXP2101Mon";
constexpr uint8_t AXP2101_ADDR = 0x34;
constexpr uint8_t AXP2101_EXPECTED_CHIP_ID = 0x4A;

constexpr uint8_t REG_STATUS1 = 0x00;
constexpr uint8_t REG_STATUS2 = 0x01;
constexpr uint8_t REG_IC_TYPE = 0x03;
constexpr uint8_t REG_ADC_CH_CTRL = 0x30;
constexpr uint8_t REG_ADC_VBAT_H = 0x34;
constexpr uint8_t REG_ADC_VBAT_L = 0x35;
constexpr uint8_t REG_BAT_PERCENT = 0xA4;

i2c_master_dev_handle_t s_pmu_dev = nullptr;
bool s_pmu_ready = false;

esp_err_t readReg(uint8_t reg, uint8_t &val)
{
    if (!s_pmu_dev) {
        return ESP_ERR_INVALID_STATE;
    }
    lockSharedI2c();
    esp_err_t ret = i2c_master_transmit_receive(s_pmu_dev, &reg, 1, &val, 1, 200);
    unlockSharedI2c();
    return ret;
}

esp_err_t writeReg(uint8_t reg, uint8_t val)
{
    if (!s_pmu_dev) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t buf[2] = {reg, val};
    lockSharedI2c();
    esp_err_t ret = i2c_master_transmit(s_pmu_dev, buf, sizeof(buf), 200);
    unlockSharedI2c();
    return ret;
}

} // namespace

bool initAxp2101Monitor(void)
{
    if (s_pmu_ready) {
        return true;
    }

    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (!bus) {
        ESP_LOGW(TAG, "BSP I2C bus unavailable");
        return false;
    }

    if (!s_pmu_dev) {
        i2c_device_config_t dev_cfg = {};
        dev_cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        dev_cfg.device_address = AXP2101_ADDR;
        dev_cfg.scl_speed_hz = CONFIG_BSP_I2C_CLK_SPEED_HZ;
        if (i2c_master_bus_add_device(bus, &dev_cfg, &s_pmu_dev) != ESP_OK) {
            ESP_LOGW(TAG, "Failed to attach AXP2101 device on shared I2C");
            return false;
        }
    }

    uint8_t chip_id = 0;
    if (readReg(REG_IC_TYPE, chip_id) != ESP_OK || chip_id != AXP2101_EXPECTED_CHIP_ID) {
        ESP_LOGW(TAG, "AXP2101 not detected (chip_id=0x%02X)", chip_id);
        return false;
    }

    // Enable battery voltage / VBUS / TS / system ADC channels without altering power rails
    uint8_t adc_ctrl = 0;
    if (readReg(REG_ADC_CH_CTRL, adc_ctrl) == ESP_OK) {
        adc_ctrl |= (1U << 0) | (1U << 2) | (1U << 3) | (1U << 4);
        adc_ctrl &= ~(1U << 1);
        (void)writeReg(REG_ADC_CH_CTRL, adc_ctrl);
    }

    s_pmu_ready = true;
    ESP_LOGI(TAG, "AXP2101 monitor initialized");
    return true;
}

BatteryInfo pollAxp2101Battery(void)
{
    BatteryInfo info = {
        .valid = false,
        .present = false,
        .charging = false,
        .vbus_in = false,
        .percent = 100,
        .voltage_mv = 0,
        .status_text = "Unavailable",
    };

    if (!s_pmu_ready && !initAxp2101Monitor()) {
        return info;
    }

    uint8_t st1 = 0;
    uint8_t st2 = 0;
    if (readReg(REG_STATUS1, st1) != ESP_OK || readReg(REG_STATUS2, st2) != ESP_OK) {
        return info;
    }

    info.valid = true;
    info.present = ((st1 >> 3) & 0x01) != 0;
    const bool vbus_good = ((st1 >> 5) & 0x01) != 0;
    const bool vbus_in_flag = ((st2 >> 3) & 0x01) == 0;
    info.vbus_in = vbus_good && vbus_in_flag;

    const uint8_t dir = (st2 >> 5) & 0x07;
    const uint8_t chg_st = st2 & 0x07;
    info.charging = (dir == 0x01);

    if (!info.present) {
        info.percent = 100;
        info.voltage_mv = 0;
        info.status_text = info.vbus_in ? "USB Power (No Batt)" : "No Battery";
        return info;
    }

    uint8_t pct = 0;
    if (readReg(REG_BAT_PERCENT, pct) == ESP_OK) {
        if (pct > 100) {
            pct = 100;
        }
        info.percent = static_cast<int>(pct);
    }

    uint8_t vh = 0;
    uint8_t vl = 0;
    if (readReg(REG_ADC_VBAT_H, vh) == ESP_OK && readReg(REG_ADC_VBAT_L, vl) == ESP_OK) {
        info.voltage_mv = static_cast<uint16_t>(((vh & 0x1F) << 8) | vl);
    }

    if (info.charging) {
        info.status_text = "Charging";
    } else if (chg_st == 0x04) {
        info.status_text = "Full";
    } else if (dir == 0x02) {
        info.status_text = "Discharging";
    } else {
        info.status_text = info.vbus_in ? "Standby (USB)" : "Standby";
    }

    return info;
}

} // namespace orb_sys
