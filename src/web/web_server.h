#pragma once

#include <mutex>

#include "esp_http_server.h"
#include "web/web_api.h"
#include "web/web_json.h"

class HttpRequest;

// The HTTP server.
//
// The surface is the control API in src/web/web_api.h: every POST path goes
// through api::dispatch() (this class is the api::Backend it talks to), and the
// reads are built by the formatters in web_json.h / race_export.h. The same
// code runs in `pio test -e native`, so what the host tests pin is what the
// board serves. Every read is a projection of Session, the one state model.
class WebServerManager : private api::Backend {
public:
    // Registers the routes and starts listening. Call after the AP is up.
    void begin();

    // Latest battery reading, polled by StandaloneMode; served in /api/status.
    void updateBattery(const api::BatteryStatus& battery);

private:
    using Handler = void (WebServerManager::*)(HttpRequest&);
    struct Route {
        const char* uri;
        esp_err_t (*entry)(httpd_req_t*);
    };
    static const Route kReads[];

    // httpd entry point for one handler; `this` travels in user_ctx.
    template <Handler H>
    static esp_err_t serve(httpd_req_t* req);

    void page(HttpRequest& r);
    void styleCss(HttpRequest& r);
    void appJs(HttpRequest& r);
    void status(HttpRequest& r);
    void laps(HttpRequest& r);
    void rssiHistory(HttpRequest& r);
    void seatLaps(HttpRequest& r);
    void channels(HttpRequest& r);
    void raceExport(HttpRequest& r);
    void spiffsInfo(HttpRequest& r);
    void action(HttpRequest& r);  // every POST control path

    void route(const char* uri, httpd_method_t method, esp_err_t (*entry)(httpd_req_t*));
    void startMdns();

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

    httpd_handle_t server_ = nullptr;
    std::mutex battery_mu_;  // written by the main loop
    api::BatteryStatus battery_;
    bool has_battery_ = false;
};
