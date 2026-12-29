#pragma once

// The Wi-Fi access point. The SSID is SFOS- plus the last two MAC bytes; the
// rules (SSID format, password/open) live in settings/wifi_ap.h so the host
// tests can pin them, the tunables in config/config.h.
namespace wifi_manager {

// Brings the AP up at 192.168.4.1. Returns true once WIFI_EVENT_AP_START has
// fired, false (with the reason logged) when any step failed.
bool startAccessPoint();

}  // namespace wifi_manager
