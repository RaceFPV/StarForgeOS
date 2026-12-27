// Pure Wi-Fi access-point settings, shared by the firmware and the host tests.
//
// Everything here is plain C++ so `pio test -e native` can pin the rules:
//   - SSID is "<prefix>-<last two MAC bytes>" in upper hex (SFOS-1A2B)
//   - an empty password is an open network
//   - a password shorter than 8 or longer than 63 characters cannot be WPA2, so
//     it is ignored (the AP stays open) rather than booting a broken AP
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace sf {

inline constexpr uint8_t kApChannel = 1;
inline constexpr uint8_t kApMaxClients = 4;
inline constexpr size_t kApPasswordMin = 8;
inline constexpr size_t kApPasswordMax = 63;

struct ApSettings {
    char ssid[33];
    char password[65];
    uint8_t channel;
    uint8_t max_clients;
    bool open;          ///< true = WIFI_AUTH_OPEN, false = WPA2-PSK
};

/// "SFOS" + 0x1A2B -> "SFOS-1A2B". Truncates safely if the prefix is long.
inline void formatApSsid(const char* prefix, uint16_t mac_suffix, char* out, size_t cap) {
    if (!out || cap == 0) return;
    if (!prefix) prefix = "";
    snprintf(out, cap, "%s-%02X%02X", prefix,
             (unsigned)((mac_suffix >> 8) & 0xFF), (unsigned)(mac_suffix & 0xFF));
}

inline ApSettings buildApSettings(const char* prefix, uint16_t mac_suffix, const char* password) {
    ApSettings s = {};
    formatApSsid(prefix, mac_suffix, s.ssid, sizeof(s.ssid));
    s.channel = kApChannel;
    s.max_clients = kApMaxClients;
    s.open = true;
    if (password && password[0]) {
        const size_t n = strlen(password);
        if (n >= kApPasswordMin && n <= kApPasswordMax) {
            memcpy(s.password, password, n);
            s.password[n] = '\0';
            s.open = false;
        }
    }
    return s;
}

}  // namespace sf
