#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include "config/config.h"
#include "platform/hal.h"
#include "platform/http_request.h"
#include "esp_http_server.h"
#include "web/web_api.h"

// Forward declarations
class SettingsManager;
class Session;
class SfLink;

// What the web just did to the race. StandaloneMode owns the LCD, so it gets
// told; without this the touchscreen kept its "ready" screen after a race was
// started from the page, and its lap counter after the page cleared laps.
enum class WebRaceEvent : uint8_t { Started, Stopped, Cleared };

// Web server manager for standalone mode.
//
// The HTTP surface is the control API in src/web/web_api.h: every POST path
// goes through api::dispatch() (WebServerManager is the api::Backend it talks
// to), and the read endpoints are built by the formatters in web_json.h. The
// same dispatch and formatters run in `pio test -e native`, so what the host
// tests pin is what the board serves.
//
// 4.x has one state model: Session (the C5 seat layer). Every read here is a
// projection of it.
class WebServerManager : private api::Backend {
public:
    WebServerManager();

    // Initialize web server with routes and start listening.
    // Must be called after WiFi AP is up.
    void begin(SettingsManager* settingsManager);

    // Called after a race control action so the LCD can follow the web.
    void setRaceStateCallback(void (*cb)(WebRaceEvent)) { _raceEventCb = cb; }

    // Route handlers (one per registered URI; the table is in begin()).
    void handleRoot(HttpRequest* request);
    void handleGetStatus(HttpRequest* request);
    void handleGetLaps(HttpRequest* request);
    void handleGetRSSIHistory(HttpRequest* request);
    void handleSeatLaps(HttpRequest* request);
    void handleGetChannels(HttpRequest* request);
    void handleRaceExport(HttpRequest* request);
    void handleApiAction(HttpRequest* request);  // every POST control path
    void handleGetSPIFFSInfo(HttpRequest* request);
    void handleStyleCSS(HttpRequest* request);
    void handleAppJS(HttpRequest* request);
    void handleNotFound(HttpRequest* request);

#if ENABLE_BATTERY_MONITOR && defined(BATTERY_ADC_PIN)
    // Update battery status (called from StandaloneMode polling loop).
    // This caches battery data so it can be served without reading on-demand.
    void updateBatteryStatus(float voltage, uint8_t percentage, bool isCharging = false);
#endif

private:
    // --- api::Backend: the firmware side of the control API ----------------
    uint8_t seatCount() const override;
    void startRace() override;
    void stopRace() override;
    void clearLaps() override;
    bool setFrequency(uint16_t mhz) override;
    bool setSeatFrequency(uint8_t seat, uint16_t mhz) override;
    void setThresholds(uint8_t enter, uint8_t exit, bool* pushed) override;
    bool setSeatThresholds(uint8_t seat, uint8_t enter, uint8_t exit, bool* pushed) override;
    bool calibrate(uint8_t* floor_rssi, sf::ThresholdPair* out) override;
    bool selectSeat(uint8_t seat) override;
    bool audioEnabled() const override;
    void setAudioEnabled(bool on) override;
    bool testAudio() override;
    const char* view() const override;
    bool setView(const char* view) override;
    bool setPilotCount(uint8_t count) override;
    bool pilotsAsk() const override;
    bool setPilotsAsk(bool ask) override;
    uint8_t countdownSeconds() const override;
    bool setCountdownSeconds(uint8_t seconds) override;

    // Resolved per call, never cached: the Session/SfLink singletons register
    // themselves in begin() and a stale pointer misreports seat counts.
    static Session* session();
    static SfLink* link();

    httpd_handle_t _server;
    SettingsManager* _settingsManager;

    void (*_raceEventCb)(WebRaceEvent) = nullptr;

#if ENABLE_BATTERY_MONITOR && defined(BATTERY_ADC_PIN)
    // Battery monitoring - cached values (updated via polling in StandaloneMode)
    float _cachedBatteryVoltage;
    uint8_t _cachedBatteryPercentage;
    bool _cachedBatteryCharging;
    bool _batteryDataValid;  // True when battery data has been read at least once
#endif

    void sendStoredFile(HttpRequest* request, const char* web_path, const char* content_type,
                        const char* cache_control);
};

#endif  // WEB_SERVER_H
