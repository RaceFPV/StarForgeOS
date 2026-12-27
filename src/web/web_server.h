#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include "platform/hal.h"
#include "platform/http_request.h"
#include "esp_http_server.h"
#include <vector>
#include "timing_core.h"
#include "web/web_api.h"

// Forward declarations
class SettingsManager;

#if SF_MULTIPILOT
class Session;
#endif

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
class WebServerManager : private api::Backend {
public:
    WebServerManager();

    // Initialize web server with routes and start listening.
    // Must be called after WiFi AP is up.
    void begin(TimingCore* timingCore, SettingsManager* settingsManager,
               bool* raceActive, uint32_t* raceStartTime, std::vector<LapData>* laps);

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
    void handleGetConfig(HttpRequest* request);
    void handleStyleCSS(HttpRequest* request);
    void handleAppJS(HttpRequest* request);
    void handleNotFound(HttpRequest* request);

#if SF_MULTIPILOT
    // Optional: without it the server behaves exactly as it did before
    // multi-pilot, which is what RX5808 builds get.
    void setSession(Session* session) { _session = session; }
    // The session singleton is created after begin(), so resolve late.
    Session* sessionOrGlobal();
#endif

#if ENABLE_BATTERY_MONITOR && defined(BATTERY_ADC_PIN)
    // Update battery status (called from StandaloneMode polling loop).
    // This caches battery data so it can be served without reading on-demand.
    void updateBatteryStatus(float voltage, uint8_t percentage, bool isCharging = false);
#endif

private:
    // --- api::Backend: the firmware side of the control API ----------------
    bool seatsSupported() const override;
    uint8_t seatCount() const override;
    void startRace() override;
    void stopRace() override;
    void clearLaps() override;
    bool setFrequency(uint16_t mhz) override;
    bool setSeatFrequency(uint8_t seat, uint16_t mhz) override;
    void setThresholds(uint8_t enter, uint8_t exit, bool* pushed) override;
    bool calibrate(uint8_t* floor_rssi, sf::ThresholdPair* out) override;
    bool selectSeat(uint8_t seat) override;
    bool audioEnabled() const override;
    void setAudioEnabled(bool on) override;
    bool testAudio() override;
    const char* view() const override;
    bool setView(const char* view) override;

    httpd_handle_t _server;
    TimingCore* _timingCore;
    SettingsManager* _settingsManager;

    // Race state (shared with StandaloneMode)
    bool* _raceActive;
    uint32_t* _raceStartTime;
    std::vector<LapData>* _laps;

    void (*_raceEventCb)(WebRaceEvent) = nullptr;

#if SF_MULTIPILOT
    Session* _session = nullptr;
#endif

#if ENABLE_BATTERY_MONITOR && defined(BATTERY_ADC_PIN)
    // Battery monitoring - cached values (updated via polling in StandaloneMode)
    float _cachedBatteryVoltage;
    uint8_t _cachedBatteryPercentage;
    bool _cachedBatteryCharging;
    bool _batteryDataValid;  // True when battery data has been read at least once
#endif

    void sendStoredFile(HttpRequest* request, const char* web_path, const char* content_type,
                        const char* cache_control, uint32_t pause_ms);
};

#endif  // WEB_SERVER_H
