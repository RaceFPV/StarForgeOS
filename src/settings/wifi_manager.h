#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

#include "platform/hal.h"

// Wi-Fi access point. The SSID is SFOS- plus the last two MAC bytes; the
// rules (SSID format, password/OPEN) live in settings/wifi_ap.h so the host
// tests can pin them. setupAP() returns once WIFI_EVENT_AP_START has fired.
class WiFiManager {
public:
    WiFiManager();

    bool setupAP();
    bool isUp() const { return _apUp; }
    const char* getSSID() const { return _apSSID; }

private:
    char _apSSID[32];
    bool _apUp = false;
};

#endif // WIFI_MANAGER_H
