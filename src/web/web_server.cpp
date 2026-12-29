#include "web/web_server.h"

#include <dirent.h>
#include <lwip/sockets.h>

#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>

#include "config/config.h"
#include "config/limits.h"
#include "link/sf_link.h"
#include "mdns.h"
#include "platform/hal.h"
#include "platform/http_request.h"
#include "platform/spiffs_vfs.h"
#include "session/session.h"
#include "settings/settings.h"
#include "web/race_export.h"

namespace {

// The one response buffer. httpd runs every handler in its own single task, so
// two responses can never share it. A body that fits goes out in one send with a
// Content-Length; a longer one streams through (HttpRequest::stream).
char s_buffer[WEB_BUFFER_SIZE];

constexpr const char* kJson = "application/json";
// app.js and style.css are fetched as ...?v=N, so they never need revalidating;
// index.html carries the N and must be.
constexpr const char* kForever = "public, max-age=31536000, immutable";
constexpr const char* kShort = "public, max-age=300, must-revalidate";

constexpr bool isPost(const api::ActionDef& a) { return a.method == api::Method::Post && a.path[0]; }

constexpr int countPosts() {
    int n = 0;
    for (const api::ActionDef& a : api::kActions) n += isPost(a) ? 1 : 0;
    return n;
}

Session* session() { return session_global::instance(); }

// Small JSON answers are one short segment; Nagle would hold them back until the
// phone acknowledges the previous one, up to 200 ms with delayed ACKs.
esp_err_t onOpen(httpd_handle_t, int fd) {
    const int on = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    return ESP_OK;
}

// A file from the web partition, gzipped when the image has it (the build adds
// a .gz next to every file, scripts/gzip_data.py) and the client takes it.
void sendFile(HttpRequest& r, const char* web_path, const char* type, const char* cache) {
    char path[64];
    FILE* file = nullptr;
    if (r.accepts("gzip")) {
        spiffs_vfs_path((std::string(web_path) + ".gz").c_str(), path, sizeof(path));
        file = fopen(path, "rb");
        if (file) r.header("Content-Encoding", "gzip");
    }
    if (!file) {
        spiffs_vfs_path(web_path, path, sizeof(path));
        file = fopen(path, "rb");
    }
    if (!file) {
        r.send(404, "text/plain", "File not found - flash the filesystem image (buildfs/uploadfs)");
        return;
    }
    r.header("Cache-Control", cache);
    r.header("Vary", "Accept-Encoding");
    r.type(type);
    size_t n;
    while ((n = fread(s_buffer, 1, sizeof(s_buffer), file)) > 0 && r.chunk(s_buffer, n)) {
    }
    const bool read_error = ferror(file);
    fclose(file);
    if (read_error) r.abort();
    else if (r.result() == ESP_OK) r.endChunks();
}

// The laps of one seat, oldest first, as /api/laps and the export show them.
struct Laps {
    api::LapRow rows[MAX_LAPS_STORED];
    size_t count = 0;

    void collect(const Session& s, uint8_t seat) {
        uint16_t times[MAX_LAPS_STORED];
        uint8_t peaks[MAX_LAPS_STORED];
        sf::LapTimer::Window window;
        const uint8_t n = s.lapHistory(seat, times, MAX_LAPS_STORED, peaks, &window);
        count = api::buildLapRows(times, peaks, n, window.first_lap,
                                  s.raceStartMs() + window.before_ms, rows);
    }
};

// The recorded RSSI trace, read from the Session ring while the response streams.
struct Trace {
    const Session* session;
    Session::HistoryRange range;

    explicit Trace(const Session& s) : session(&s), range(s.rssiHistory()) {}

    api::RssiSource source() const { return {&Trace::at, this}; }

    static bool at(const void* ctx, size_t i, api::RssiRow& out) {
        const Trace* t = static_cast<const Trace*>(ctx);
        RssiSample sample;
        if (!t->session->rssiHistorySample(t->range.first + i, sample)) return false;
        out.t = sample.timestamp_ms;
        out.r = sample.rssi;
        return true;
    }
};

}  // namespace

// --- server -----------------------------------------------------------------

template <WebServerManager::Handler H>
esp_err_t WebServerManager::serve(httpd_req_t* req) {
    HttpRequest r(req);
    (static_cast<WebServerManager*>(req->user_ctx)->*H)(r);
    return r.result();
}

const WebServerManager::Route WebServerManager::kReads[] = {
    {"/", serve<&WebServerManager::page>},
    {"/test", serve<&WebServerManager::page>},
    {"/style.css", serve<&WebServerManager::styleCss>},
    {"/app.js", serve<&WebServerManager::appJs>},
    {"/api/status", serve<&WebServerManager::status>},
    {"/api/laps", serve<&WebServerManager::laps>},
    {"/api/rssi_history", serve<&WebServerManager::rssiHistory>},
    {"/api/seat_laps", serve<&WebServerManager::seatLaps>},
    {"/api/get_channels", serve<&WebServerManager::channels>},
    {"/api/race_export", serve<&WebServerManager::raceExport>},
    {"/api/spiffs_info", serve<&WebServerManager::spiffsInfo>},
};

void WebServerManager::route(const char* uri, httpd_method_t method, esp_err_t (*entry)(httpd_req_t*)) {
    httpd_uri_t def = {};
    def.uri = uri;
    def.method = method;
    def.handler = entry;
    def.user_ctx = this;
    const esp_err_t err = httpd_register_uri_handler(server_, &def);
    if (err != ESP_OK) log_fmt("ERROR: route %s failed to register: %s\n", uri, esp_err_to_name(err));
}

void WebServerManager::begin() {
    if (!spiffs_mount(false) && !spiffs_mount(true)) {
        log_line("Warning: SPIFFS mount failed (no web page, but the API will work)");
    } else {
        log_fmt("SPIFFS: %u bytes total, %u used\n", (unsigned)spiffs_total_bytes(),
                (unsigned)spiffs_used_bytes());
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = WEB_SERVER_PORT;
    config.stack_size = WEB_TASK_STACK;
    config.max_uri_handlers = std::size(kReads) + countPosts();
    // Browsers open several connections each; httpd needs three sockets itself.
    config.max_open_sockets = CONFIG_LWIP_MAX_SOCKETS - 3;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = WEB_RECV_TIMEOUT_S;
    config.send_wait_timeout = WEB_SEND_TIMEOUT_S;
    // Notice a phone that walked out of range in ~11 s and free its sockets.
    config.keep_alive_enable = true;
    config.keep_alive_idle = 5;
    config.keep_alive_interval = 2;
    config.keep_alive_count = 3;
    config.open_fn = onOpen;
    const esp_err_t err = httpd_start(&server_, &config);
    if (err != ESP_OK) {
        log_fmt("ERROR: HTTP server failed to start: %s\n", esp_err_to_name(err));
        return;
    }

    for (const Route& r : kReads) route(r.uri, HTTP_GET, r.entry);
    // Every POST in the control API, from the same table the host tests walk, so
    // a route cannot be added to one side and forgotten on the other.
    for (const api::ActionDef& a : api::kActions) {
        if (isPost(a)) route(a.path, HTTP_POST, serve<&WebServerManager::action>);
    }

    log_fmt("Web server started: http://192.168.4.1\n");
    startMdns();
}

// Started last: it advertises the port, so something has to be listening.
void WebServerManager::startMdns() {
    if (mdns_init() == ESP_OK && mdns_hostname_set(MDNS_HOSTNAME) == ESP_OK &&
        mdns_instance_name_set("StarForge") == ESP_OK &&
        mdns_service_add(nullptr, "_http", "_tcp", WEB_SERVER_PORT, nullptr, 0) == ESP_OK) {
        log_fmt("mDNS started: http://%s.local\n", MDNS_HOSTNAME);
    } else {
        log_line("WARNING: mDNS failed to start (the web UI still works on the IP)");
    }
}

void WebServerManager::updateBattery(const api::BatteryStatus& battery) {
    std::lock_guard<std::mutex> lock(battery_mu_);
    battery_ = battery;
    has_battery_ = true;
}

// --- files ------------------------------------------------------------------

void WebServerManager::page(HttpRequest& r) { sendFile(r, "/index.html", "text/html", kShort); }
void WebServerManager::styleCss(HttpRequest& r) { sendFile(r, "/style.css", "text/css", kForever); }
void WebServerManager::appJs(HttpRequest& r) {
    sendFile(r, "/app.js", "application/javascript", kForever);
}

// --- reads ------------------------------------------------------------------

void WebServerManager::status(HttpRequest& r) {
    api::StatusView v;
    v.uptime_ms = hal_millis();

    if (const Session* s = session()) {
        const uint8_t sel = s->selectedSeat();
        const SeatSnapshot active = s->seat(sel);
        v.rssi = active.rssi;
        v.frequency = active.mhz;
        const sf::StoredThresholds global = s->thresholds();
        v.enter_rssi = global.enter;
        v.exit_rssi = global.exit;
        v.racing = v.race_active = s->raceActive();
        v.lap_count = s->totalLaps();
        v.receiver = s->source();
        v.receiver_lost = !s->linkConnected();
        v.selected_seat = sel;

        const uint8_t n = s->seatCount();
        v.seats = v.seat_count = v.seat_detail_count = n;
        for (uint8_t i = 0; i < n; ++i) {
            const SeatSnapshot seat = s->seat(i);
            api::SeatStatus& d = v.seat_detail[i];
            d.index = seat.index;
            d.rssi = seat.rssi;
            d.peak = seat.peak;
            d.laps = seat.laps;
            d.mhz = seat.mhz;
            d.last_lap_ms = seat.last_lap_ms;
            d.best_lap_ms = seat.best_lap_ms;
            const sf::StoredThresholds thr = s->seatThresholds(i, &d.thr_override);
            d.enter_rssi = thr.enter;
            d.exit_rssi = thr.exit;
        }
    }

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

    {
        std::lock_guard<std::mutex> lock(battery_mu_);
        v.has_battery = has_battery_;
        v.battery = battery_;
    }
    v.audio_enabled = settings::audioEnabled();
    v.view = settings::webView();
    v.pilots_chosen = settings::pilotCountChosen();
    v.pilots_ask = settings::askPilotsOnBoot();
    v.pilots_pending = settings::pilotsPending();
    v.countdown = settings::countdownSeconds();
    v.firmware = SF_FW_VERSION;

    r.stream(kJson, s_buffer, sizeof(s_buffer),
             [&](api::Writer& w) { return api::formatStatus(v, w); });
}

// The timer view's lap list: the selected pilot's laps.
void WebServerManager::laps(HttpRequest& r) {
    Laps laps;
    if (const Session* s = session()) laps.collect(*s, s->selectedSeat());
    r.stream(kJson, s_buffer, sizeof(s_buffer),
             [&](api::Writer& w) { return api::formatLaps(laps.rows, laps.count, w); });
}

void WebServerManager::rssiHistory(HttpRequest& r) {
    const Session* s = session();
    if (!s) return r.error(503, "no_session");
    const Trace trace(*s);
    r.stream(kJson, s_buffer, sizeof(s_buffer), [&](api::Writer& w) {
        return api::formatRssiHistory(trace.source(), trace.range.count, w);
    });
}

// The last few laps of every pilot.
void WebServerManager::seatLaps(HttpRequest& r) {
    api::SeatLapsView seats[cfg::kMaxSeats];
    uint8_t n = 0;
    if (const Session* s = session()) {
        n = s->seatCount();
        for (uint8_t i = 0; i < n; ++i) {
            seats[i].seat = i;
            seats[i].count = s->lapHistory(i, seats[i].laps, api::SeatLapsView::kMax);
        }
    }
    r.stream(kJson, s_buffer, sizeof(s_buffer),
             [&](api::Writer& w) { return api::formatSeatLaps(seats, n, w); });
}

// Band/channel table from config/bands.h; `?band=R` answers just that row. The
// page builds its band and channel lists from this, so there is one copy.
void WebServerManager::channels(HttpRequest& r) {
    const std::string query = r.query();
    api::Params p;
    p.parse(query.c_str());
    const char* band = p.getString("band");
    if (band && band[0] && !api::isBandName(band)) return r.error(400, "invalid_band");
    r.stream(kJson, s_buffer, sizeof(s_buffer),
             [&](api::Writer& w) { return api::formatChannels(band, w); });
}

// Laps + RSSI trace of the selected pilot as JSON or CSV, for the Download Race
// Data button.
void WebServerManager::raceExport(HttpRequest& r) {
    const std::string query = r.query();
    api::Params p;
    p.parse(query.c_str());
    const char* format = p.getString("format");
    const bool csv = format && std::strcmp(format, "csv") == 0;
    if (format && !csv && std::strcmp(format, "json") != 0) return r.error(400, "invalid_format");

    const Session* s = session();
    if (!s) return r.error(503, "no_session");
    const uint8_t sel = s->selectedSeat();
    Laps laps;
    laps.collect(*s, sel);
    const Trace trace(*s);

    api::ExportView v;
    v.firmware = SF_FW_VERSION;
    v.race_start_ms = s->raceStartMs();
    const sf::StoredThresholds global = s->thresholds();
    v.enter_rssi = global.enter;
    v.exit_rssi = global.exit;
    v.frequency_mhz = s->seat(sel).mhz;
    v.racing = s->raceActive();
    v.seat_count = s->seatCount();
    v.selected_seat = sel;
    v.laps = laps.rows;
    v.lap_count = laps.count;
    v.rssi = trace.source();
    v.rssi_count = trace.range.count;
    v.rssi_total = trace.range.count;

    if (csv) r.header("Content-Disposition", "attachment; filename=\"starforge-race.csv\"");
    r.stream(csv ? "text/csv" : kJson, s_buffer, sizeof(s_buffer), [&](api::Writer& w) {
        return csv ? api::formatExportCsv(v, w) : api::formatExportJson(v, w);
    });
}

void WebServerManager::spiffsInfo(HttpRequest& r) {
    r.stream(kJson, s_buffer, sizeof(s_buffer), [](api::Writer& w) {
        w.obj();
        w.kvBool("mounted", spiffs_ready());
        w.kvUInt("total", spiffs_total_bytes());
        w.kvUInt("used", spiffs_used_bytes());
        w.arr("files");
        if (DIR* dir = spiffs_ready() ? opendir("/spiffs") : nullptr) {
            while (const struct dirent* entry = readdir(dir)) {
                if (entry->d_name[0] == '.') continue;
                w.obj();
                w.kv("name", entry->d_name);
                w.kvUInt("size", spiffs_file_size(entry->d_name));
                w.ch('}');
            }
            closedir(dir);
        }
        w.raw("]}");
        return w.ok();
    });
}

// --- control ----------------------------------------------------------------

// dispatch() validates the parameters and calls back into the methods below.
void WebServerManager::action(HttpRequest& r) {
    std::string body;
    if (!r.body(&body)) {
        if (r.result() == ESP_OK) r.error(413, "body_too_large");
        return;
    }
    const std::string path = r.path();
    const std::string query = r.query();
    api::Request req;
    req.method = api::Method::Post;
    req.path = path.c_str();
    req.body = body.c_str();
    req.query = query.c_str();
    const api::Response resp = api::dispatch(req, *this);
    r.send(resp.status, resp.content_type, resp.body.c_str(), resp.body.size());
}

uint8_t WebServerManager::seatCount() const {
    const Session* s = session();
    return s ? s->seatCount() : 0;
}

void WebServerManager::startRace() {
    if (Session* s = session()) s->startRace();
}

void WebServerManager::stopRace() {
    if (Session* s = session()) s->stopRace();
}

void WebServerManager::clearLaps() {
    if (Session* s = session()) s->clearLaps();
}

// The page's channel select without a seat: the selected pilot.
bool WebServerManager::setFrequency(uint16_t mhz) {
    Session* s = session();
    return s && mhz >= cfg::kSeatFreqMin && mhz <= cfg::kSeatFreqMax &&
           s->setSeatFrequency(s->selectedSeat(), mhz);
}

bool WebServerManager::setSeatFrequency(uint8_t seat, uint16_t mhz) {
    Session* s = session();
    return s && s->setSeatFrequency(seat, mhz);
}

void WebServerManager::setThresholds(uint8_t enter, uint8_t exit, bool* pushed) {
    Session* s = session();
    const bool ok = s && s->setThresholds(enter, exit);
    if (pushed) *pushed = ok;
}

bool WebServerManager::setSeatThresholds(uint8_t seat, uint8_t enter, uint8_t exit, bool* pushed) {
    if (pushed) *pushed = false;
    Session* s = session();
    return s && s->setSeatThresholds(seat, enter, exit, pushed);
}

// Derive ENTER/EXIT from what the seats hear when nothing is transmitting: the
// loudest idle seat over ~2 s, plus the headroom in web/calibration.h. The HTTP
// task is busy for those two seconds.
bool WebServerManager::calibrate(uint8_t* floor_rssi, sf::ThresholdPair* out) {
    Session* s = session();
    if (!s) return false;

    uint8_t floor = 0;
    for (int pass = 0; pass < 40; ++pass) {
        for (uint8_t i = 0; i < s->seatCount(); ++i) {
            const uint8_t rssi = s->seat(i).rssi;
            if (rssi > floor) floor = rssi;
        }
        hal_delay_ms(50);
    }

    const sf::ThresholdPair pair = sf::deriveThresholds(floor);
    s->setThresholds(pair.enter, pair.exit);
    // A floor this loud usually means something was transmitting; the pair then
    // sits above real passes and the timer looks deaf. Advisory: still applied.
    log_fmt("Calibrated: floor=%u%s Enter=%d Exit=%d (saved)\n", (unsigned)floor,
            pair.floor_high ? " looks high (a VTX transmitting?)" : "", pair.enter, pair.exit);
    if (floor_rssi) *floor_rssi = floor;
    if (out) *out = pair;
    return true;
}

bool WebServerManager::selectSeat(uint8_t seat) {
    Session* s = session();
    if (s) s->selectSeat(seat);
    return s != nullptr;
}

bool WebServerManager::setPilotCount(uint8_t count) {
    Session* s = session();
    return s && s->setPilotCount(count);
}

bool WebServerManager::audioEnabled() const { return settings::audioEnabled(); }
void WebServerManager::setAudioEnabled(bool on) { settings::setAudioEnabled(on); }
bool WebServerManager::testAudio() { return false; }  // no 4.x board has a speaker
const char* WebServerManager::view() const { return settings::webView(); }
bool WebServerManager::setView(const char* view) { return settings::setWebView(view); }
bool WebServerManager::pilotsAsk() const { return settings::askPilotsOnBoot(); }
bool WebServerManager::setPilotsAsk(bool ask) { return settings::setAskPilotsOnBoot(ask); }
uint8_t WebServerManager::countdownSeconds() const { return settings::countdownSeconds(); }
bool WebServerManager::setCountdownSeconds(uint8_t seconds) {
    return settings::setCountdownSeconds(seconds);
}
