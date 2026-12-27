#include "web_server.h"

#include "config/bands.h"
#include "config/config.h"
#include "config/config_globals.h"
#include "link/receiver_source.h"
#include "mdns.h"
#include "platform/nvs_store.h"
#include "platform/spiffs_vfs.h"
#include "settings/settings_manager.h"
#include "settings/user_prefs.h"
#include "web/json_writer.h"
#include "web/race_export.h"
#include "web/web_api.h"
#include "web/web_json.h"
#if SF_MULTIPILOT
#include "session/session.h"
#endif
#if USE_C5_DAUGHTERBOARD
#include "link/sf_link.h"
#endif
#include <dirent.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// One response buffer for every JSON endpoint. ESP-IDF's httpd runs handlers
// one at a time in its own task, and the previous code already relied on that
// with a static per handler; sharing one keeps the old per-handler statics out
// of .bss. 32 KB is the RSSI-history / export size. Boards with the history
// compiled out (RSSI_HISTORY_ENABLED 0, e.g. esp32-s2) have nothing that large
// to say and get 8 KB - the full-size buffer alone put the S2's dram0 segment
// over the line.
#if RSSI_HISTORY_ENABLED
#define JSON_RESPONSE_BUFFER_SIZE 32768
#else
#define JSON_RESPONSE_BUFFER_SIZE 8192
#endif
#define JSON_CONFIG_BUFFER_SIZE 2048

static char s_response[JSON_RESPONSE_BUFFER_SIZE];

// Slack over api::maxRssiHistorySamples(JSON_RESPONSE_BUFFER_SIZE) (1090).
static constexpr uint32_t kMaxRssiRows = 1100;

#if RSSI_HISTORY_ENABLED
// The RSSI rows for /api/rssi_history and /api/race_export. One array, not one
// per handler: 8.8 KB twice is what pushed esp32-s2 over its DRAM limit.
static api::RssiRow s_rssi_rows[kMaxRssiRows];
#endif

// Helper structure for delayed timing resume (non-blocking)
struct TimingResumeData {
    TimingCore* timingCore;
    bool wasActive;
    uint32_t delayMs;
};

// FreeRTOS task to resume timing after delay (non-blocking, prevents watchdog timeout)
void resumeTimingAfterDelay(void* parameter) {
    TimingResumeData* data = static_cast<TimingResumeData*>(parameter);
    if (data && data->timingCore && data->wasActive) {
        // Wait for the calculated delay
        vTaskDelay(pdMS_TO_TICKS(data->delayMs));
        // Resume timing
        data->timingCore->resumeFromPause(data->wasActive);
    }
    // Free the allocated structure
    delete data;
    // Delete this one-shot task
    vTaskDelete(NULL);
}

// Helper function to schedule delayed timing resume (non-blocking)
static void scheduleTimingResume(TimingCore* timingCore, bool wasActive, uint32_t delayMs) {
    if (!timingCore || !wasActive) return;  // Nothing to resume

    TimingResumeData* data = new TimingResumeData;
    data->timingCore = timingCore;
    data->wasActive = wasActive;
    data->delayMs = delayMs;

    // Create a one-shot task that will resume timing after delay
    // Low priority (1) so it doesn't interfere with TCP/IP stack
    xTaskCreate(
        resumeTimingAfterDelay,
        "TimingResume",
        2048,  // Stack size
        data,
        1,      // Low priority (below timing core)
        NULL    // Don't need handle
    );
}

WebServerManager::WebServerManager() : _server(nullptr), _timingCore(nullptr),
    _settingsManager(nullptr), _raceActive(nullptr),
    _raceStartTime(nullptr), _laps(nullptr)
    , _raceEventCb(nullptr)
#if ENABLE_BATTERY_MONITOR && defined(BATTERY_ADC_PIN)
    , _cachedBatteryVoltage(0.0f)
    , _cachedBatteryPercentage(0)
    , _cachedBatteryCharging(false)
    , _batteryDataValid(false)
#endif
{
    // Constructor
}

static WebServerManager* active_server = nullptr;

static esp_err_t route_root(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleRoot(&wrapped); return ESP_OK; }
static esp_err_t route_status(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleGetStatus(&wrapped); return ESP_OK; }
static esp_err_t route_laps(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleGetLaps(&wrapped); return ESP_OK; }
static esp_err_t route_rssi(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleGetRSSIHistory(&wrapped); return ESP_OK; }
static esp_err_t route_seat_laps(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleSeatLaps(&wrapped); return ESP_OK; }
static esp_err_t route_channels(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleGetChannels(&wrapped); return ESP_OK; }
static esp_err_t route_export(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleRaceExport(&wrapped); return ESP_OK; }
static esp_err_t route_action(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleApiAction(&wrapped); return ESP_OK; }
static esp_err_t route_spiffs(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleGetSPIFFSInfo(&wrapped); return ESP_OK; }
static esp_err_t route_config(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleGetConfig(&wrapped); return ESP_OK; }
static esp_err_t route_css(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleStyleCSS(&wrapped); return ESP_OK; }
static esp_err_t route_js(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleAppJS(&wrapped); return ESP_OK; }

static void register_route(httpd_handle_t server, const char* uri, httpd_method_t method, esp_err_t (*handler)(httpd_req_t*)) {
    httpd_uri_t route = {};
    route.uri = uri;
    route.method = method;
    route.handler = handler;
    httpd_register_uri_handler(server, &route);
}

void WebServerManager::begin(TimingCore* timingCore, SettingsManager* settingsManager,
                              bool* raceActive, uint32_t* raceStartTime, std::vector<LapData>* laps) {
    _timingCore = timingCore;
    _settingsManager = settingsManager;
    _raceActive = raceActive;
    _raceStartTime = raceStartTime;
    _laps = laps;
    active_server = this;

    if (!spiffs_mount(false) && !spiffs_mount(true)) {
        log_line("Warning: SPIFFS Mount Failed (index.html won't be available, but API will work)");
    } else {
        log_fmt("SPIFFS Partition: %u bytes total, %u bytes used\n",
                (unsigned)spiffs_total_bytes(), (unsigned)spiffs_used_bytes());
    }

    mdns_init();
    mdns_hostname_set(MDNS_HOSTNAME);
    mdns_instance_name_set("StarForge");
    mdns_service_add(nullptr, "_http", "_tcp", WEB_SERVER_PORT, nullptr, 0);
    log_fmt("mDNS responder started: %s.local\n", MDNS_HOSTNAME);

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = WEB_SERVER_PORT;
    // One handler per read endpoint plus one per POST action in the registry;
    // the table is no longer a fixed list, so leave room and check the count.
    config.max_uri_handlers = 32;
    config.stack_size = 8192;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 10;
    config.send_wait_timeout = 30;
    if (httpd_start(&_server, &config) != ESP_OK) {
        log_line("ERROR: HTTP server failed to start");
        return;
    }

    // Files and reads.
    register_route(_server, "/", HTTP_GET, route_root);
    register_route(_server, "/test", HTTP_GET, route_root);
    register_route(_server, "/style.css", HTTP_GET, route_css);
    register_route(_server, "/app.js", HTTP_GET, route_js);
    register_route(_server, "/api/status", HTTP_GET, route_status);
    register_route(_server, "/api/laps", HTTP_GET, route_laps);
    register_route(_server, "/api/rssi_history", HTTP_GET, route_rssi);
    register_route(_server, "/api/seat_laps", HTTP_GET, route_seat_laps);
    register_route(_server, "/api/get_channels", HTTP_GET, route_channels);
    register_route(_server, "/api/race_export", HTTP_GET, route_export);
    register_route(_server, "/api/spiffs_info", HTTP_GET, route_spiffs);
    register_route(_server, "/api/config", HTTP_GET, route_config);

    // Every POST action in the control API: the same table the host tests walk,
    // so a route cannot be added to one side and forgotten on the other.
    int handlers = 12;
    for (int i = 0; i < api::kActionCount; ++i) {
        const api::ActionDef& a = api::kActions[i];
        if (a.method != api::Method::Post || !a.path[0]) continue;
        register_route(_server, a.path, HTTP_POST, route_action);
        ++handlers;
    }
    if (handlers > config.max_uri_handlers) {
        log_fmt("ERROR: %d routes but max_uri_handlers is %d\n", handlers, config.max_uri_handlers);
    }

    log_line("Web server started");
    log_line("IP address: 192.168.4.1");
    log_fmt("mDNS hostname: %s.local\n", MDNS_HOSTNAME);
    log_line("Open browser to http://192.168.4.1 or http://sfos.local");
}

void WebServerManager::sendStoredFile(HttpRequest* request, const char* web_path, const char* content_type,
                                      const char* cache_control, uint32_t pause_ms) {
    if (!spiffs_exists(web_path)) {
        request->send(404, "text/plain", "File not found");
        return;
    }
    bool timing_was_active = false;
    if (_timingCore && pause_ms > 0) {
        timing_was_active = _timingCore->pauseTemporarily(pause_ms);
    }
    char path[128];
    spiffs_vfs_path(web_path, path, sizeof(path));
    FILE* file = fopen(path, "rb");
    if (!file) {
        request->send(404, "text/plain", "File not found");
        return;
    }
    httpd_resp_set_type(request->raw(), content_type);
    if (cache_control) {
        httpd_resp_set_hdr(request->raw(), "Cache-Control", cache_control);
    }
    char buffer[1024];
    size_t read_count = 0;
    while ((read_count = fread(buffer, 1, sizeof(buffer), file)) > 0) {
        if (httpd_resp_send_chunk(request->raw(), buffer, read_count) != ESP_OK) {
            break;
        }
    }
    fclose(file);
    httpd_resp_send_chunk(request->raw(), nullptr, 0);
    if (pause_ms > 0) {
        scheduleTimingResume(_timingCore, timing_was_active, pause_ms);
    }
}

void WebServerManager::handleRoot(HttpRequest* request) {
    if (!spiffs_exists("/index.html")) {
        request->send(404, "text/plain", "index.html not found");
        return;
    }
    sendStoredFile(request, "/index.html", "text/html", "public, max-age=300, must-revalidate", 0);
}

// --- api::Backend -----------------------------------------------------------

#if SF_MULTIPILOT
// Resolve at call time, always. The pointer handed to setSession() during
// begin() can belong to a Session that main.cpp replaces later, which then
// reports a stale seat count (symptom: the web sees 1 seat while the UI sees 8).
Session* WebServerManager::sessionOrGlobal() { return session_global::instance(); }
#endif

bool WebServerManager::seatsSupported() const {
#if SF_MULTIPILOT
    return true;
#else
    return false;
#endif
}

uint8_t WebServerManager::seatCount() const {
#if SF_MULTIPILOT
    Session* sess = const_cast<WebServerManager*>(this)->sessionOrGlobal();
    return sess ? sess->seatCount() : 0;
#else
    return 0;
#endif
}

void WebServerManager::startRace() {
    if (_raceActive) *_raceActive = true;
    if (_raceStartTime) *_raceStartTime = hal_millis();
    if (_laps) _laps->clear();

    if (_timingCore) {
        while (_timingCore->hasNewLap()) {
            _timingCore->getNextLap();
        }
    }

#if SF_MULTIPILOT
    // A C5 race is armed on the node; TimingCore stays the single-seat engine.
    if (Session* sess = sessionOrGlobal()) {
        sess->startRace();
    }
#endif
    if (_raceEventCb) _raceEventCb(WebRaceEvent::Started);
    log_line("Race started!");
}

void WebServerManager::stopRace() {
    if (_raceActive) *_raceActive = false;
#if SF_MULTIPILOT
    if (Session* sess = sessionOrGlobal()) sess->stopRace();
#endif
    if (_raceEventCb) _raceEventCb(WebRaceEvent::Stopped);
    log_line("Race stopped!");
}

void WebServerManager::clearLaps() {
    if (_laps) _laps->clear();
#if SF_MULTIPILOT
    if (Session* sess = sessionOrGlobal()) sess->clearLaps();
#endif
    if (_raceEventCb) _raceEventCb(WebRaceEvent::Cleared);
    log_line("Laps cleared!");
}

bool WebServerManager::setFrequency(uint16_t mhz) {
    if (mhz < MIN_FREQ || mhz > MAX_FREQ) return false;
    if (!_timingCore) return false;
    uint8_t band, channel;
    sf::mhzToBandChannel(mhz, band, channel);
    _timingCore->setRX5808Settings(band, channel);
    if (_settingsManager) {
        _settingsManager->saveSettings(_timingCore);
    }
    log_fmt("Frequency set to: %u MHz (Band=%u, Channel=%u, saved)\n", mhz, band, channel);
    return true;
}

bool WebServerManager::setSeatFrequency(uint8_t seat, uint16_t mhz) {
#if SF_MULTIPILOT
    Session* sess = sessionOrGlobal();
    return sess && sess->setSeatFrequency(seat, mhz);
#else
    (void)seat;
    (void)mhz;
    return false;
#endif
}

void WebServerManager::setThresholds(uint8_t enter, uint8_t exit, bool* pushed) {
    if (pushed) *pushed = false;
    if (_timingCore) {
        _timingCore->setEnterRssi(enter);
        _timingCore->setExitRssi(exit);
        if (_settingsManager) {
            _settingsManager->saveSettings(_timingCore);
        }
    }
#if SF_MULTIPILOT
    // The C5 seats carry their own thresholds; without this the sliders tune an
    // RX5808 that is not in use and the node keeps its defaults.
    if (Session* sess = sessionOrGlobal()) {
        const bool ok = sess->setThresholds(enter, exit);
        if (pushed) *pushed = ok;
    }
#endif
    log_fmt("Thresholds set: Enter=%u, Exit=%u (saved)\n", enter, exit);
}

// Derive ENTER/EXIT from what this receiver actually hears when nothing is
// transmitting. The stock defaults assume a quiet floor; on the C5 daughterboard
// the idle level sits around 118, so EXIT=100 could never be reached and a pass
// was never counted twice. Nothing may be transmitting during calibration.
bool WebServerManager::calibrate(uint8_t* floor_rssi, sf::ThresholdPair* out) {
#if !SF_MULTIPILOT
    (void)floor_rssi;
    (void)out;
    return false;
#else
    Session* sess = sessionOrGlobal();
    if (!sess) return false;

    const uint8_t n = sess->seatCount() > 8 ? 8 : sess->seatCount();
    uint8_t floor[8] = {0};
    for (int s = 0; s < 40; ++s) {          // ~2 s at 50 ms
        for (uint8_t i = 0; i < n; ++i) {
            const uint8_t v = sess->seat(i).rssi;
            if (v > floor[i]) floor[i] = v;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    uint8_t worst = 0;
    for (uint8_t i = 0; i < n; ++i) {
        if (floor[i] > worst) worst = floor[i];
    }
    // Ten counts of headroom above the loudest idle seat, four for the release;
    // see src/web/calibration.h for the rules and the tests behind them.
    const sf::ThresholdPair pair = sf::deriveThresholds(worst);

    if (_timingCore) {
        _timingCore->setEnterRssi(pair.enter);
        _timingCore->setExitRssi(pair.exit);
        if (_settingsManager) _settingsManager->saveSettings(_timingCore);
    }
    sess->setThresholds(pair.enter, pair.exit);

    // A floor this loud usually means something was transmitting during the
    // measurement; the derived pair then sits above real passes and the timer
    // looks deaf. Advisory only - the value is still applied.
    if (pair.floor_high) {
        log_fmt("Calibrated: floor=%u looks high (a VTX transmitting?) - Enter=%d Exit=%d saved\n",
                (unsigned)worst, pair.enter, pair.exit);
    } else {
        log_fmt("Calibrated: floor=%u Enter=%d Exit=%d (saved)\n", (unsigned)worst, pair.enter,
                pair.exit);
    }
    if (floor_rssi) *floor_rssi = worst;
    if (out) *out = pair;
    return true;
#endif
}

bool WebServerManager::selectSeat(uint8_t seat) {
#if SF_MULTIPILOT
    Session* sess = sessionOrGlobal();
    if (!sess) return false;
    sess->selectSeat(seat);
    return true;
#else
    (void)seat;
    return false;
#endif
}

bool WebServerManager::audioEnabled() const { return user_prefs::audioEnabled(); }
void WebServerManager::setAudioEnabled(bool on) { user_prefs::setAudioEnabled(on); }
bool WebServerManager::testAudio() { return user_prefs::testAudio(); }
const char* WebServerManager::view() const { return user_prefs::webView(); }
bool WebServerManager::setView(const char* view) { return user_prefs::setWebView(view); }

// --- reads ------------------------------------------------------------------

void WebServerManager::handleGetStatus(HttpRequest* request) {
    api::StatusView v;
    if (_timingCore) {
        const TimingState st = _timingCore->getState();
        v.rssi = _timingCore->getCurrentRSSI();
        v.frequency = st.frequency_mhz;
        v.enter_rssi = _timingCore->getEnterRssi();
        v.exit_rssi = _timingCore->getExitRssi();
        v.crossing = _timingCore->isCrossing();
    }
    v.racing = _raceActive && *_raceActive;
    v.lap_count = _laps ? _laps->size() : 0;
    v.uptime_ms = hal_millis();

    if (ReceiverRouter* r = receiver_global::instance()) {
        v.has_receiver = true;
        v.receiver = r->name();
        v.seats = r->seatCount();
        v.receiver_lost = r->lost();
    }

#if SF_MULTIPILOT
    // Per-seat view. The scalars above remain seat 0, so existing consumers of
    // this endpoint keep working; this array is additive.
    if (Session* sess = sessionOrGlobal()) {
        const uint8_t n = sess->seatCount();
        v.has_session = true;
        v.seat_count = n;
        v.race_active = sess->raceActive();
        v.selected_seat = sess->selectedSeat();
        v.seat_detail_count = n > 8 ? 8 : n;
        for (uint8_t i = 0; i < v.seat_detail_count; ++i) {
            const SeatSnapshot s = sess->seat(i);
            api::SeatStatus& d = v.seat_detail[i];
            d.index = s.index;
            d.rssi = s.rssi;
            d.peak = s.peak;
            d.laps = s.laps;
            d.mhz = s.mhz;
            d.last_lap_ms = s.last_lap_ms;
            d.best_lap_ms = s.best_lap_ms;
        }
    }
#endif

#if USE_C5_DAUGHTERBOARD
    if (SfLink* link = sflink_global::instance()) {
        const SfLinkStatus s = link->status();
        v.has_c5 = true;
        v.c5.connected = s.connected;
        v.c5.fw_major = s.fw_major;
        v.c5.fw_minor = s.fw_minor;
        v.c5.fw_patch = s.fw_patch;
        v.c5.seats_max = s.seats_max;
        v.c5.seats_active = s.seats_active;
        v.c5.link_pair = s.link_pair;
        v.c5.frames_ok = s.frames_ok;
        v.c5.transport = s.transport;
    }
#endif

#if ENABLE_BATTERY_MONITOR && defined(BATTERY_ADC_PIN)
    if (_batteryDataValid) {
        v.has_battery = true;
        v.battery.voltage = _cachedBatteryVoltage;
        v.battery.percentage = _cachedBatteryPercentage;
        v.battery.charging = _cachedBatteryCharging;
    }
#endif

    v.audio_enabled = user_prefs::audioEnabled();
    v.view = user_prefs::webView();
    v.firmware = SF_FW_VERSION;

    api::Writer w(s_response, sizeof(s_response));
    if (!api::formatStatus(v, w)) {
        request->send(500, "application/json", "{\"error\":\"response_too_large\"}");
        return;
    }
    request->send(200, "application/json", w.c_str());
}

void WebServerManager::handleGetLaps(HttpRequest* request) {
    if (!_laps || !_raceStartTime) {
        request->send(500, "application/json", "{\"error\":\"invalid_state\"}");
        return;
    }

    static uint32_t timestamps[MAX_LAPS_STORED];
    static uint8_t peaks[MAX_LAPS_STORED];
    static api::LapRow rows[MAX_LAPS_STORED];

    size_t n = _laps->size();
    if (n > MAX_LAPS_STORED) n = MAX_LAPS_STORED;
    for (size_t i = 0; i < n; ++i) {
        timestamps[i] = (*_laps)[i].timestamp_ms;
        peaks[i] = (*_laps)[i].rssi_peak;
    }
    api::buildLapRows(timestamps, peaks, n, *_raceStartTime, rows, MAX_LAPS_STORED);

    api::Writer w(s_response, sizeof(s_response));
    if (!api::formatLaps(rows, n, w)) {
        request->send(500, "application/json", "{\"error\":\"response_too_large\"}");
        return;
    }
    request->send(200, "application/json", w.c_str());
}

void WebServerManager::handleGetRSSIHistory(HttpRequest* request) {
#if RSSI_HISTORY_ENABLED
    if (!_timingCore) {
        request->send(500, "application/json", "{\"error\":\"Timing core not available\"}");
        return;
    }

    api::RssiRow* rows = s_rssi_rows;
    uint32_t count = _timingCore->getRSSIHistoryCount();
    // Size the answer against the buffer, not against an assumed 20 bytes a
    // sample: at the top of the range a sample is 25 bytes and 1 633 of them
    // did not fit the 32 KB buffer they were budgeted for.
    const uint32_t max_rows = api::maxRssiHistorySamples(sizeof(s_response));
    if (count > max_rows) count = max_rows;
    if (count > kMaxRssiRows) count = kMaxRssiRows;

    uint32_t added = 0;
    RSSISample sample;
    for (uint32_t i = 0; i < count; ++i) {
        if (!_timingCore->getRSSIHistorySample(i, sample)) break;
        rows[added].t = sample.timestamp_ms;
        rows[added].r = sample.rssi;
        ++added;
    }

    api::Writer w(s_response, sizeof(s_response));
    if (!api::formatRssiHistory(rows, added, w)) {
        request->send(500, "application/json", "{\"error\":\"response_too_large\"}");
        return;
    }
    request->send(200, "application/json", w.c_str());
#else
    request->send(501, "application/json", "{\"error\":\"RSSI history not enabled\"}");
#endif
}

// Last N laps per seat, oldest first. Capped so one response stays small.
void WebServerManager::handleSeatLaps(HttpRequest* request) {
#if SF_MULTIPILOT
    Session* sess = sessionOrGlobal();
    if (!sess || sess->seatCount() <= 1) {
        request->send(200, "application/json", "{\"seats\":[]}");
        return;
    }
    const uint8_t n = sess->seatCount() > 8 ? 8 : sess->seatCount();
    api::SeatLapsView seats[8];
    for (uint8_t i = 0; i < n; ++i) {
        seats[i].seat = i;
        seats[i].count = sess->lapHistory(i, seats[i].laps, 20);
    }
    api::Writer w(s_response, sizeof(s_response));
    if (!api::formatSeatLaps(seats, n, w)) {
        request->send(500, "application/json", "{\"error\":\"response_too_large\"}");
        return;
    }
    request->send(200, "application/json", w.c_str());
#else
    request->send(200, "application/json", "{\"seats\":[]}");
#endif
}

// Band/channel table from config/bands.h. `?band=R` answers just that row;
// the page builds both its band list and its channel list from this, so the
// firmware table is the only copy of the numbers.
void WebServerManager::handleGetChannels(HttpRequest* request) {
    const std::string query = request->query();
    api::Params p;
    p.parse(query.c_str());
    const char* band = p.getString("band");

    api::Writer w(s_response, sizeof(s_response));
    if (!api::formatChannels(band, w)) {
        request->send(400, "application/json", "{\"error\":\"invalid_band\"}");
        return;
    }
    request->send(200, "application/json", w.c_str());
}

// Laps + RSSI history as JSON or CSV, for the Download Race Data button.
void WebServerManager::handleRaceExport(HttpRequest* request) {
    const std::string query = request->query();
    api::Params p;
    p.parse(query.c_str());
    const char* fmt = p.getString("format");
    const bool csv = fmt && std::strcmp(fmt, "csv") == 0;
    if (fmt && !csv && std::strcmp(fmt, "json") != 0) {
        request->send(400, "application/json", "{\"error\":\"invalid_format\"}");
        return;
    }

    static api::ExportLap laps[MAX_LAPS_STORED];
    size_t lap_count = 0;
    if (_laps && _raceStartTime) {
        lap_count = _laps->size() > MAX_LAPS_STORED ? MAX_LAPS_STORED : _laps->size();
        const uint32_t start = *_raceStartTime;
        for (size_t i = 0; i < lap_count; ++i) {
            const LapData& l = (*_laps)[i];
            laps[i].lap_number = static_cast<uint16_t>(i + 1);
            laps[i].timestamp_ms = l.timestamp_ms;
            laps[i].peak_rssi = l.rssi_peak;
            const uint32_t prev = i == 0 ? start : (*_laps)[i - 1].timestamp_ms;
            laps[i].lap_time_ms = l.timestamp_ms >= prev ? l.timestamp_ms - prev : 0;
        }
    }

#if RSSI_HISTORY_ENABLED
    api::RssiRow* rows = s_rssi_rows;
#else
    api::RssiRow* rows = nullptr;
#endif
    uint32_t total = 0;
    uint32_t added = 0;
#if RSSI_HISTORY_ENABLED
    if (_timingCore) {
        total = _timingCore->getRSSIHistoryCount();
        uint32_t cap = api::maxExportSamples(sizeof(s_response), lap_count);
        if (cap > kMaxRssiRows) cap = kMaxRssiRows;
        if (total < cap) cap = total;
        RSSISample sample;
        for (uint32_t i = 0; i < cap; ++i) {
            if (!_timingCore->getRSSIHistorySample(i, sample)) break;
            rows[added].t = sample.timestamp_ms;
            rows[added].r = sample.rssi;
            ++added;
        }
    }
#endif

    api::ExportView v;
    v.firmware = SF_FW_VERSION;
    v.race_start_ms = _raceStartTime ? *_raceStartTime : 0;
    v.enter_rssi = _timingCore ? _timingCore->getEnterRssi() : 0;
    v.exit_rssi = _timingCore ? _timingCore->getExitRssi() : 0;
    v.frequency_mhz = _timingCore ? _timingCore->getCurrentFrequency() : 0;
    v.racing = _raceActive && *_raceActive;
    v.seat_count = seatCount() ? seatCount() : 1;
#if SF_MULTIPILOT
    if (Session* sess = sessionOrGlobal()) v.selected_seat = sess->selectedSeat();
#endif
    v.laps = laps;
    v.lap_count = lap_count;
    v.rssi = rows;
    v.rssi_count = added;
    v.rssi_total = total;

    api::Writer w(s_response, sizeof(s_response));
    const bool ok = csv ? api::formatExportCsv(v, w) : api::formatExportJson(v, w);
    if (!ok) {
        request->send(500, "application/json", "{\"error\":\"response_too_large\"}");
        return;
    }
    if (csv) {
        httpd_resp_set_hdr(request->raw(), "Content-Disposition",
                           "attachment; filename=\"starforge-race.csv\"");
        request->send(200, "text/csv", w.c_str());
        return;
    }
    request->send(200, "application/json", w.c_str());
}

// Every POST control path lands here. dispatch() validates the parameters and
// calls back into this class (the api::Backend).
void WebServerManager::handleApiAction(HttpRequest* request) {
    api::Request req;
    req.method = api::Method::Post;
    req.path = request->path();
    const std::string body = request->body();
    const std::string query = request->query();
    req.body = body.c_str();
    req.query = query.c_str();

    const api::Response resp = api::dispatch(req, *this);
    request->send(resp.status, resp.content_type, resp.body.c_str());
}

void WebServerManager::handleGetSPIFFSInfo(HttpRequest* request) {
    int len = snprintf(s_response, JSON_RESPONSE_BUFFER_SIZE,
                       "{\"mounted\":%s,\"total\":%u,\"used\":%u,\"files\":[",
                       spiffs_ready() ? "true" : "false",
                       (unsigned)spiffs_total_bytes(), (unsigned)spiffs_used_bytes());
    DIR* dir = spiffs_ready() ? opendir("/spiffs") : nullptr;
    bool first = true;
    if (dir) {
        struct dirent* entry;
        while ((entry = readdir(dir)) != nullptr && len < JSON_RESPONSE_BUFFER_SIZE - 80) {
            if (entry->d_name[0] == '.') continue;
            char web_path[64];
            snprintf(web_path, sizeof(web_path), "/%s", entry->d_name);
            len += snprintf(s_response + len, JSON_RESPONSE_BUFFER_SIZE - len,
                            "%s{\"name\":\"%s\",\"size\":%u}",
                            first ? "" : ",", entry->d_name, (unsigned)spiffs_file_size(web_path));
            first = false;
        }
        closedir(dir);
    }
    snprintf(s_response + len, JSON_RESPONSE_BUFFER_SIZE - len, "]}");
    request->send(200, "application/json", s_response);
}

void WebServerManager::handleGetConfig(HttpRequest* request) {
    NvsStore prefs;
    if (!prefs.open("sfos_pins", true)) {
        request->send(404, "application/json", "{\"error\":\"Pin config not found in NVS\",\"exists\":false}");
        return;
    }
    uint8_t enabled = prefs.getUChar("pin_enabled", 0);
    if (enabled == 0) {
        prefs.close();
        request->send(404, "application/json", "{\"error\":\"Custom pin config not enabled\",\"exists\":false}");
        return;
    }
    int len = snprintf(s_response, JSON_CONFIG_BUFFER_SIZE,
        "{\"exists\":true,\"source\":\"NVS\",\"content\":{\"custom_pins\":{"
        "\"enabled\":true,\"rssi_input\":%u,\"rx5808_data\":%u,\"rx5808_clk\":%u,\"rx5808_sel\":%u",
        prefs.getUChar("pin_rssi_input", 0), prefs.getUChar("pin_rx5808_data", 0),
        prefs.getUChar("pin_rx5808_clk", 0), prefs.getUChar("pin_rx5808_sel", 0));
    if (prefs.isKey("pin_power_button")) {
        len += snprintf(s_response + len, JSON_CONFIG_BUFFER_SIZE - len, ",\"power_button\":%u", prefs.getUChar("pin_power_button", 0));
    }
    if (prefs.isKey("pin_battery_adc")) {
        len += snprintf(s_response + len, JSON_CONFIG_BUFFER_SIZE - len, ",\"battery_adc\":%u", prefs.getUChar("pin_battery_adc", 0));
    }
    if (prefs.isKey("pin_audio_dac")) {
        len += snprintf(s_response + len, JSON_CONFIG_BUFFER_SIZE - len, ",\"audio_dac\":%u", prefs.getUChar("pin_audio_dac", 0));
    }
    if (prefs.isKey("pin_usb_detect")) {
        len += snprintf(s_response + len, JSON_CONFIG_BUFFER_SIZE - len, ",\"usb_detect\":%u", prefs.getUChar("pin_usb_detect", 0));
    }
    if (prefs.isKey("pin_lcd_i2c_sda")) {
        len += snprintf(s_response + len, JSON_CONFIG_BUFFER_SIZE - len, ",\"lcd_i2c_sda\":%d", prefs.getChar("pin_lcd_i2c_sda", -1));
    }
    if (prefs.isKey("pin_lcd_i2c_scl")) {
        len += snprintf(s_response + len, JSON_CONFIG_BUFFER_SIZE - len, ",\"lcd_i2c_scl\":%d", prefs.getChar("pin_lcd_i2c_scl", -1));
    }
    if (prefs.isKey("pin_lcd_backlight")) {
        len += snprintf(s_response + len, JSON_CONFIG_BUFFER_SIZE - len, ",\"lcd_backlight\":%d", prefs.getChar("pin_lcd_backlight", -1));
    }
    prefs.close();
    snprintf(s_response + len, JSON_CONFIG_BUFFER_SIZE - len, "}}}");
    request->send(200, "application/json", s_response);
}

void WebServerManager::handleStyleCSS(HttpRequest* request) {
    if (!spiffs_exists("/style.css")) {
        request->send(200, "text/css", "body{font-family:Arial,sans-serif;background:#1a1f35;color:#fff;}");
        return;
    }
    uint32_t pause_ms = (uint32_t)((spiffs_file_size("/style.css") * 4000) / 30000) + 4000;
    if (pause_ms > 15000) pause_ms = 15000;
    sendStoredFile(request, "/style.css", "text/css", "public, max-age=31536000, immutable", pause_ms);
}

void WebServerManager::handleAppJS(HttpRequest* request) {
    if (!spiffs_exists("/app.js")) {
        request->send(200, "application/javascript",
            "console.error('app.js not found');");
        return;
    }
    uint32_t pause_ms = (uint32_t)((spiffs_file_size("/app.js") * 4000) / 30000) + 6000;
    if (pause_ms > 20000) pause_ms = 20000;
    sendStoredFile(request, "/app.js", "application/javascript", "public, max-age=31536000, immutable", pause_ms);
}

void WebServerManager::handleNotFound(HttpRequest* request) {
    request->send(404, "text/plain", "File not found");
}

#if ENABLE_BATTERY_MONITOR && defined(BATTERY_ADC_PIN)
void WebServerManager::updateBatteryStatus(float voltage, uint8_t percentage, bool isCharging) {
    // Cache battery data for serving via web API (called from StandaloneMode polling loop)
    _cachedBatteryVoltage = voltage;
    _cachedBatteryPercentage = percentage;
    _cachedBatteryCharging = isCharging;
    _batteryDataValid = true;
}
#endif
