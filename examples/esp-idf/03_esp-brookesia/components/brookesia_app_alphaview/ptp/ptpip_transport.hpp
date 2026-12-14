#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace alphaview {

class PtpIpTransport {
public:
    using PairingCallback = void (*)(void *ctx);

    PtpIpTransport(void) = default;
    ~PtpIpTransport(void);

    PtpIpTransport(const PtpIpTransport &) = delete;
    PtpIpTransport &operator=(const PtpIpTransport &) = delete;

    bool connect(const char *ip, uint16_t port,
                 PairingCallback on_pairing_wait, void *cb_ctx,
                 const std::atomic<bool> *cancel_flag,
                 char *err_buf, size_t err_len);

    void disconnect(void);
    bool isConnected(void) const { return _cmd_sock >= 0; }

    /**
     * Execute a PTP-IP Operation transaction on the Command channel.
     * - If send_data != nullptr && send_len > 0: Data-Out phase (e.g., 0x9207 / 0x9205)
     * - Otherwise: Data-In / No-Data phase (e.g., 0x1009 / 0x9209)
     * Returns false on transport/socket error; returns true when Operation_Response is received.
     */
    bool transaction(uint16_t opcode,
                     const uint32_t *params, uint8_t num_params,
                     const uint8_t *send_data, size_t send_len,
                     uint8_t *rx_buf, size_t rx_cap, size_t *out_rx_len,
                     uint16_t *out_resp_code,
                     const std::atomic<bool> *cancel_flag = nullptr);

private:
    int openTcpSocket(const char *ip, uint16_t port, uint32_t timeout_ms,
                      const std::atomic<bool> *cancel_flag);
    bool sendAll(int sock, const uint8_t *data, size_t len);
    bool recvAll(int sock, uint8_t *buf, size_t len, uint32_t timeout_ms,
                 const std::atomic<bool> *cancel_flag);
    bool drainBytes(int sock, size_t len, uint32_t timeout_ms,
                    const std::atomic<bool> *cancel_flag);

    int _cmd_sock = -1;
    int _evt_sock = -1;
    uint32_t _conn_num = 0;
    uint32_t _tx_id = 1;
};

} // namespace alphaview
