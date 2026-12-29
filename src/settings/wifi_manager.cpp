#include "settings/wifi_manager.h"

#include <cstring>

#include "config/config.h"
#include "esp_event.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "platform/hal.h"
#include "settings/wifi_ap.h"

namespace {

// Logs the step that failed. Every call here used to have its result ignored
// except two, so a half-configured AP looked exactly like a working one.
bool ok(esp_err_t err, const char* step) {
    if (err == ESP_OK) return true;
    log_fmt("ERROR: Wi-Fi %s failed: %s\n", step, esp_err_to_name(err));
    return false;
}

void onApStart(void* semaphore, esp_event_base_t, int32_t, void*) {
    xSemaphoreGive(static_cast<SemaphoreHandle_t>(semaphore));
}

// Waits for WIFI_EVENT_AP_START instead of sleeping and hoping: DHCP and mDNS
// come next and both need the AP up.
bool startAndWait() {
    SemaphoreHandle_t started = xSemaphoreCreateBinary();
    if (!started) return false;
    esp_event_handler_instance_t handler = nullptr;
    esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_AP_START, onApStart, started, &handler);
    const bool up = ok(esp_wifi_start(), "start") &&
                    xSemaphoreTake(started, pdMS_TO_TICKS(WIFI_AP_START_MS)) == pdTRUE;
    if (handler) esp_event_handler_instance_unregister(WIFI_EVENT, WIFI_EVENT_AP_START, handler);
    vSemaphoreDelete(started);
    return up;
}

}  // namespace

bool wifi_manager::startAccessPoint() {
    const esp_err_t loop_err = esp_event_loop_create_default();
    if (!ok(esp_netif_init(), "netif init")) return false;
    // INVALID_STATE: something else already created the default loop.
    if (loop_err != ESP_ERR_INVALID_STATE && !ok(loop_err, "event loop")) return false;
    if (!esp_netif_create_default_wifi_ap()) return ok(ESP_ERR_NO_MEM, "AP interface");
    // The default AP netif is already 192.168.4.1/24 with a DHCP server.

    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (!ok(esp_wifi_init(&init), "init") ||
        !ok(esp_wifi_set_storage(WIFI_STORAGE_RAM), "storage") ||
        !ok(esp_wifi_set_mode(WIFI_MODE_AP), "mode")) {
        return false;
    }

    uint8_t mac[6] = {0};
    esp_wifi_get_mac(WIFI_IF_AP, mac);
    const uint16_t suffix = (uint16_t)((mac[4] << 8) | mac[5]);
    const sf::ApSettings ap = sf::buildApSettings(WIFI_AP_SSID_PREFIX, suffix, WIFI_AP_PASSWORD);

    wifi_config_t cfg = {};
    cfg.ap.ssid_len = (uint8_t)strnlen(ap.ssid, sizeof(cfg.ap.ssid));
    memcpy(cfg.ap.ssid, ap.ssid, cfg.ap.ssid_len);
    memcpy(cfg.ap.password, ap.password, strnlen(ap.password, sizeof(cfg.ap.password)));
    cfg.ap.channel = ap.channel;
    cfg.ap.max_connection = ap.max_clients;
    cfg.ap.beacon_interval = 100;
    cfg.ap.authmode = ap.open ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;

    // The radio is set up before the start: changing the protocol on a running
    // AP restarts it under whoever has just joined. 20 MHz because a race site
    // is a crowded 2.4 GHz band and this link carries kilobytes, not megabytes.
    ok(esp_wifi_set_protocol(WIFI_IF_AP, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N),
       "protocol");
    ok(esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW_HT20), "bandwidth");
    if (!ok(esp_wifi_set_config(WIFI_IF_AP, &cfg), "config")) return false;
    if (!startAndWait()) {
        log_line("ERROR: Wi-Fi AP did not start");
        return false;
    }
    ok(esp_wifi_set_ps(WIFI_PS_NONE), "power save");
    ok(esp_wifi_set_inactive_time(WIFI_IF_AP, WIFI_AP_IDLE_SEC), "idle timeout");

    log_fmt("Wi-Fi AP up: %s (%s), 192.168.4.1, channel %u\n", ap.ssid,
            ap.open ? "open" : "WPA2-PSK", ap.channel);
    return true;
}
