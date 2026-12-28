#include "web_server.h"

#include "config/bands.h"
#include "config/config.h"
#include "link/sf_link.h"
#include "mdns.h"
#include "platform/spiffs_vfs.h"
#include "session/session.h"
#include "settings/settings_manager.h"
#include "settings/user_prefs.h"
#include "web/json_writer.h"
#include "web/race_export.h"
#include "web/web_api.h"
#include "web/web_json.h"
#include <dirent.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// One response buffer for every JSON endpoint. ESP-IDF's httpd runs handlers
// one at a time in its own task, and the previous code already relied on that
// with a static per handler; sharing one keeps the old per-handler statics out
// of .bss. 32 KB is the RSSI-history / export size.
#if RSSI_HISTORY_ENABLED
#define JSON_RESPONSE_BUFFER_SIZE 32768
#else
#define JSON_RESPONSE_BUFFER_SIZE 8192
#endif

static char s_response[JSON_RESPONSE_BUFFER_SIZE];

// Slack over api::maxRssiHistorySamples(JSON_RESPONSE_BUFFER_SIZE) (1090).
static constexpr uint32_t kMaxRssiRows = 1100;

#if RSSI_HISTORY_ENABLED
// The RSSI rows for /api/rssi_history and /api/race_export.
static api::RssiRow s_rssi_rows[kMaxRssiRows];
#endif

WebServerManager::WebServerManager() : _server(nullptr), _settingsManager(nullptr)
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
static esp_err_t route_css(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleStyleCSS(&wrapped); return ESP_OK; }
static esp_err_t route_js(httpd_req_t* req) { HttpRequest wrapped(req); active_server->handleAppJS(&wrapped); return ESP_OK; }

static void register_route(httpd_handle_t server, const char* uri, httpd_method_t method, esp_err_t (*handler)(httpd_req_t*)) {
    httpd_uri_t route = {};
    route.uri = uri;
    route.method = method;
    route.handler = handler;
    const esp_err_t err = httpd_register_uri_handler(server, &route);
    if (err != ESP_OK) {
        // A full handler table or a duplicate URI used to fail silently and the
        // route simply 404'd forever.
        log_fmt("ERROR: route %s failed to register (%d)\n", uri, (int)err);
    }
}

void WebServerManager::begin(SettingsManager* settingsManager) {
    _settingsManager = settingsManager;
    active_server = this;

    if (!spiffs_mount(false) && !spiffs_mount(true)) {
        log_line("Warning: SPIFFS Mount Failed (index.html won't be available, but API will work)");
    } else {
        log_fmt("SPIFFS Partition: %u bytes total, %u bytes used\n",
                (unsigned)spiffs_total_bytes(), (unsigned)spiffs_used_bytes());
    }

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

    // mDNS advertises port 80: start it only now that something is listening, and
    // say so only if every call actually succeeded.
    if (mdns_init() == ESP_OK && mdns_hostname_set(MDNS_HOSTNAME) == ESP_OK &&
        mdns_instance_name_set("StarForge") == ESP_OK &&
        mdns_service_add(nullptr, "_http", "_tcp", WEB_SERVER_PORT, nullptr, 0) == ESP_OK) {
        log_fmt("mDNS responder started: %s.local\n", MDNS_HOSTNAME);
    } else {
        log_line("WARNING: mDNS failed to start (the web UI still works on the IP)");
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

    // Every POST action in the control API: the same table the host tests walk,
    // so a route cannot be added to one side and forgotten on the other.
    int handlers = 11;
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
                                      const char* cache_control) {
    if (!spiffs_exists(web_path)) {
        request->send(404, "text/plain", "File not found");
        return;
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
}

void WebServerManager::handleRoot(HttpRequest* request) {
    if (!spiffs_exists("/index.html")) {
        request->send(404, "text/plain", "index.html not found");
        return;
    }
    sendStoredFile(request, "/index.html", "text/html", "public, max-age=300, must-revalidate");
}

// --- api::Backend -----------------------------------------------------------

Session* WebServerManager::session() { return session_global::instance(); }
SfLink* WebServerManager::link() { return sflink_global::instance(); }

uint8_t WebServerManager::seatCount() const {
    Session* sess = session();
    return sess ? sess->seatCount() : 0;
}

void WebServerManager::startRace() {
    if (Session* sess = session()) sess->startRace();
    if (_raceEventCb) _raceEventCb(WebRaceEvent::Started);
    log_line("Race started!");
}

void WebServerManager::stopRace() {
    if (Session* sess = session()) sess->stopRace();
    if (_raceEventCb) _raceEventCb(WebRaceEvent::Stopped);
    log_line("Race stopped!");
}

void WebServerManager::clearLaps() {
    if (Session* sess = session()) sess->clearLaps();
    if (_raceEventCb) _raceEventCb(WebRaceEvent::Cleared);
    log_line("Laps cleared!");
}

// The single-seat channel select now tunes the selected pilot: there is no
// local tuner left, every frequency goes to a C5 seat.
bool WebServerManager::setFrequency(uint16_t mhz) {
    Session* sess = session();
    if (!sess) return false;
    if (mhz < api::kSeatFreqMin || mhz > api::kSeatFreqMax) return false;
    return sess->setSeatFrequency(sess->selectedSeat(), mhz);
}

bool WebServerManager::setSeatFrequency(uint8_t seat, uint16_t mhz) {
    Session* sess = session();
    return sess && sess->setSeatFrequency(seat, mhz);
}

void WebServerManager::setThresholds(uint8_t enter, uint8_t exit, bool* pushed) {
    if (pushed) *pushed = false;
    Session* sess = session();
    if (!sess) return;
    const bool ok = sess->setThresholds(enter, exit);
    if (_settingsManager) _settingsManager->saveThresholds(enter, exit);
    if (pushed) *pushed = ok;
    log_fmt("Thresholds set: Enter=%u, Exit=%u (saved)\n", enter, exit);
}

// One pilot's own ENTER/EXIT pair (enter == 0 clears it: the seat follows the
// global pair again). Persisted next to the global pair in the sfos namespace.
bool WebServerManager::setSeatThresholds(uint8_t seat, uint8_t enter, uint8_t exit, bool* pushed) {
    if (pushed) *pushed = false;
    Session* sess = session();
    if (!sess) return false;
    if (!sess->setSeatThresholds(seat, enter, exit, pushed)) return false;
    if (_settingsManager) _settingsManager->saveSeatThreshold(seat, enter, exit);
    log_fmt("Seat %u thresholds set: %s Enter=%u, Exit=%u (saved)\n", (unsigned)seat,
            enter ? "own" : "global", (unsigned)enter, (unsigned)exit);
    return true;
}

// Derive ENTER/EXIT from what the seats actually hear when nothing is
// transmitting. The stock defaults assume a quiet floor; on the C5 daughterboard
// the idle level sits around 118, so EXIT=100 could never be reached and a pass
// was never counted twice. Nothing may be transmitting during calibration.
bool WebServerManager::calibrate(uint8_t* floor_rssi, sf::ThresholdPair* out) {
    Session* sess = session();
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

    sess->setThresholds(pair.enter, pair.exit);
    if (_settingsManager) _settingsManager->saveThresholds(pair.enter, pair.exit);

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
}

bool WebServerManager::selectSeat(uint8_t seat) {
    Session* sess = session();
    if (!sess) return false;
    sess->selectSeat(seat);
    return true;
}

bool WebServerManager::audioEnabled() const { return user_prefs::audioEnabled(); }
void WebServerManager::setAudioEnabled(bool on) { user_prefs::setAudioEnabled(on); }
bool WebServerManager::testAudio() { return user_prefs::testAudio(); }
const char* WebServerManager::view() const { return user_prefs::webView(); }
bool WebServerManager::setView(const char* view) { return user_prefs::setWebView(view); }

bool WebServerManager::setPilotCount(uint8_t count) {
    Session* sess = session();
    return sess && sess->setPilotCount(count);
}

bool WebServerManager::pilotsAsk() const { return user_prefs::askPilotsOnBoot(); }
bool WebServerManager::setPilotsAsk(bool ask) { return user_prefs::setAskPilotsOnBoot(ask); }

uint8_t WebServerManager::countdownSeconds() const { return user_prefs::countdownSeconds(); }
bool WebServerManager::setCountdownSeconds(uint8_t seconds) {
    return user_prefs::setCountdownSeconds(seconds);
}

// --- reads ------------------------------------------------------------------

void WebServerManager::handleGetStatus(HttpRequest* request) {
    api::StatusView v;
    v.uptime_ms = hal_millis();

    Session* sess = session();
    if (sess) {
        const uint8_t sel = sess->selectedSeat();
        const SeatSnapshot active = sess->seat(sel);
        v.rssi = active.rssi;
        v.frequency = active.mhz;
        v.enter_rssi = sess->enterRssi();
        v.exit_rssi = sess->exitRssi();
        v.racing = sess->raceActive();
        v.race_active = sess->raceActive();
        v.lap_count = sess->totalLaps();
        v.receiver = sess->source();
        v.seats = sess->seatCount();
        v.receiver_lost = !sess->linkConnected();
        v.selected_seat = sel;

        const uint8_t n = sess->seatCount() > 8 ? 8 : sess->seatCount();
        v.seat_count = n;
        v.seat_detail_count = n;
        for (uint8_t i = 0; i < n; ++i) {
            const SeatSnapshot s = sess->seat(i);
            api::SeatStatus& d = v.seat_detail[i];
            d.index = s.index;
            d.rssi = s.rssi;
            d.peak = s.peak;
            d.laps = s.laps;
            d.mhz = s.mhz;
            d.last_lap_ms = s.last_lap_ms;
            d.best_lap_ms = s.best_lap_ms;
            d.enter_rssi = sess->seatEnterRssi(i);
            d.exit_rssi = sess->seatExitRssi(i);
            d.thr_override = sess->seatThresholdOverride(i);
        }
    }

    if (SfLink* l = link()) {
        const SfLinkStatus s = l->status();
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
    v.pilots_chosen = user_prefs::pilotCountChosen();
    v.pilots_ask = user_prefs::askPilotsOnBoot();
    v.pilots_pending = user_prefs::pilotsPending();
    v.countdown = user_prefs::countdownSeconds();
    v.firmware = SF_FW_VERSION;

    api::Writer w(s_response, sizeof(s_response));
    if (!api::formatStatus(v, w)) {
        request->send(500, "application/json", "{\"error\":\"response_too_large\"}");
        return;
    }
    request->send(200, "application/json", w.c_str());
}

// The timer view's lap list: the selected pilot's laps, oldest first.
void WebServerManager::handleGetLaps(HttpRequest* request) {
    Session* sess = session();
    static api::LapRow rows[MAX_LAPS_STORED];
    static uint16_t times[MAX_LAPS_STORED];
    static uint8_t peaks[MAX_LAPS_STORED];
    uint8_t n = 0;
    if (sess) {
        const uint8_t sel = sess->selectedSeat();
        n = sess->lapHistory(sel, times, MAX_LAPS_STORED);
        sess->lapPeaks(sel, peaks, n);
    }

    // Timestamps are cumulative from the race start (the uptime clock), so a
    // row still carries a device-clock time like the 3.x export did.
    uint32_t t = sess ? sess->raceStartMs() : 0;
    for (uint8_t i = 0; i < n; ++i) {
        t += times[i];
        rows[i].lap_number = static_cast<uint16_t>(i + 1);
        rows[i].timestamp_ms = t;
        rows[i].lap_time_ms = times[i];
        rows[i].peak_rssi = peaks[i];
    }

    api::Writer w(s_response, sizeof(s_response));
    if (!api::formatLaps(rows, n, w)) {
        request->send(500, "application/json", "{\"error\":\"response_too_large\"}");
        return;
    }
    request->send(200, "application/json", w.c_str());
}

void WebServerManager::handleGetRSSIHistory(HttpRequest* request) {
#if RSSI_HISTORY_ENABLED
    Session* sess = session();
    if (!sess) {
        request->send(500, "application/json", "{\"error\":\"session not available\"}");
        return;
    }

    api::RssiRow* rows = s_rssi_rows;
    uint32_t count = sess->rssiHistoryCount();
    // Size the answer against the buffer, not against an assumed 20 bytes a
    // sample: at the top of the range a sample is 25 bytes.
    const uint32_t max_rows = api::maxRssiHistorySamples(sizeof(s_response));
    if (count > max_rows) count = max_rows;
    if (count > kMaxRssiRows) count = kMaxRssiRows;

    uint32_t added = 0;
    RssiSample sample;
    for (uint32_t i = 0; i < count; ++i) {
        if (!sess->rssiHistorySample(i, sample)) break;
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
    Session* sess = session();
    const uint8_t n = sess ? (sess->seatCount() > 8 ? 8 : sess->seatCount()) : 0;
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
}

// Band/channel table from config/bands.h. `?band=R` answers just that row;
// the page builds both its band list and its channel list from this, so the
// firmware table is the only copy of the numbers.
void WebServerManager::handleGetChannels(HttpRequest* request) {
    const std::string query = request->query();
    api::Params p;
    p.parse(query.c_str());
    const char* band = p.getString("band");

    // An unknown band is the client's fault (400); a known band that still fails
    // to format is a response-buffer size problem and must not look like one.
    if (band && band[0] && !api::isBandName(band)) {
        request->send(400, "application/json", "{\"error\":\"invalid_band\"}");
        return;
    }
    api::Writer w(s_response, sizeof(s_response));
    if (!api::formatChannels(band, w)) {
        request->send(500, "application/json", "{\"error\":\"response_too_large\"}");
        return;
    }
    request->send(200, "application/json", w.c_str());
}

// Laps + RSSI history as JSON or CSV, for the Download Race Data button. The
// export is the selected pilot's race (laps, trace, its frequency); the
// metadata names the seat.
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

    Session* sess = session();
    const uint8_t sel = sess ? sess->selectedSeat() : 0;

    static api::ExportLap laps[MAX_LAPS_STORED];
    static uint16_t times[MAX_LAPS_STORED];
    static uint8_t peaks[MAX_LAPS_STORED];
    size_t lap_count = 0;
    uint32_t t = sess ? sess->raceStartMs() : 0;
    if (sess) {
        lap_count = sess->lapHistory(sel, times, MAX_LAPS_STORED);
        sess->lapPeaks(sel, peaks, static_cast<uint8_t>(lap_count));
        for (size_t i = 0; i < lap_count; ++i) {
            t += times[i];
            laps[i].lap_number = static_cast<uint16_t>(i + 1);
            laps[i].timestamp_ms = t;
            laps[i].lap_time_ms = times[i];
            laps[i].peak_rssi = peaks[i];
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
    if (sess) {
        total = sess->rssiHistoryCount();
        uint32_t cap = api::maxExportSamples(sizeof(s_response), lap_count);
        if (cap > kMaxRssiRows) cap = kMaxRssiRows;
        if (total < cap) cap = total;
        RssiSample sample;
        for (uint32_t i = 0; i < cap; ++i) {
            if (!sess->rssiHistorySample(i, sample)) break;
            rows[added].t = sample.timestamp_ms;
            rows[added].r = sample.rssi;
            ++added;
        }
    }
#endif

    api::ExportView v;
    v.firmware = SF_FW_VERSION;
    v.race_start_ms = sess ? sess->raceStartMs() : 0;
    v.enter_rssi = sess ? sess->enterRssi() : 0;
    v.exit_rssi = sess ? sess->exitRssi() : 0;
    v.frequency_mhz = sess ? sess->seat(sel).mhz : 0;
    v.racing = sess && sess->raceActive();
    v.seat_count = sess ? sess->seatCount() : 0;
    v.selected_seat = sel;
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

void WebServerManager::handleStyleCSS(HttpRequest* request) {
    if (!spiffs_exists("/style.css")) {
        request->send(200, "text/css", "body{font-family:Arial,sans-serif;background:#1a1f35;color:#fff;}");
        return;
    }
    sendStoredFile(request, "/style.css", "text/css", "public, max-age=31536000, immutable");
}

void WebServerManager::handleAppJS(HttpRequest* request) {
    if (!spiffs_exists("/app.js")) {
        request->send(200, "application/javascript",
            "console.error('app.js not found');");
        return;
    }
    sendStoredFile(request, "/app.js", "application/javascript", "public, max-age=31536000, immutable");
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
