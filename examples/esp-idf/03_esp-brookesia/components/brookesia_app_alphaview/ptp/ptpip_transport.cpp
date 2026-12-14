#include "ptp/ptpip_transport.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

namespace alphaview {

namespace {

constexpr const char *TAG = "AvPtpIp";

constexpr uint32_t PKT_INIT_CMD_REQ  = 1;
constexpr uint32_t PKT_INIT_CMD_ACK  = 2;
constexpr uint32_t PKT_INIT_EVT_REQ  = 3;
constexpr uint32_t PKT_INIT_EVT_ACK  = 4;
constexpr uint32_t PKT_INIT_FAIL     = 5;
constexpr uint32_t PKT_OP_REQ        = 6;
constexpr uint32_t PKT_OP_RESP       = 7;
constexpr uint32_t PKT_START_DATA    = 9;
constexpr uint32_t PKT_DATA          = 10;
constexpr uint32_t PKT_END_DATA      = 12;
constexpr uint32_t PKT_PROBE_REQ     = 13;
constexpr uint32_t PKT_PROBE_RESP    = 14;

// Fixed deterministic GUID so α9III remembers pairing across reboots
constexpr uint8_t INITIATOR_GUID[16] = {
    0x41, 0x6C, 0x70, 0x68, 0x61, 0x56, 0x69, 0x65,
    0x77, 0x4F, 0x72, 0x62, 0x30, 0x30, 0x30, 0x31,
};

void writeU16LE(uint8_t *p, uint16_t v)
{
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

void writeU32LE(uint8_t *p, uint32_t v)
{
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

uint16_t readU16LE(const uint8_t *p)
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readU32LE(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

} // namespace

PtpIpTransport::~PtpIpTransport(void)
{
    disconnect();
}

void PtpIpTransport::disconnect(void)
{
    if (_evt_sock >= 0) {
        lwip_shutdown(_evt_sock, SHUT_RDWR);
        lwip_close(_evt_sock);
        _evt_sock = -1;
    }
    if (_cmd_sock >= 0) {
        lwip_shutdown(_cmd_sock, SHUT_RDWR);
        lwip_close(_cmd_sock);
        _cmd_sock = -1;
    }
    _conn_num = 0;
}

int PtpIpTransport::openTcpSocket(const char *ip, uint16_t port, uint32_t timeout_ms,
                                  const std::atomic<bool> *cancel_flag)
{
    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_aton(ip, &addr.sin_addr) == 0) {
        return -1;
    }

    int sock = lwip_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock < 0) {
        return -1;
    }

    // Non-blocking connect with select() timeout so cancel works immediately
    int flags = lwip_fcntl(sock, F_GETFL, 0);
    lwip_fcntl(sock, F_SETFL, flags | O_NONBLOCK);

    int rc = lwip_connect(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr));
    if (rc < 0 && errno != EINPROGRESS) {
        lwip_close(sock);
        return -1;
    }

    if (rc < 0) {
        const int64_t t_start = esp_timer_get_time();
        bool connected = false;
        while (!connected) {
            if (cancel_flag && cancel_flag->load()) {
                lwip_close(sock);
                return -1;
            }
            const int64_t elapsed_ms = (esp_timer_get_time() - t_start) / 1000;
            if (elapsed_ms >= static_cast<int64_t>(timeout_ms)) {
                lwip_close(sock);
                return -1;
            }
            fd_set wfds;
            FD_ZERO(&wfds);
            FD_SET(sock, &wfds);
            struct timeval tv = {.tv_sec = 0, .tv_usec = 200000};
            int sel = lwip_select(sock + 1, nullptr, &wfds, nullptr, &tv);
            if (sel > 0) {
                int so_err = 0;
                socklen_t elen = sizeof(so_err);
                lwip_getsockopt(sock, SOL_SOCKET, SO_ERROR, &so_err, &elen);
                if (so_err != 0) {
                    lwip_close(sock);
                    return -1;
                }
                connected = true;
            } else if (sel < 0) {
                lwip_close(sock);
                return -1;
            }
        }
    }

    // Restore blocking mode with timeouts + TCP_NODELAY
    lwip_fcntl(sock, F_SETFL, flags);
    int nodelay = 1;
    lwip_setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
    struct timeval tv = {.tv_sec = 0, .tv_usec = 500000};
    lwip_setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    struct timeval stv = {.tv_sec = 2, .tv_usec = 0};
    lwip_setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &stv, sizeof(stv));
    return sock;
}

bool PtpIpTransport::sendAll(int sock, const uint8_t *data, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        int n = lwip_send(sock, data + sent, len - sent, 0);
        if (n <= 0) {
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool PtpIpTransport::recvAll(int sock, uint8_t *buf, size_t len, uint32_t timeout_ms,
                             const std::atomic<bool> *cancel_flag)
{
    const int64_t t_start = esp_timer_get_time();
    size_t got = 0;
    while (got < len) {
        if (cancel_flag && cancel_flag->load()) {
            return false;
        }
        int n = lwip_recv(sock, buf + got, len - got, 0);
        if (n > 0) {
            got += static_cast<size_t>(n);
            continue;
        }
        if (n == 0) {
            return false; // Peer closed
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            const int64_t elapsed_ms = (esp_timer_get_time() - t_start) / 1000;
            if (elapsed_ms >= static_cast<int64_t>(timeout_ms)) {
                return false;
            }
            continue;
        }
        return false;
    }
    return true;
}

bool PtpIpTransport::drainBytes(int sock, size_t len, uint32_t timeout_ms,
                                const std::atomic<bool> *cancel_flag)
{
    uint8_t tmp[256];
    size_t rem = len;
    while (rem > 0) {
        const size_t chunk = (rem > sizeof(tmp)) ? sizeof(tmp) : rem;
        if (!recvAll(sock, tmp, chunk, timeout_ms, cancel_flag)) {
            return false;
        }
        rem -= chunk;
    }
    return true;
}

bool PtpIpTransport::connect(const char *ip, uint16_t port,
                             PairingCallback on_pairing_wait, void *cb_ctx,
                             const std::atomic<bool> *cancel_flag,
                             char *err_buf, size_t err_len)
{
    disconnect();
    if (!ip || ip[0] == '\0') {
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "No camera IP");
        return false;
    }

    _cmd_sock = openTcpSocket(ip, port, 3000, cancel_flag);
    if (_cmd_sock < 0) {
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "TCP %s:%u failed", ip, port);
        return false;
    }

    // Build Init_Command_Request: 8B hdr + 16B GUID + UTF-16LE("AlphaView\0" = 20B) + 4B version = 48B
    static constexpr const char *NAME = "AlphaView";
    constexpr size_t NAME_CHARS = 10; // includes NUL
    constexpr size_t PKT_LEN = 8 + 16 + NAME_CHARS * 2 + 4;
    uint8_t req[PKT_LEN] = {};
    writeU32LE(req + 0, PKT_LEN);
    writeU32LE(req + 4, PKT_INIT_CMD_REQ);
    std::memcpy(req + 8, INITIATOR_GUID, 16);
    for (size_t i = 0; i < NAME_CHARS; ++i) {
        writeU16LE(req + 24 + i * 2, static_cast<uint16_t>(NAME[i]));
    }
    writeU32LE(req + 24 + NAME_CHARS * 2, 0x00010000U);

    if (!sendAll(_cmd_sock, req, sizeof(req))) {
        disconnect();
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "InitCmd send error");
        return false;
    }

    if (on_pairing_wait) {
        on_pairing_wait(cb_ctx);
    }

    // Wait up to 20s for Init_Command_Ack (allows user to tap OK on camera for pairing)
    uint8_t hdr[8] = {};
    if (!recvAll(_cmd_sock, hdr, sizeof(hdr), 20000, cancel_flag)) {
        disconnect();
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "Camera ack timeout");
        return false;
    }

    const uint32_t ack_len = readU32LE(hdr + 0);
    const uint32_t ack_type = readU32LE(hdr + 4);
    if (ack_len < 8 || ack_len > 1024) {
        disconnect();
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "Bad InitAck len");
        return false;
    }

    const size_t body_len = ack_len - 8;
    uint8_t body[256] = {};
    const size_t read_body = (body_len < sizeof(body)) ? body_len : sizeof(body);
    if (read_body > 0 && !recvAll(_cmd_sock, body, read_body, 3000, cancel_flag)) {
        disconnect();
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "InitAck body error");
        return false;
    }
    if (body_len > read_body && !drainBytes(_cmd_sock, body_len - read_body, 2000, cancel_flag)) {
        disconnect();
        return false;
    }

    if (ack_type == PKT_INIT_FAIL) {
        const uint32_t reason = (read_body >= 4) ? readU32LE(body) : 0;
        disconnect();
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "Camera rejected (0x%X)", static_cast<unsigned>(reason));
        return false;
    }
    if (ack_type != PKT_INIT_CMD_ACK || read_body < 4) {
        disconnect();
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "Unexpected ack type %u", static_cast<unsigned>(ack_type));
        return false;
    }

    _conn_num = readU32LE(body + 0);
    ESP_LOGI(TAG, "Init_Command_Ack OK (conn=%u)", static_cast<unsigned>(_conn_num));

    // Open Event channel
    _evt_sock = openTcpSocket(ip, port, 3000, cancel_flag);
    if (_evt_sock < 0) {
        disconnect();
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "Event TCP failed");
        return false;
    }

    uint8_t evt_req[12] = {};
    writeU32LE(evt_req + 0, 12);
    writeU32LE(evt_req + 4, PKT_INIT_EVT_REQ);
    writeU32LE(evt_req + 8, _conn_num);
    if (!sendAll(_evt_sock, evt_req, sizeof(evt_req))) {
        disconnect();
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "InitEvt send failed");
        return false;
    }

    uint8_t evt_hdr[8] = {};
    if (!recvAll(_evt_sock, evt_hdr, sizeof(evt_hdr), 3000, cancel_flag)) {
        disconnect();
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "InitEvt ack timeout");
        return false;
    }
    const uint32_t evt_len = readU32LE(evt_hdr + 0);
    const uint32_t evt_type = readU32LE(evt_hdr + 4);
    if (evt_len > 8) {
        drainBytes(_evt_sock, evt_len - 8, 1000, cancel_flag);
    }
    if (evt_type != PKT_INIT_EVT_ACK) {
        disconnect();
        if (err_buf && err_len) std::snprintf(err_buf, err_len, "InitEvt rejected");
        return false;
    }

    _tx_id = 1;
    ESP_LOGI(TAG, "PTP-IP Command+Event channels ready");
    return true;
}

bool PtpIpTransport::transaction(uint16_t opcode,
                                 const uint32_t *params, uint8_t num_params,
                                 const uint8_t *send_data, size_t send_len,
                                 uint8_t *rx_buf, size_t rx_cap, size_t *out_rx_len,
                                 uint16_t *out_resp_code,
                                 const std::atomic<bool> *cancel_flag)
{
    if (_cmd_sock < 0 || num_params > 5) {
        return false;
    }
    if (out_rx_len) *out_rx_len = 0;
    if (out_resp_code) *out_resp_code = 0;

    const uint32_t tx_id = _tx_id++;
    const bool has_out = (send_data != nullptr && send_len > 0);

    // Operation_Request: 8B hdr + 4B data_phase + 2B opcode + 4B tx_id + 4*num_params
    uint8_t op_pkt[8 + 4 + 2 + 4 + 20] = {};
    const uint32_t op_len = static_cast<uint32_t>(18 + num_params * 4);
    writeU32LE(op_pkt + 0, op_len);
    writeU32LE(op_pkt + 4, PKT_OP_REQ);
    writeU32LE(op_pkt + 8, has_out ? 2U : 1U);
    writeU16LE(op_pkt + 12, opcode);
    writeU32LE(op_pkt + 14, tx_id);
    for (uint8_t i = 0; i < num_params; ++i) {
        writeU32LE(op_pkt + 18 + i * 4, params[i]);
    }

    if (!sendAll(_cmd_sock, op_pkt, op_len)) {
        return false;
    }

    if (has_out) {
        // Start_Data_Packet (20B)
        uint8_t sd[20] = {};
        writeU32LE(sd + 0, 20);
        writeU32LE(sd + 4, PKT_START_DATA);
        writeU32LE(sd + 8, tx_id);
        writeU32LE(sd + 12, static_cast<uint32_t>(send_len));
        writeU32LE(sd + 16, 0);
        if (!sendAll(_cmd_sock, sd, sizeof(sd))) {
            return false;
        }
        // End_Data_Packet (12B hdr + payload)
        uint8_t ed_hdr[12] = {};
        writeU32LE(ed_hdr + 0, static_cast<uint32_t>(12 + send_len));
        writeU32LE(ed_hdr + 4, PKT_END_DATA);
        writeU32LE(ed_hdr + 8, tx_id);
        if (!sendAll(_cmd_sock, ed_hdr, sizeof(ed_hdr)) ||
            !sendAll(_cmd_sock, send_data, send_len)) {
            return false;
        }
    }

    // Receive response packets until Operation_Response (type == 7)
    size_t rx_written = 0;
    while (true) {
        uint8_t hdr[8] = {};
        if (!recvAll(_cmd_sock, hdr, sizeof(hdr), 2500, cancel_flag)) {
            return false;
        }
        const uint32_t pkt_len = readU32LE(hdr + 0);
        const uint32_t pkt_type = readU32LE(hdr + 4);
        if (pkt_len < 8) {
            return false;
        }
        const size_t body_len = pkt_len - 8;

        if (pkt_type == PKT_START_DATA) {
            if (!drainBytes(_cmd_sock, body_len, 1500, cancel_flag)) {
                return false;
            }
        } else if (pkt_type == PKT_DATA || pkt_type == PKT_END_DATA) {
            if (body_len < 4) {
                return false;
            }
            uint8_t tid_buf[4] = {};
            if (!recvAll(_cmd_sock, tid_buf, 4, 1500, cancel_flag)) {
                return false;
            }
            const size_t payload_len = body_len - 4;
            if (payload_len > 0) {
                if (rx_buf && rx_written < rx_cap) {
                    const size_t space = rx_cap - rx_written;
                    const size_t to_copy = (payload_len <= space) ? payload_len : space;
                    if (!recvAll(_cmd_sock, rx_buf + rx_written, to_copy, 2500, cancel_flag)) {
                        return false;
                    }
                    rx_written += to_copy;
                    if (payload_len > to_copy) {
                        if (!drainBytes(_cmd_sock, payload_len - to_copy, 2000, cancel_flag)) {
                            return false;
                        }
                    }
                } else {
                    if (!drainBytes(_cmd_sock, payload_len, 2000, cancel_flag)) {
                        return false;
                    }
                }
            }
        } else if (pkt_type == PKT_OP_RESP) {
            if (body_len < 6) {
                return false;
            }
            uint8_t resp_hdr[6] = {};
            if (!recvAll(_cmd_sock, resp_hdr, 6, 1500, cancel_flag)) {
                return false;
            }
            if (out_resp_code) {
                *out_resp_code = readU16LE(resp_hdr + 0);
            }
            if (body_len > 6) {
                if (!drainBytes(_cmd_sock, body_len - 6, 1500, cancel_flag)) {
                    return false;
                }
            }
            if (out_rx_len) {
                *out_rx_len = rx_written;
            }
            return true;
        } else if (pkt_type == PKT_PROBE_REQ) {
            if (body_len > 0) drainBytes(_cmd_sock, body_len, 500, cancel_flag);
            uint8_t pong[8] = {};
            writeU32LE(pong + 0, 8);
            writeU32LE(pong + 4, PKT_PROBE_RESP);
            sendAll(_cmd_sock, pong, sizeof(pong));
        } else {
            if (body_len > 0 && !drainBytes(_cmd_sock, body_len, 1500, cancel_flag)) {
                return false;
            }
        }
    }
}

} // namespace alphaview
