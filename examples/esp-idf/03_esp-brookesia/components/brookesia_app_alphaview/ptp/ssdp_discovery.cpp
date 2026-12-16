#include "ptp/ssdp_discovery.hpp"

#include <cctype>
#include <cstdio>
#include <cstring>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

namespace alphaview {

namespace {

constexpr const char *TAG = "AvSsdp";

bool extractHostFromLocation(const char *resp, char *out_ip, size_t out_ip_len)
{
    // Case-insensitive search for "location:"
    const char *p = resp;
    while (*p) {
        if ((p[0] == 'L' || p[0] == 'l') &&
            strncasecmp(p, "location:", 9) == 0) {
            p += 9;
            while (*p == ' ' || *p == '\t') ++p;
            const char *http = strstr(p, "://");
            if (!http) return false;
            const char *host = http + 3;
            size_t i = 0;
            while (host[i] && host[i] != ':' && host[i] != '/' &&
                   host[i] != '\r' && host[i] != '\n' && i + 1 < out_ip_len) {
                out_ip[i] = host[i];
                ++i;
            }
            out_ip[i] = '\0';
            return i >= 7;
        }
        while (*p && *p != '\n') ++p;
        if (*p == '\n') ++p;
    }
    return false;
}

} // namespace

bool discoverSonyCameraIp(char *out_ip, size_t out_ip_len, uint32_t timeout_ms,
                          const std::atomic<bool> *cancel_flag)
{
    if (!out_ip || out_ip_len < 16) {
        return false;
    }
    out_ip[0] = '\0';

    int sock = lwip_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGW(TAG, "UDP socket failed");
        return false;
    }

    int reuse = 1;
    lwip_setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    struct timeval tv = {};
    tv.tv_sec = 0;
    tv.tv_usec = 250000; // 250ms poll slices for responsive cancel
    lwip_setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in mcast = {};
    mcast.sin_family = AF_INET;
    mcast.sin_port = htons(1900);
    mcast.sin_addr.s_addr = inet_addr("239.255.255.250");

    static constexpr const char *MSEARCH =
        "M-SEARCH * HTTP/1.1\r\n"
        "HOST: 239.255.255.250:1900\r\n"
        "MAN: \"ssdp:discover\"\r\n"
        "MX: 2\r\n"
        "ST: urn:schemas-sony-com:service:DigitalImaging:1\r\n"
        "\r\n";

    // Send two M-SEARCH probes for UDP reliability
    lwip_sendto(sock, MSEARCH, std::strlen(MSEARCH), 0,
                reinterpret_cast<struct sockaddr *>(&mcast), sizeof(mcast));

    const int64_t t_start = esp_timer_get_time();
    bool second_sent = false;
    constexpr size_t RX_CAP = 768;
    char *rx = static_cast<char *>(heap_caps_malloc(RX_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!rx) {
        lwip_close(sock);
        return false;
    }

    while (true) {
        if (cancel_flag && cancel_flag->load()) {
            break;
        }
        const int64_t elapsed_ms = (esp_timer_get_time() - t_start) / 1000;
        if (elapsed_ms >= static_cast<int64_t>(timeout_ms)) {
            break;
        }
        if (!second_sent && elapsed_ms >= 600) {
            second_sent = true;
            lwip_sendto(sock, MSEARCH, std::strlen(MSEARCH), 0,
                        reinterpret_cast<struct sockaddr *>(&mcast), sizeof(mcast));
        }

        struct sockaddr_in from = {};
        socklen_t from_len = sizeof(from);
        int n = lwip_recvfrom(sock, rx, RX_CAP - 1, 0,
                              reinterpret_cast<struct sockaddr *>(&from), &from_len);
        if (n > 0) {
            rx[n] = '\0';
            if (std::strstr(rx, "schemas-sony-com") != nullptr ||
                std::strstr(rx, "DigitalImaging") != nullptr ||
                std::strstr(rx, "Sony") != nullptr) {
                if (!extractHostFromLocation(rx, out_ip, out_ip_len)) {
                    inet_ntoa_r(from.sin_addr, out_ip, out_ip_len);
                }
                ESP_LOGI(TAG, "Discovered Sony camera at %s", out_ip);
                heap_caps_free(rx);
                lwip_close(sock);
                return true;
            }
        }
    }

    heap_caps_free(rx);
    lwip_close(sock);
    return false;
}

} // namespace alphaview
