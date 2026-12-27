#include "wifi_manager.h"
#include "wifi_ap.h"
#include "config/config.h"

#include <cstring>

#include "esp_event.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lwip/ip4_addr.h"
#include "nvs_flash.h"

namespace {

SemaphoreHandle_t s_ap_started = nullptr;

void on_wifi_event(void*, esp_event_base_t base, int32_t id, void*) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_AP_START && s_ap_started) {
        xSemaphoreGive(s_ap_started);
    }
}

}  // namespace

WiFiManager::WiFiManager() {
    _apSSID[0] = '\0';
}

bool WiFiManager::setupAP() {
    log_line("=== Starting WiFi AP Setup ===");

    // Both are idempotent-ish: a second init returns ESP_ERR_INVALID_STATE,
    // which just means something already brought them up.
    const esp_err_t netif_err = esp_netif_init();
    if (netif_err != ESP_OK && netif_err != ESP_ERR_INVALID_STATE) {
        log_line("WARN: esp_netif_init failed");
    }
    const esp_err_t loop_err = esp_event_loop_create_default();
    if (loop_err != ESP_OK && loop_err != ESP_ERR_INVALID_STATE) {
        log_line("ERROR: event loop creation failed");
        return false;
    }
    esp_netif_t* ap_netif = esp_netif_create_default_wifi_ap();

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&init_cfg) != ESP_OK) {
        log_line("ERROR: WiFi init failed");
        return false;
    }
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_AP);

    uint8_t mac[6] = {0};
    esp_wifi_get_mac(WIFI_IF_AP, mac);
    log_fmt("AP MAC Address: %02X:%02X:%02X:%02X:%02X:%02X\n",
            mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    // SSID, channel, auth: one implementation, host-tested (settings/wifi_ap.h).
    const uint16_t mac_suffix = (uint16_t)((mac[4] << 8) | mac[5]);
    const sf::ApSettings ap = sf::buildApSettings(WIFI_AP_SSID_PREFIX, mac_suffix, WIFI_AP_PASSWORD);
    std::strncpy(_apSSID, ap.ssid, sizeof(_apSSID) - 1);

    wifi_config_t wifi = {};
    std::strncpy((char*)wifi.ap.ssid, _apSSID, sizeof(wifi.ap.ssid) - 1);
    wifi.ap.ssid_len = (uint8_t)std::strlen(_apSSID);
    wifi.ap.channel = ap.channel;
    wifi.ap.max_connection = ap.max_clients;
    wifi.ap.beacon_interval = 100;
    if (ap.open) {
        wifi.ap.authmode = WIFI_AUTH_OPEN;
    } else {
        // WIFI_AP_PASSWORD: 8..63 chars switches the AP to WPA2-PSK; anything
        // shorter (or absent) stays open rather than booting an AP nobody can
        // join.
        wifi.ap.authmode = WIFI_AUTH_WPA2_PSK;
        std::strncpy((char*)wifi.ap.password, ap.password, sizeof(wifi.ap.password) - 1);
    }

    esp_netif_ip_info_t ip_info = {};
    IP4_ADDR(&ip_info.ip, 192, 168, 4, 1);
    IP4_ADDR(&ip_info.gw, 192, 168, 4, 1);
    IP4_ADDR(&ip_info.netmask, 255, 255, 255, 0);
    esp_netif_dhcps_stop(ap_netif);
    esp_netif_set_ip_info(ap_netif, &ip_info);
    esp_netif_dhcps_start(ap_netif);

    // Wait for WIFI_EVENT_AP_START (3 s budget) instead of the caller sleeping
    // 600 ms and hoping. DHCP and mDNS come next and both need the AP up.
    bool started = false;
    s_ap_started = xSemaphoreCreateBinary();
    esp_event_handler_instance_t inst = nullptr;
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, nullptr, &inst);
    const esp_err_t cfg_err = esp_wifi_set_config(WIFI_IF_AP, &wifi);
    const esp_err_t start_err = (cfg_err == ESP_OK) ? esp_wifi_start() : cfg_err;
    if (start_err == ESP_OK && s_ap_started) {
        started = xSemaphoreTake(s_ap_started, pdMS_TO_TICKS(3000)) == pdTRUE;
    }
    if (inst) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, inst);
    }
    if (s_ap_started) {
        vSemaphoreDelete(s_ap_started);
        s_ap_started = nullptr;
    }
    if (!started) {
        log_line("ERROR: WiFi AP failed to start");
        return false;
    }
    _apUp = true;

    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_protocol(WIFI_IF_AP, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N);

    log_line("=== WiFi AP Started ===");
    log_fmt("SSID: %s (%s)\n", _apSSID, ap.open ? "open" : "WPA2-PSK");
    log_line("IP: 192.168.4.1");
    return true;
}
