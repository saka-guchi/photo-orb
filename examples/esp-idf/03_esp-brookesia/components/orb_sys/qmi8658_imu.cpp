#include "orb_sys.hpp"

#include <atomic>
#include <cmath>
#include <cstdint>
#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace orb_sys {

void lockSharedI2c(void);
void unlockSharedI2c(void);

namespace {

constexpr const char *TAG = "QMI8658Imu";
constexpr uint8_t QMI8658_ADDR_LOW = 0x6B;
constexpr uint8_t QMI8658_ADDR_HIGH = 0x6A;
constexpr uint8_t QMI8658_WHOAMI_VAL = 0x05;

constexpr uint8_t REG_WHOAMI = 0x00;
constexpr uint8_t REG_CTRL1 = 0x02;
constexpr uint8_t REG_CTRL2 = 0x03;
constexpr uint8_t REG_CTRL3 = 0x04;
constexpr uint8_t REG_CTRL5 = 0x06;
constexpr uint8_t REG_CTRL7 = 0x08;
constexpr uint8_t REG_AX_L = 0x35;

constexpr float ACC_SCALE_4G = 4.0f / 32768.0f;       // g / LSB
constexpr float GYR_SCALE_512DPS = 512.0f / 32768.0f; // deg/s / LSB
constexpr float RAD_TO_DEG = 57.2957795f;
constexpr float COMP_ALPHA = 0.96f;

constexpr uint32_t POLL_MS = 20;                      // 50 Hz

i2c_master_dev_handle_t s_imu_dev = nullptr;
bool s_imu_ready = false;
bool s_imu_task_started = false;
std::atomic<bool> s_imu_suspended{false};
bool s_imu_hw_sleeping = false;
SemaphoreHandle_t s_imu_mutex = nullptr;
ImuState s_state = {};

esp_err_t readRegs(uint8_t reg, uint8_t *buf, size_t len)
{
    if (!s_imu_dev) {
        return ESP_ERR_INVALID_STATE;
    }
    lockSharedI2c();
    esp_err_t ret = i2c_master_transmit_receive(s_imu_dev, &reg, 1, buf, len, 100);
    unlockSharedI2c();
    return ret;
}

esp_err_t writeReg(uint8_t reg, uint8_t val)
{
    if (!s_imu_dev) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t buf[2] = {reg, val};
    lockSharedI2c();
    esp_err_t ret = i2c_master_transmit(s_imu_dev, buf, sizeof(buf), 100);
    unlockSharedI2c();
    return ret;
}

bool probeAddress(i2c_master_bus_handle_t bus, uint8_t addr)
{
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.device_address = addr;
    cfg.scl_speed_hz = CONFIG_BSP_I2C_CLK_SPEED_HZ;

    i2c_master_dev_handle_t dev = nullptr;
    if (i2c_master_bus_add_device(bus, &cfg, &dev) != ESP_OK || !dev) {
        return false;
    }

    uint8_t who = 0;
    uint8_t reg = REG_WHOAMI;
    lockSharedI2c();
    esp_err_t ret = i2c_master_transmit_receive(dev, &reg, 1, &who, 1, 100);
    unlockSharedI2c();

    if (ret == ESP_OK && who == QMI8658_WHOAMI_VAL) {
        s_imu_dev = dev;
        ESP_LOGI(TAG, "QMI8658 detected at 0x%02X (WHOAMI=0x%02X)", addr, who);
        return true;
    }

    i2c_master_bus_rm_device(dev);
    return false;
}

bool initQmi8658(void)
{
    if (s_imu_ready) {
        return true;
    }

    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (!bus) {
        ESP_LOGW(TAG, "BSP I2C bus unavailable for QMI8658");
        return false;
    }

    if (!s_imu_dev) {
        if (!probeAddress(bus, QMI8658_ADDR_LOW) && !probeAddress(bus, QMI8658_ADDR_HIGH)) {
            ESP_LOGW(TAG, "QMI8658 not found on shared I2C bus");
            return false;
        }
    }

    // CTRL1: Address auto-increment + little-endian
    if (writeReg(REG_CTRL1, 0x60) != ESP_OK) return false;
    // CTRL2: Accel +/-4g (1 << 4) + ODR 125 Hz (0x06)
    if (writeReg(REG_CTRL2, 0x16) != ESP_OK) return false;
    // CTRL3: Gyro +/-512 dps (5 << 4) + ODR 112.1 Hz (0x06)
    if (writeReg(REG_CTRL3, 0x56) != ESP_OK) return false;
    // CTRL5: Enable low-pass filters for Accel & Gyro
    if (writeReg(REG_CTRL5, 0x11) != ESP_OK) return false;
    // CTRL7: Enable Accel (bit0) + Gyro (bit1)
    if (writeReg(REG_CTRL7, 0x03) != ESP_OK) return false;

    s_imu_ready = true;
    ESP_LOGI(TAG, "QMI8658 initialized (50Hz poll, +/-4g, +/-512dps)");
    return true;
}

float wrapDeg180(float deg)
{
    while (deg > 180.0f) deg -= 360.0f;
    while (deg < -180.0f) deg += 360.0f;
    return deg;
}

void imuPollTask(void *arg)
{
    (void)arg;
    if (!initQmi8658()) {
        vTaskDelete(nullptr);
        return;
    }

    bool filter_inited = false;
    float roll_f = 0.0f;
    float pitch_f = 0.0f;
    float grav_angle_f = 0.0f;
    ImuPosture posture = ImuPosture::FLAT;

    int64_t prev_us = esp_timer_get_time();

    while (true) {
        if (s_imu_suspended.load()) {
            if (!s_imu_hw_sleeping) {
                writeReg(REG_CTRL7, 0x00); // Power down accel + gyro
                s_imu_hw_sleeping = true;
            }
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (s_imu_hw_sleeping) {
            writeReg(REG_CTRL7, 0x03); // Re-enable accel + gyro
            s_imu_hw_sleeping = false;
            filter_inited = false;
            prev_us = esp_timer_get_time();
            vTaskDelay(pdMS_TO_TICKS(20));
        }

        uint8_t raw[12] = {};
        if (readRegs(REG_AX_L, raw, sizeof(raw)) == ESP_OK) {
            const int16_t raw_ax = static_cast<int16_t>((static_cast<uint16_t>(raw[1]) << 8) | raw[0]);
            const int16_t raw_ay = static_cast<int16_t>((static_cast<uint16_t>(raw[3]) << 8) | raw[2]);
            const int16_t raw_az = static_cast<int16_t>((static_cast<uint16_t>(raw[5]) << 8) | raw[4]);
            const int16_t raw_gx = static_cast<int16_t>((static_cast<uint16_t>(raw[7]) << 8) | raw[6]);
            const int16_t raw_gy = static_cast<int16_t>((static_cast<uint16_t>(raw[9]) << 8) | raw[8]);
            const int16_t raw_gz = static_cast<int16_t>((static_cast<uint16_t>(raw[11]) << 8) | raw[10]);

            const float ax = static_cast<float>(raw_ax) * ACC_SCALE_4G;
            const float ay = static_cast<float>(raw_ay) * ACC_SCALE_4G;
            const float az = static_cast<float>(raw_az) * ACC_SCALE_4G;
            const float gx = static_cast<float>(raw_gx) * GYR_SCALE_512DPS;
            const float gy = static_cast<float>(raw_gy) * GYR_SCALE_512DPS;
            const float gz = static_cast<float>(raw_gz) * GYR_SCALE_512DPS;

            const int64_t now_us = esp_timer_get_time();
            float dt = static_cast<float>(now_us - prev_us) * 1e-6f;
            if (dt <= 0.0f || dt > 0.2f) {
                dt = static_cast<float>(POLL_MS) * 1e-3f;
            }
            prev_us = now_us;

            const float acc_roll = std::atan2(ay, az) * RAD_TO_DEG;
            const float acc_pitch = std::atan2(-ax, std::sqrt(ay * ay + az * az)) * RAD_TO_DEG;
            const float xy_mag = std::hypot(ax, ay);
            // On Waveshare 1.75C, upright with USB at bottom gives ax=+1g, ay=0 (+X=12h, +Y=9h, +Z=out).
            // Clockwise device tilt angle phi is atan2(ay, ax), and +gz is CCW so d(phi)/dt = -gz.
            const float acc_grav_angle = (xy_mag > 0.25f) ? (std::atan2(ay, ax) * RAD_TO_DEG) : grav_angle_f;

            if (!filter_inited) {
                roll_f = acc_roll;
                pitch_f = acc_pitch;
                grav_angle_f = acc_grav_angle;
                filter_inited = true;
            } else {
                // Complementary filter (alpha = 0.96)
                roll_f = wrapDeg180(COMP_ALPHA * (roll_f + gx * dt) + (1.0f - COMP_ALPHA) * acc_roll);
                pitch_f = COMP_ALPHA * (pitch_f + gy * dt) + (1.0f - COMP_ALPHA) * acc_pitch;
                if (pitch_f > 90.0f) pitch_f = 90.0f;
                if (pitch_f < -90.0f) pitch_f = -90.0f;

                float pred_grav = wrapDeg180(grav_angle_f - gz * dt);
                if (xy_mag > 0.25f) {
                    float err = wrapDeg180(acc_grav_angle - pred_grav);
                    grav_angle_f = wrapDeg180(pred_grav + (1.0f - COMP_ALPHA) * err);
                } else {
                    grav_angle_f = pred_grav;
                }
            }

            // Posture detection with hysteresis
            if (std::fabs(az) > 0.85f) {
                posture = ImuPosture::FLAT;
            } else if (xy_mag > 0.70f) {
                posture = ImuPosture::VERTICAL;
            }

            if (s_imu_mutex) {
                xSemaphoreTake(s_imu_mutex, portMAX_DELAY);
                s_state.valid = true;
                s_state.ax = ax;
                s_state.ay = ay;
                s_state.az = az;
                s_state.gx = gx;
                s_state.gy = gy;
                s_state.gz = gz;
                s_state.roll_deg = roll_f;
                s_state.pitch_deg = pitch_f;
                s_state.gravity_angle_deg = grav_angle_f;
                s_state.posture = posture;
                xSemaphoreGive(s_imu_mutex);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}

} // namespace

void startImuService(void)
{
    if (s_imu_task_started) {
        return;
    }
    if (!s_imu_mutex) {
        s_imu_mutex = xSemaphoreCreateMutex();
    }
    s_imu_task_started = true;
    xTaskCreate(imuPollTask, "orb_imu", 3584, nullptr, 3, nullptr);
}

ImuState getImuState(void)
{
    ImuState copy = {};
    if (s_imu_mutex) {
        xSemaphoreTake(s_imu_mutex, portMAX_DELAY);
        copy = s_state;
        xSemaphoreGive(s_imu_mutex);
    }
    return copy;
}

void setImuSuspended(bool suspend)
{
    s_imu_suspended.store(suspend);
}

} // namespace orb_sys
