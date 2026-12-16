#include "ptp/sony_ptp_client.hpp"

#include <cstdio>
#include <cstring>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace alphaview {

namespace {

constexpr const char *TAG = "AvSonyPtp";

constexpr uint16_t OP_OPEN_SESSION              = 0x1002;
constexpr uint16_t OP_CLOSE_SESSION             = 0x1003;
constexpr uint16_t OP_GET_OBJECT_INFO           = 0x1008;
constexpr uint16_t OP_GET_OBJECT                = 0x1009;
constexpr uint16_t OP_SDIO_CONNECT              = 0x9201;
constexpr uint16_t OP_SDIO_GET_EXT_DEVICE_INFO  = 0x9202;
constexpr uint16_t OP_SDIO_SET_EXT_PROP_VAL     = 0x9205;
constexpr uint16_t OP_SDIO_CONTROL_DEVICE       = 0x9207;
constexpr uint16_t OP_SDIO_GET_ALL_EXT_PROPS    = 0x9209;

constexpr uint32_t HANDLE_POSTVIEW_1            = 0xFFFFC001U;
constexpr uint32_t HANDLE_LIVEVIEW              = 0xFFFFC002U;
constexpr uint32_t HANDLE_POSTVIEW_2            = 0xFFFFC003U;

constexpr uint16_t PROP_HALF_PRESS              = 0xD2C1;
constexpr uint16_t PROP_SHUTTER_BTN             = 0xD2C2;
constexpr uint16_t PROP_LV_QUALITY              = 0xD26A;

} // namespace

SonyPtpClient::~SonyPtpClient(void)
{
    disconnect();
}

void SonyPtpClient::disconnect(void)
{
    if (_session_open && _transport.isConnected()) {
        uint16_t resp = 0;
        _transport.transaction(OP_CLOSE_SESSION, nullptr, 0, nullptr, 0,
                               nullptr, 0, nullptr, &resp, nullptr);
    }
    _session_open = false;
    _transport.disconnect();
}

bool SonyPtpClient::connect(const char *ip,
                            uint8_t *scratch_buf, size_t scratch_cap,
                            CameraOsdState &out_osd,
                            PairingCallback on_pairing_wait, void *cb_ctx,
                            const std::atomic<bool> *cancel_flag,
                            char *err_buf, size_t err_len)
{
    disconnect();
    std::memset(&out_osd, 0, sizeof(out_osd));

    if (!_transport.connect(ip, 15740, on_pairing_wait, cb_ctx, cancel_flag, err_buf, err_len)) {
        return false;
    }

    uint16_t resp = 0;
    size_t rx_len = 0;

    // 1. OpenSession (0x1002, session_id = 1)
    uint32_t p_open[1] = {1};
    if (!_transport.transaction(OP_OPEN_SESSION, p_open, 1, nullptr, 0,
                                nullptr, 0, nullptr, &resp, cancel_flag) ||
        (resp != PTP_RESP_OK && resp != 0x201E)) { // 0x201E = Session Already Open
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "OpenSession err 0x%04X", resp);
        disconnect();
        return false;
    }
    _session_open = true;

    // 2. SDIO_Connect Phase 1 & Phase 2
    uint32_t p_c1[3] = {1, 0, 0};
    if (!_transport.transaction(OP_SDIO_CONNECT, p_c1, 3, nullptr, 0,
                                nullptr, 0, nullptr, &resp, cancel_flag) ||
        resp != PTP_RESP_OK) {
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "SDIO_Connect(1) 0x%04X", resp);
        disconnect();
        return false;
    }

    uint32_t p_c2[3] = {2, 0, 0};
    if (!_transport.transaction(OP_SDIO_CONNECT, p_c2, 3, nullptr, 0,
                                nullptr, 0, nullptr, &resp, cancel_flag) ||
        resp != PTP_RESP_OK) {
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "SDIO_Connect(2) 0x%04X", resp);
        disconnect();
        return false;
    }

    // 3. SDIO_GetExtDeviceInfo (0x9202, InitiatorVersion=0x012C for PTP 3, Option=1)
    // Retry on 0-byte response per Sony PTP 3 spec
    uint32_t p_info[2] = {0x0000012CU, 0x00000001U};
    bool info_ok = false;
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (cancel_flag && cancel_flag->load()) {
            disconnect();
            return false;
        }
        rx_len = 0;
        if (_transport.transaction(OP_SDIO_GET_EXT_DEVICE_INFO, p_info, 2, nullptr, 0,
                                   scratch_buf, scratch_cap, &rx_len, &resp, cancel_flag) &&
            resp == PTP_RESP_OK && rx_len > 0) {
            info_ok = true;
            break;
        }
        // Fallback to PTP 2 version (0x00C8) on last two attempts
        if (attempt == 3) {
            p_info[0] = 0x000000C8U;
        }
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    if (!info_ok) {
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "GetExtDevInfo failed");
        disconnect();
        return false;
    }

    // 4. SDIO_Connect Phase 3
    uint32_t p_c3[3] = {3, 0, 0};
    if (!_transport.transaction(OP_SDIO_CONNECT, p_c3, 3, nullptr, 0,
                                nullptr, 0, nullptr, &resp, cancel_flag) ||
        resp != PTP_RESP_OK) {
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "SDIO_Connect(3) 0x%04X", resp);
        disconnect();
        return false;
    }

    // 5. Initial SDIO_GetAllExtDevicePropInfo (0x9209) + wait briefly for LiveView enabled
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (pollDeviceProps(false, scratch_buf, scratch_cap, out_osd, cancel_flag)) {
            if (!out_osd.has_lv_status || out_osd.lv_status == 0x01) {
                break;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    // 6. GetObjectInfo(0xFFFFC002) once only (per Sony PTP performance guideline)
    uint32_t p_obj[1] = {HANDLE_LIVEVIEW};
    _transport.transaction(OP_GET_OBJECT_INFO, p_obj, 1, nullptr, 0,
                           scratch_buf, scratch_cap, &rx_len, &resp, cancel_flag);
    ESP_LOGI(TAG, "Sony PTP handshake complete (LV status=%u)", static_cast<unsigned>(out_osd.lv_status));
    return true;
}

bool SonyPtpClient::fetchLiveView(uint8_t *rx_buf, size_t rx_cap, size_t *out_len,
                                  uint16_t *out_resp, const std::atomic<bool> *cancel_flag)
{
    if (!isConnected()) return false;
    uint32_t p[1] = {HANDLE_LIVEVIEW};
    return _transport.transaction(OP_GET_OBJECT, p, 1, nullptr, 0,
                                  rx_buf, rx_cap, out_len, out_resp, cancel_flag);
}

bool SonyPtpClient::pollDeviceProps(bool diff_only, uint8_t *rx_buf, size_t rx_cap,
                                    CameraOsdState &state, const std::atomic<bool> *cancel_flag)
{
    if (!isConnected()) return false;
    uint32_t p[2] = {diff_only ? 1U : 0U, 0x00000001U};
    size_t rx_len = 0;
    uint16_t resp = 0;
    if (!_transport.transaction(OP_SDIO_GET_ALL_EXT_PROPS, p, 2, nullptr, 0,
                                rx_buf, rx_cap, &rx_len, &resp, cancel_flag)) {
        return false;
    }
    if (resp != PTP_RESP_OK) {
        if (diff_only) {
            // Fallback to full fetch if camera rejected diff mode
            p[0] = 0;
            rx_len = 0;
            if (!_transport.transaction(OP_SDIO_GET_ALL_EXT_PROPS, p, 2, nullptr, 0,
                                        rx_buf, rx_cap, &rx_len, &resp, cancel_flag) ||
                resp != PTP_RESP_OK) {
                return false;
            }
        } else {
            return false;
        }
    }
    if (rx_len >= 8) {
        return parseSonyExtDeviceProps(rx_buf, rx_len, state);
    }
    return true;
}

bool SonyPtpClient::sendControlDeviceU16(uint16_t prop_code, uint16_t val,
                                         const std::atomic<bool> *cancel_flag)
{
    uint32_t p[1] = {prop_code};
    uint8_t data[2] = {
        static_cast<uint8_t>(val & 0xFF),
        static_cast<uint8_t>((val >> 8) & 0xFF),
    };
    uint16_t resp = 0;
    if (!_transport.transaction(OP_SDIO_CONTROL_DEVICE, p, 1, data, sizeof(data),
                                nullptr, 0, nullptr, &resp, cancel_flag)) {
        return false;
    }
    return resp == PTP_RESP_OK;
}

bool SonyPtpClient::triggerShutterRelease(const std::atomic<bool> *cancel_flag)
{
    if (!isConnected()) return false;
    ESP_LOGI(TAG, "Triggering shutter release (0x9207)");
    // Half-press AF down -> Full shutter down -> Shutter up -> Half-press up
    bool ok1 = sendControlDeviceU16(PROP_HALF_PRESS, 2, cancel_flag);
    vTaskDelay(pdMS_TO_TICKS(80));
    bool ok2 = sendControlDeviceU16(PROP_SHUTTER_BTN, 2, cancel_flag);
    vTaskDelay(pdMS_TO_TICKS(100));
    sendControlDeviceU16(PROP_SHUTTER_BTN, 1, cancel_flag);
    sendControlDeviceU16(PROP_HALF_PRESS, 1, cancel_flag);
    return ok1 || ok2;
}

bool SonyPtpClient::fetchPostViewImage(uint8_t *rx_buf, size_t rx_cap, size_t *out_len,
                                       const std::atomic<bool> *cancel_flag)
{
    if (!isConnected()) return false;
    // Request only the resized post-view object (0xFFFFC003), never the multi-MB
    // full-resolution object (0xFFFFC001) which would truncate at 256 KB and stall TCP.
    uint32_t p[1] = {HANDLE_POSTVIEW_2};
    size_t len = 0;
    uint16_t resp = 0;
    if (_transport.transaction(OP_GET_OBJECT, p, 1, nullptr, 0,
                               rx_buf, rx_cap, &len, &resp, cancel_flag) &&
        resp == PTP_RESP_OK && len > 16 && len < rx_cap) {
        if (out_len) *out_len = len;
        return true;
    }
    return false;
}

bool SonyPtpClient::setLiveViewQuality(uint8_t quality_val, const std::atomic<bool> *cancel_flag)
{
    if (!isConnected()) return false;
    uint32_t p[1] = {PROP_LV_QUALITY};
    uint16_t resp = 0;
    const bool tx_ok = _transport.transaction(OP_SDIO_SET_EXT_PROP_VAL, p, 1, &quality_val, 1,
                                              nullptr, 0, nullptr, &resp, cancel_flag);
    ESP_LOGI(TAG, "setLiveViewQuality(0x%02X) -> tx_ok=%d resp=0x%04X",
             static_cast<unsigned>(quality_val), tx_ok ? 1 : 0, static_cast<unsigned>(resp));
    return tx_ok && resp == PTP_RESP_OK;
}

} // namespace alphaview
