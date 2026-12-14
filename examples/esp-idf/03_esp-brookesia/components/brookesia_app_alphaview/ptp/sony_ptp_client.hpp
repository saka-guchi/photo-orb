#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include "ptp/ptpip_transport.hpp"
#include "ptp/sony_prop_parser.hpp"

namespace alphaview {

constexpr uint16_t PTP_RESP_OK            = 0x2001;
constexpr uint16_t PTP_RESP_ACCESS_DENIED = 0x200F;

class SonyPtpClient {
public:
    using PairingCallback = PtpIpTransport::PairingCallback;

    SonyPtpClient(void) = default;
    ~SonyPtpClient(void);

    bool connect(const char *ip,
                 uint8_t *scratch_buf, size_t scratch_cap,
                 CameraOsdState &out_osd,
                 PairingCallback on_pairing_wait, void *cb_ctx,
                 const std::atomic<bool> *cancel_flag,
                 char *err_buf, size_t err_len);

    void disconnect(void);
    bool isConnected(void) const { return _session_open && _transport.isConnected(); }

    bool fetchLiveView(uint8_t *rx_buf, size_t rx_cap, size_t *out_len,
                       uint16_t *out_resp, const std::atomic<bool> *cancel_flag);

    bool pollDeviceProps(bool diff_only, uint8_t *rx_buf, size_t rx_cap,
                         CameraOsdState &state, const std::atomic<bool> *cancel_flag);

    bool triggerShutterRelease(const std::atomic<bool> *cancel_flag);

    bool fetchPostViewImage(uint8_t *rx_buf, size_t rx_cap, size_t *out_len,
                            const std::atomic<bool> *cancel_flag);

    bool setLiveViewQuality(uint8_t quality_val, const std::atomic<bool> *cancel_flag);

private:
    bool sendControlDeviceU16(uint16_t prop_code, uint16_t val,
                              const std::atomic<bool> *cancel_flag);

    PtpIpTransport _transport;
    bool _session_open = false;
};

} // namespace alphaview
