#include "orb_sys.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"

namespace orb_sys {

namespace {

constexpr const char *TAG = "OrbWifiSta";
constexpr const char *NVS_NS = "sys_cfg";
constexpr const char *NVS_KEY_SSID_LEGACY = "sta_ssid";
constexpr const char *NVS_KEY_PASS_LEGACY = "sta_pass";
constexpr size_t MAX_SAVED_PROFILES = 4;

constexpr EventBits_t BIT_GOT_IP = BIT0;
constexpr EventBits_t BIT_FAIL   = BIT1;

struct SavedProfile {
    std::string ssid;
    std::string pass;
};

SemaphoreHandle_t s_sta_mutex = nullptr;
EventGroupHandle_t s_evt_group = nullptr;
esp_netif_t *s_sta_netif = nullptr;
esp_event_handler_instance_t s_wifi_inst = nullptr;
esp_event_handler_instance_t s_ip_inst = nullptr;

bool s_sta_inited = false;
bool s_connecting = false;
bool s_connected = false;
int s_retry_cnt = 0;
uint8_t s_last_disc_reason = 0;

char s_connected_ssid[33] = {};
char s_ip_str[20] = {};
char s_gw_str[20] = {};
int8_t s_rssi = -100;

using WifiState = esp_brookesia::systems::phone::StatusBar::WifiState;

void ensureSyncObjects(void)
{
    if (!s_sta_mutex) {
        s_sta_mutex = xSemaphoreCreateMutex();
    }
    if (!s_evt_group) {
        s_evt_group = xEventGroupCreate();
    }
}

WifiState rssiToIcon(int8_t rssi)
{
    if (rssi >= -60) return WifiState::SIGNAL_3;
    if (rssi >= -75) return WifiState::SIGNAL_2;
    return WifiState::SIGNAL_1;
}

void onStaWifiEvent(void *arg, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
            auto *ev = static_cast<wifi_event_sta_disconnected_t *>(event_data);
            s_last_disc_reason = ev ? ev->reason : 0;
            s_connected = false;
            s_ip_str[0] = '\0';
            s_gw_str[0] = '\0';
            if (s_connecting) {
                if (s_retry_cnt < 2) {
                    s_retry_cnt++;
                    esp_wifi_connect();
                } else {
                    s_connecting = false;
                    if (s_evt_group) {
                        xEventGroupSetBits(s_evt_group, BIT_FAIL);
                    }
                }
            } else {
                setWifiStatus(WifiState::DISCONNECTED, "Off (Idle)");
            }
        }
    } else if (base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        auto *ev = static_cast<ip_event_got_ip_t *>(event_data);
        if (ev) {
            std::snprintf(s_ip_str, sizeof(s_ip_str), IPSTR, IP2STR(&ev->ip_info.ip));
            std::snprintf(s_gw_str, sizeof(s_gw_str), IPSTR, IP2STR(&ev->ip_info.gw));
        }
        wifi_ap_record_t ap = {};
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            std::snprintf(s_connected_ssid, sizeof(s_connected_ssid), "%.*s",
                          32, reinterpret_cast<const char *>(ap.ssid));
            s_rssi = ap.rssi;
        }
        s_connected = true;
        s_connecting = false;
        s_retry_cnt = 0;

        char desc[64] = {};
        std::snprintf(desc, sizeof(desc), "STA: %s", s_connected_ssid);
        setWifiStatus(rssiToIcon(s_rssi), desc);

        if (s_evt_group) {
            xEventGroupSetBits(s_evt_group, BIT_GOT_IP);
        }
    }
}

std::vector<SavedProfile> loadProfilesFromNvs(void)
{
    std::vector<SavedProfile> list;
    initNvsOnce();
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return list;
    }

    for (size_t i = 0; i < MAX_SAVED_PROFILES; ++i) {
        char k_ssid[16] = {};
        char k_pass[16] = {};
        std::snprintf(k_ssid, sizeof(k_ssid), "sta_s%u", static_cast<unsigned>(i));
        std::snprintf(k_pass, sizeof(k_pass), "sta_p%u", static_cast<unsigned>(i));

        char ssid_buf[33] = {};
        size_t slen = sizeof(ssid_buf);
        if (nvs_get_str(h, k_ssid, ssid_buf, &slen) == ESP_OK && ssid_buf[0] != '\0') {
            char pass_buf[65] = {};
            size_t plen = sizeof(pass_buf);
            if (nvs_get_str(h, k_pass, pass_buf, &plen) != ESP_OK) {
                pass_buf[0] = '\0';
            }
            list.push_back({ssid_buf, pass_buf});
        }
    }

    // Backward-compat fallback to legacy single-slot keys
    if (list.empty()) {
        char ssid_buf[33] = {};
        size_t slen = sizeof(ssid_buf);
        if (nvs_get_str(h, NVS_KEY_SSID_LEGACY, ssid_buf, &slen) == ESP_OK && ssid_buf[0] != '\0') {
            char pass_buf[65] = {};
            size_t plen = sizeof(pass_buf);
            if (nvs_get_str(h, NVS_KEY_PASS_LEGACY, pass_buf, &plen) != ESP_OK) {
                pass_buf[0] = '\0';
            }
            list.push_back({ssid_buf, pass_buf});
        }
    }

    nvs_close(h);
    return list;
}

bool saveProfilesToNvs(const std::vector<SavedProfile> &list)
{
    initNvsOnce();
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }

    for (size_t i = 0; i < MAX_SAVED_PROFILES; ++i) {
        char k_ssid[16] = {};
        char k_pass[16] = {};
        std::snprintf(k_ssid, sizeof(k_ssid), "sta_s%u", static_cast<unsigned>(i));
        std::snprintf(k_pass, sizeof(k_pass), "sta_p%u", static_cast<unsigned>(i));
        if (i < list.size()) {
            nvs_set_str(h, k_ssid, list[i].ssid.c_str());
            nvs_set_str(h, k_pass, list[i].pass.c_str());
        } else {
            nvs_erase_key(h, k_ssid);
            nvs_erase_key(h, k_pass);
        }
    }

    // Keep legacy keys mirrored with priority #0
    if (!list.empty()) {
        nvs_set_str(h, NVS_KEY_SSID_LEGACY, list[0].ssid.c_str());
        nvs_set_str(h, NVS_KEY_PASS_LEGACY, list[0].pass.c_str());
    } else {
        nvs_erase_key(h, NVS_KEY_SSID_LEGACY);
        nvs_erase_key(h, NVS_KEY_PASS_LEGACY);
    }

    esp_err_t ret = nvs_commit(h);
    nvs_close(h);
    return ret == ESP_OK;
}

bool ensureStaInitedLocked(char *out_err, size_t out_err_size)
{
    if (s_sta_inited) {
        return true;
    }
    initNvsOnce();

    esp_err_t ret = esp_netif_init();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        if (out_err && out_err_size) std::snprintf(out_err, out_err_size, "Netif init failed");
        return false;
    }
    ret = esp_event_loop_create_default();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        if (out_err && out_err_size) std::snprintf(out_err, out_err_size, "Event loop error");
        return false;
    }

    if (!s_sta_netif) {
        s_sta_netif = esp_netif_create_default_wifi_sta();
        if (!s_sta_netif) {
            if (out_err && out_err_size) std::snprintf(out_err, out_err_size, "STA netif error");
            return false;
        }
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ret = esp_wifi_init(&cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_init failed: %s", esp_err_to_name(ret));
        if (out_err && out_err_size) {
            std::snprintf(out_err, out_err_size, ret == ESP_ERR_NO_MEM ? "Wi-Fi out of RAM" : "Wi-Fi init error");
        }
        esp_netif_destroy_default_wifi(s_sta_netif);
        s_sta_netif = nullptr;
        return false;
    }

    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &onStaWifiEvent, nullptr, &s_wifi_inst);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &onStaWifiEvent, nullptr, &s_ip_inst);

    ret = esp_wifi_set_mode(WIFI_MODE_STA);
    if (ret == ESP_OK) {
        ret = esp_wifi_start();
    }
    if (ret == ESP_OK) {
        esp_wifi_set_ps(WIFI_PS_NONE);
    }
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_start(STA) failed: %s", esp_err_to_name(ret));
        if (out_err && out_err_size) std::snprintf(out_err, out_err_size, "Wi-Fi start error");
        if (s_wifi_inst) { esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_wifi_inst); s_wifi_inst = nullptr; }
        if (s_ip_inst)   { esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, s_ip_inst); s_ip_inst = nullptr; }
        esp_wifi_deinit();
        esp_netif_destroy_default_wifi(s_sta_netif);
        s_sta_netif = nullptr;
        return false;
    }

    s_sta_inited = true;
    return true;
}

void teardownStaLocked(bool reset_status)
{
    s_connecting = false;
    s_connected = false;
    s_connected_ssid[0] = '\0';
    s_ip_str[0] = '\0';
    s_gw_str[0] = '\0';
    s_rssi = -100;

    if (s_sta_inited) {
        esp_wifi_disconnect();
        esp_wifi_stop();
    }
    if (s_wifi_inst) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_wifi_inst);
        s_wifi_inst = nullptr;
    }
    if (s_ip_inst) {
        esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, s_ip_inst);
        s_ip_inst = nullptr;
    }
    if (s_sta_inited) {
        esp_wifi_deinit();
        s_sta_inited = false;
    }
    if (s_sta_netif) {
        esp_netif_destroy_default_wifi(s_sta_netif);
        s_sta_netif = nullptr;
    }
    if (reset_status) {
        setWifiStatus(WifiState::DISCONNECTED, "Off (Idle)");
    }
}

void autoConnectTask(void *arg)
{
    (void)arg;
    // Let boot UI & launcher settle before starting radio
    vTaskDelay(pdMS_TO_TICKS(2500));

    // Skip if AP transfer mode or STA is already active
    char desc[64] = {};
    getWifiDescription(desc, sizeof(desc));
    if (std::strncmp(desc, "AP:", 3) == 0) {
        vTaskDelete(nullptr);
        return;
    }

    if (!loadProfilesFromNvs().empty()) {
        ESP_LOGI(TAG, "Auto-connecting to saved Wi-Fi profile...");
        wifiStaConnectSaved(12000, nullptr, 0);
    }
    vTaskDelete(nullptr);
}

} // namespace

WifiStaInfo getWifiStaInfo(void)
{
    ensureSyncObjects();
    WifiStaInfo info = {};
    auto profiles = loadProfilesFromNvs();
    if (!profiles.empty()) {
        info.has_saved = true;
        std::snprintf(info.saved_ssid, sizeof(info.saved_ssid), "%s", profiles[0].ssid.c_str());
    }

    if (xSemaphoreTake(s_sta_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        info.connected = s_connected;
        if (s_connected) {
            std::snprintf(info.connected_ssid, sizeof(info.connected_ssid), "%s", s_connected_ssid);
            std::snprintf(info.ip_str, sizeof(info.ip_str), "%s", s_ip_str);
            std::snprintf(info.gw_str, sizeof(info.gw_str), "%s", s_gw_str);
            info.rssi = s_rssi;
        }
        xSemaphoreGive(s_sta_mutex);
    }
    return info;
}

bool wifiStaSaveCredentials(const char *ssid, const char *password)
{
    if (!ssid || ssid[0] == '\0') {
        return false;
    }
    std::vector<SavedProfile> list = loadProfilesFromNvs();
    list.erase(
        std::remove_if(list.begin(), list.end(), [&](const SavedProfile &p) {
            return p.ssid == ssid;
        }),
        list.end());
    list.insert(list.begin(), {ssid, password ? password : ""});
    if (list.size() > MAX_SAVED_PROFILES) {
        list.resize(MAX_SAVED_PROFILES);
    }
    return saveProfilesToNvs(list);
}

bool wifiStaGetSavedPassword(const char *ssid, char *pass_buf, size_t pass_buf_size)
{
    if (pass_buf && pass_buf_size > 0) pass_buf[0] = '\0';
    if (!ssid || ssid[0] == '\0') return false;
    auto list = loadProfilesFromNvs();
    for (const auto &p : list) {
        if (p.ssid == ssid) {
            if (pass_buf && pass_buf_size > 0) {
                std::snprintf(pass_buf, pass_buf_size, "%s", p.pass.c_str());
            }
            return true;
        }
    }
    return false;
}

void wifiStaClearCredentials(void)
{
    saveProfilesToNvs({});
}

void wifiStaStartAutoConnect(void)
{
    if (!loadProfilesFromNvs().empty()) {
        xTaskCreate(autoConnectTask, "orb_wifi_auto", 4096, nullptr, 2, nullptr);
    }
}

bool wifiStaScan(WifiApEntry *out_list, size_t max_entries, size_t *out_count)
{
    if (out_count) *out_count = 0;
    if (!out_list || max_entries == 0) {
        return false;
    }
    ensureSyncObjects();
    xSemaphoreTake(s_sta_mutex, portMAX_DELAY);

    const bool was_connected = s_connected;
    if (!ensureStaInitedLocked(nullptr, 0)) {
        xSemaphoreGive(s_sta_mutex);
        return false;
    }

    wifi_scan_config_t scfg = {};
    scfg.show_hidden = false;
    scfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    scfg.scan_time.active.min = 80;
    scfg.scan_time.active.max = 200;

    esp_err_t ret = esp_wifi_scan_start(&scfg, true);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_scan_start failed: %s", esp_err_to_name(ret));
        if (!was_connected) {
            teardownStaLocked(true);
        }
        xSemaphoreGive(s_sta_mutex);
        return false;
    }

    uint16_t ap_num = 0;
    esp_wifi_scan_get_ap_num(&ap_num);
    if (ap_num > 24) ap_num = 24;

    std::vector<wifi_ap_record_t> recs(ap_num);
    if (ap_num > 0) {
        esp_wifi_scan_get_ap_records(&ap_num, recs.data());
    }

    // Deduplicate by SSID keeping strongest RSSI
    std::vector<WifiApEntry> dedup;
    dedup.reserve(ap_num);
    for (uint16_t i = 0; i < ap_num; ++i) {
        const char *raw = reinterpret_cast<const char *>(recs[i].ssid);
        if (raw[0] == '\0') continue;
        char sbuf[33] = {};
        std::snprintf(sbuf, sizeof(sbuf), "%.*s", 32, raw);
        bool found = false;
        for (auto &e : dedup) {
            if (std::strcmp(e.ssid, sbuf) == 0) {
                if (recs[i].rssi > e.rssi) {
                    e.rssi = recs[i].rssi;
                    e.open = (recs[i].authmode == WIFI_AUTH_OPEN);
                }
                found = true;
                break;
            }
        }
        if (!found) {
            WifiApEntry e = {};
            std::snprintf(e.ssid, sizeof(e.ssid), "%s", sbuf);
            e.rssi = recs[i].rssi;
            e.open = (recs[i].authmode == WIFI_AUTH_OPEN);
            dedup.push_back(e);
            if (std::strncmp(sbuf, "DIRECT-", 7) == 0) {
                ESP_LOGI(TAG, "Scan DIRECT AP '%s': ch=%u rssi=%d auth=%d pair=%d grp=%d",
                         sbuf, static_cast<unsigned>(recs[i].primary), static_cast<int>(recs[i].rssi),
                         static_cast<int>(recs[i].authmode), static_cast<int>(recs[i].pairwise_cipher),
                         static_cast<int>(recs[i].group_cipher));
            }
        }
    }

    std::sort(dedup.begin(), dedup.end(), [](const WifiApEntry &a, const WifiApEntry &b) {
        return a.rssi > b.rssi;
    });

    const size_t n = std::min(max_entries, dedup.size());
    for (size_t i = 0; i < n; ++i) {
        out_list[i] = dedup[i];
    }
    if (out_count) *out_count = n;

    if (!was_connected) {
        teardownStaLocked(true);
    }
    xSemaphoreGive(s_sta_mutex);
    return true;
}

bool wifiStaConnect(const char *ssid, const char *password, uint32_t timeout_ms,
                    char *out_err, size_t out_err_size)
{
    if (out_err && out_err_size) out_err[0] = '\0';
    if (!ssid || ssid[0] == '\0') {
        if (out_err && out_err_size) std::snprintf(out_err, out_err_size, "Empty SSID");
        return false;
    }

    ensureSyncObjects();
    xSemaphoreTake(s_sta_mutex, portMAX_DELAY);

    // If already connected to this exact SSID, reuse connection
    if (s_sta_inited && s_connected && std::strcmp(s_connected_ssid, ssid) == 0) {
        xSemaphoreGive(s_sta_mutex);
        return true;
    }

    if (!ensureStaInitedLocked(out_err, out_err_size)) {
        xSemaphoreGive(s_sta_mutex);
        return false;
    }

    if (s_connected) {
        s_connecting = false;
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    const bool has_pass = (password && password[0] != '\0');
    const int max_passes = has_pass ? 2 : 1;

    for (int pass = 0; pass < max_passes; ++pass) {
        wifi_config_t wcfg = {};
        std::snprintf(reinterpret_cast<char *>(wcfg.sta.ssid), sizeof(wcfg.sta.ssid), "%s", ssid);
        if (has_pass) {
            std::snprintf(reinterpret_cast<char *>(wcfg.sta.password), sizeof(wcfg.sta.password), "%s", password);
            if (pass == 0) {
                // Pass 0: Legacy WPA2-PSK (no PMF) — highest compatibility with Sony Wi-Fi Direct APs
                wcfg.sta.threshold.authmode = WIFI_AUTH_WPA_PSK;
                wcfg.sta.pmf_cfg.capable = false;
                wcfg.sta.pmf_cfg.required = false;
            } else {
                // Pass 1: WPA2/WPA3-SAE (H2E + PMF capable) for modern WPA3-only routers/cameras
                wcfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
                wcfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
                wcfg.sta.pmf_cfg.capable = true;
                wcfg.sta.pmf_cfg.required = false;
            }
        } else {
            wcfg.sta.threshold.authmode = WIFI_AUTH_OPEN;
            wcfg.sta.pmf_cfg.capable = false;
            wcfg.sta.pmf_cfg.required = false;
        }

        esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT20);
        esp_wifi_set_ps(WIFI_PS_NONE);
        ESP_LOGI(TAG, "Connecting STA ssid='%s' pass_len=%u pass=%d",
                 ssid, static_cast<unsigned>(has_pass ? std::strlen(password) : 0), pass);
        esp_err_t ret = esp_wifi_set_config(WIFI_IF_STA, &wcfg);
        if (ret != ESP_OK) {
            if (out_err && out_err_size) std::snprintf(out_err, out_err_size, "Wi-Fi config error");
            teardownStaLocked(true);
            xSemaphoreGive(s_sta_mutex);
            return false;
        }

        xEventGroupClearBits(s_evt_group, BIT_GOT_IP | BIT_FAIL);
        s_retry_cnt = 0;
        s_last_disc_reason = 0;
        s_connecting = true;
        std::snprintf(s_connected_ssid, sizeof(s_connected_ssid), "%s", ssid);

        ret = esp_wifi_connect();
        if (ret != ESP_OK) {
            s_connecting = false;
            if (out_err && out_err_size) std::snprintf(out_err, out_err_size, "Connect start failed");
            teardownStaLocked(true);
            xSemaphoreGive(s_sta_mutex);
            return false;
        }

        EventBits_t bits = xEventGroupWaitBits(
            s_evt_group, BIT_GOT_IP | BIT_FAIL, pdTRUE, pdFALSE, pdMS_TO_TICKS(timeout_ms));

        if (bits & BIT_GOT_IP) {
            ESP_LOGI(TAG, "Connected to %s (pass=%d, IP=%s, RSSI=%d)", s_connected_ssid, pass, s_ip_str, s_rssi);
            xSemaphoreGive(s_sta_mutex);
            return true;
        }

        s_connecting = false;
        ESP_LOGW(TAG, "Wi-Fi pass %d failed for %s (reason=%u)", pass, ssid, static_cast<unsigned>(s_last_disc_reason));
        if (s_last_disc_reason == WIFI_REASON_NO_AP_FOUND) {
            break; // AP not visible; no need for pass 1
        }
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    if (out_err && out_err_size) {
        if (s_last_disc_reason == WIFI_REASON_AUTH_FAIL ||
            s_last_disc_reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
            s_last_disc_reason == WIFI_REASON_HANDSHAKE_TIMEOUT) {
            std::snprintf(out_err, out_err_size, "Auth failed (r=%u)", static_cast<unsigned>(s_last_disc_reason));
        } else if (s_last_disc_reason == WIFI_REASON_NO_AP_FOUND) {
            std::snprintf(out_err, out_err_size, "AP not found");
        } else {
            std::snprintf(out_err, out_err_size, "Wi-Fi err (r=%u)", static_cast<unsigned>(s_last_disc_reason));
        }
    }
    ESP_LOGW(TAG, "Failed to connect to %s (reason=%u)", ssid, static_cast<unsigned>(s_last_disc_reason));
    teardownStaLocked(true);
    xSemaphoreGive(s_sta_mutex);
    return false;
}

bool wifiStaConnectSaved(uint32_t timeout_ms, char *out_err, size_t out_err_size)
{
    auto profiles = loadProfilesFromNvs();
    if (profiles.empty()) {
        if (out_err && out_err_size) std::snprintf(out_err, out_err_size, "No saved Wi-Fi");
        return false;
    }

    // If multiple profiles exist, scan first to pick the highest-priority visible SSID
    if (profiles.size() > 1) {
        WifiApEntry scanned[16] = {};
        size_t sc_cnt = 0;
        if (wifiStaScan(scanned, 16, &sc_cnt) && sc_cnt > 0) {
            for (const auto &p : profiles) {
                for (size_t i = 0; i < sc_cnt; ++i) {
                    if (p.ssid == scanned[i].ssid) {
                        if (wifiStaConnect(p.ssid.c_str(), p.pass.c_str(), timeout_ms, out_err, out_err_size)) {
                            wifiStaSaveCredentials(p.ssid.c_str(), p.pass.c_str()); // Promote to top priority
                            return true;
                        }
                    }
                }
            }
        }
    }

    // Fallback: try highest-priority profile directly
    if (wifiStaConnect(profiles[0].ssid.c_str(), profiles[0].pass.c_str(), timeout_ms, out_err, out_err_size)) {
        return true;
    }
    return false;
}

void wifiStaDisconnect(void)
{
    ensureSyncObjects();
    xSemaphoreTake(s_sta_mutex, portMAX_DELAY);
    if (s_sta_inited || s_sta_netif) {
        teardownStaLocked(true);
        ESP_LOGI(TAG, "Wi-Fi STA disconnected and released");
    }
    xSemaphoreGive(s_sta_mutex);
}

} // namespace orb_sys
