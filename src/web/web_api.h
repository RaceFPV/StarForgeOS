// The web control API.
//
// One action per control the page offers. `kActions` is the registry: the
// page's onclick/onchange handlers resolve to an ActionDef here, and each
// ActionDef with a path is served either by dispatch() (POST controls) or by the
// formatters in web_json.h (the reads). Two host tests keep the halves honest:
//
//   test/test_native/test_web_contract.cpp  walks data/index.html + app.js and
//       fails when a control has no API entry, or the page calls an /api/ path
//       that is not in the registry;
//   test/test_native/test_web_api.cpp       drives dispatch() for every entry
//       against a fake backend, pinning validation and response shapes.
//
// Pure C++ (no ESP-IDF, no FreeRTOS) so both run in `pio test -e native`.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "config/bands.h"
#include "config/limits.h"
#include "config/settings_rules.h"
#include "web/calibration.h"
#include "web/json_writer.h"

namespace api {

enum class Method : uint8_t { Get = 0, Post = 1 };

// --- form-encoded parameters ------------------------------------------------

struct Param {
  char key[24];
  char value[40];
};

bool parseIntStrict(const char* s, long* out);

class Params {
 public:
  // Parses "k=v&k2=v2", appending to what is already here. A leading '?' is
  // skipped; values are not percent-decoded (nothing in this API needs it)
  // and are truncated to fit. More parameters than the bag holds are dropped.
  void parse(const char* text) {
    if (!text) return;
    const char* p = text;
    if (*p == '?') ++p;
    while (*p && n_ < kMax) {
      const char* amp = std::strchr(p, '&');
      const size_t span = amp ? static_cast<size_t>(amp - p) : std::strlen(p);
      const char* end = p + span;
      const char* eq = std::strchr(p, '=');
      const char* value = nullptr;
      size_t key_len = span;
      if (eq && eq < end) {
        key_len = static_cast<size_t>(eq - p);
        value = eq + 1;
      }
      if (key_len > 0) {
        Param& slot = items_[n_];
        copyField(slot.key, sizeof(slot.key), p, key_len);
        const size_t vlen = value ? static_cast<size_t>(end - value) : 0;
        copyField(slot.value, sizeof(slot.value), value ? value : "", vlen);
        ++n_;
      }
      if (!amp) break;
      p = amp + 1;
    }
  }

  int count() const { return n_; }
  const Param* at(int i) const { return (i >= 0 && i < n_) ? &items_[i] : nullptr; }
  bool has(const char* key) const { return find(key) != nullptr; }

  const char* getString(const char* key) const {
    const Param* p = find(key);
    return p ? p->value : nullptr;
  }

  // Strict integer: optional '-', digits only, nothing after, within [min,max].
  // A missing key, an empty value, "12abc" or out of range all return false —
  // std::atoi answered 0 for all of them, which turned a malformed request
  // into a valid-looking "0".
  bool getInt(const char* key, long min, long max, long* out) const {
    const Param* p = find(key);
    if (!p || !out) return false;
    long v = 0;
    if (!parseIntStrict(p->value, &v)) return false;
    if (v < min || v > max) return false;
    *out = v;
    return true;
  }

  // "1"/"0"/"true"/"false"/"on"/"off". Anything else is not a flag.
  bool getFlag(const char* key, bool* out) const {
    const Param* p = find(key);
    if (!p || !out) return false;
    if (!std::strcmp(p->value, "1") || !std::strcmp(p->value, "true") ||
        !std::strcmp(p->value, "on")) {
      *out = true;
      return true;
    }
    if (!std::strcmp(p->value, "0") || !std::strcmp(p->value, "false") ||
        !std::strcmp(p->value, "off")) {
      *out = false;
      return true;
    }
    return false;
  }

 private:
  static constexpr int kMax = 12;

  static void copyField(char* dst, size_t cap, const char* src, size_t n) {
    if (n >= cap) n = cap - 1;
    if (n) std::memcpy(dst, src, n);
    dst[n] = '\0';
  }

  const Param* find(const char* key) const {
    if (!key) return nullptr;
    for (int i = 0; i < n_; ++i) {
      if (std::strcmp(items_[i].key, key) == 0) return &items_[i];
    }
    return nullptr;
  }

  Param items_[kMax];
  int n_ = 0;
};

inline bool parseIntStrict(const char* s, long* out) {
  if (!s || !*s || !out) return false;
  const char* p = s;
  bool neg = false;
  if (*p == '-') {
    neg = true;
    ++p;
  }
  if (!*p) return false;
  long v = 0;
  for (; *p; ++p) {
    if (*p < '0' || *p > '9') return false;
    v = v * 10 + (*p - '0');
    if (v > 1000000L) return false;  // nothing in this API is bigger
  }
  *out = neg ? -v : v;
  return true;
}

// --- registry ---------------------------------------------------------------

// One row per page control (or page poll). `handler` is the function the page
// calls; `client_only` rows have no path because they never reach the device.
struct ActionDef {
  const char* handler;    // onclick/onchange function in data/index.html / app.js
  const char* control;    // what the user touches
  const char* action;     // stable id, "client_only" when there is no endpoint
  Method method;
  const char* path;       // "" for client_only
  const char* summary;
};

inline constexpr ActionDef kActions[] = {
    // Controls that change device or race state.
    {"startRace", "Start Race", "start_race", Method::Post, "/api/start_race",
     "arm the race and clear lap data"},
    {"stopRace", "Stop Race", "stop_race", Method::Post, "/api/stop_race",
     "disarm the race"},
    {"clearLaps", "Clear Laps", "clear_laps", Method::Post, "/api/clear_laps",
     "drop lap data on every seat"},
    {"toggleAudio", "Audio On/Off", "audio_set", Method::Post, "/api/audio",
     "remember the audio setting and apply it"},
    {"testAudio", "Test Audio", "audio_test", Method::Post, "/api/audio/test",
     "play a test tone on the device"},
    {"downloadRaceData", "Download Race Data", "race_export", Method::Get, "/api/race_export",
     "laps + RSSI history as JSON or CSV"},
    {"updateChannels", "FPV Band select", "channels", Method::Get, "/api/get_channels",
     "band/channel table, optionally one band"},
    {"setFrequency", "Channel select", "set_frequency", Method::Post, "/api/set_frequency",
     "tune the selected pilot's frequency"},
    {"setFrequency", "Channel select (pilot selected)", "set_seat_frequency", Method::Post, "/api/set_seat_frequency",
     "tune one C5 seat"},
    {"updateThresholdServer", "Threshold slider", "set_threshold", Method::Post, "/api/set_threshold",
     "set the threshold (ENTER = threshold, EXIT = threshold - 6); with seat=N as that pilot's override (clear=1 drops it)"},
    {"calibrateNow", "Measure noise floor", "calibrate", Method::Post, "/api/calibrate",
     "sample the idle floor and derive thresholds"},
    {"selectSeat", "Pilot tile", "select_seat", Method::Post, "/api/select_seat",
     "choose the pilot the settings act on"},
    {"setView", "Pilots/Timer toggle", "view_set", Method::Post, "/api/view",
     "remember the page view"},
    {"setPilots", "Pilots select / ask at boot / boot pilot prompt", "pilots_set", Method::Post,
     "/api/pilots", "pilots to track (1-8), whether to ask at boot, and the prompt's don't-ask-again box"},
    {"setCountdown", "Start countdown select", "countdown_set", Method::Post, "/api/countdown",
     "countdown before a race starts: 5, 10 or 15 seconds"},
    // Reads the page polls as part of its normal refresh.
    {"updateData", "status poll", "status", Method::Get, "/api/status",
     "device state"},
    {"updateData", "laps poll", "laps", Method::Get, "/api/laps",
     "lap list"},
    {"renderSeatLaps", "Laps by pilot", "seat_laps", Method::Get, "/api/seat_laps",
     "last laps per seat"},
    // Handlers that only touch the page.
    {"toggleConfig", "Configuration header", "client_only", Method::Get, "",
     "accordion: presentation state, no device state"},
    {"updateThresholdVisual", "Threshold slider (label)", "client_only", Method::Get, "",
     "label and derived-exit preview; the change event posts set_threshold"},
};

inline constexpr int kActionCount = static_cast<int>(sizeof(kActions) / sizeof(kActions[0]));

inline const ActionDef* findAction(const char* handler) {
  if (!handler) return nullptr;
  for (int i = 0; i < kActionCount; ++i) {
    if (!std::strcmp(kActions[i].handler, handler)) return &kActions[i];
  }
  return nullptr;
}

inline const ActionDef* findActionByPath(Method m, const char* path) {
  if (!path) return nullptr;
  for (int i = 0; i < kActionCount; ++i) {
    if (!kActions[i].path[0]) continue;
    if (kActions[i].method == m && !std::strcmp(kActions[i].path, path)) return &kActions[i];
  }
  return nullptr;
}

inline const ActionDef* findAnyActionByPath(const char* path) {
  if (!path) return nullptr;
  for (int i = 0; i < kActionCount; ++i) {
    if (kActions[i].path[0] && !std::strcmp(kActions[i].path, path)) return &kActions[i];
  }
  return nullptr;
}

// --- request / response -----------------------------------------------------

struct Request {
  Method method = Method::Get;
  const char* path = "";
  const char* query = nullptr;  // "a=1&b=2", may be null
  const char* body = nullptr;   // form-urlencoded, may be null
};

struct Response {
  int status = 404;
  const char* content_type = "application/json";
  std::string body = "{\"error\":\"not_found\"}";
};

// What the API needs from the firmware. WebServerManager implements it over
// Session / SfLink; the host tests implement it over a recording fake. Every
// method is plain C++ so the interface compiles on both sides.
class Backend {
 public:
  virtual ~Backend() {}

  // Seats the node is running (2..8). 0 when there is no session yet.
  virtual uint8_t seatCount() const = 0;

  virtual void startRace() = 0;
  virtual void stopRace() = 0;
  virtual void clearLaps() = 0;

  // The page's channel select, without a seat parameter: the selected pilot.
  virtual bool setFrequency(uint16_t mhz) = 0;
  // One seat. False when no link is up right now (-> 409 link_not_c5).
  virtual bool setSeatFrequency(uint8_t seat, uint16_t mhz) = 0;

  // Stores the pair and pushes it to every seat. *pushed reports whether a
  // daughterboard actually received it.
  virtual void setThresholds(uint8_t enter, uint8_t exit, bool* pushed) = 0;

  // One pilot's own ENTER/EXIT override. enter == 0 clears it (the seat follows
  // the global pair again). False when the seat is outside the active pilot
  // count (-> 409 seat_not_active); *pushed reports whether the daughterboard
  // took the pair.
  virtual bool setSeatThresholds(uint8_t seat, uint8_t enter, uint8_t exit, bool* pushed) = 0;

  // Samples the idle floor for ~2 s (blocking) and applies the derived pair.
  virtual bool calibrate(uint8_t* floor_rssi, sf::ThresholdPair* out) = 0;

  virtual bool selectSeat(uint8_t seat) = 0;

  virtual bool audioEnabled() const = 0;
  virtual void setAudioEnabled(bool on) = 0;
  virtual bool testAudio() = 0;  // true when hardware played something

  virtual const char* view() const = 0;  // "pilots" | "timer"
  virtual bool setView(const char* view) = 0;

  // How many pilots the board tracks (1..8). Persisted; the seat table sent to
  // the daughterboard and the number of tiles both follow it.
  virtual bool setPilotCount(uint8_t count) = 0;
  // Whether "How many pilots?" is asked at every boot (sfos/pilots_ask). The
  // touchscreen welcome and the web page's prompt both ask it; "don't ask
  // again" on either clears it.
  virtual bool pilotsAsk() const = 0;
  virtual bool setPilotsAsk(bool ask) = 0;

  // Start countdown before a race: 5, 10 or 15 seconds (sfos/countdown).
  virtual uint8_t countdownSeconds() const = 0;
  virtual bool setCountdownSeconds(uint8_t seconds) = 0;
};

// --- actions ----------------------------------------------------------------
// One function per POST action. A reply is `Reply r("status_word")`, the fields,
// and `return r.done()`; a refusal is `return fail(400, "code")`.

namespace detail {

inline Response fail(int status, const char* code) {
  Response r;
  char buf[96];
  Writer w(buf, sizeof(buf));
  w.obj();
  w.kv("error", code);
  w.ch('}');
  r.status = status;
  r.body = w.c_str();
  return r;
}

class Reply {
 public:
  explicit Reply(const char* status) : w(buf_, sizeof(buf_)) {
    w.obj();
    if (status) w.kv("status", status);
  }
  Response done() {
    w.ch('}');
    if (!w.ok()) return fail(500, "response_too_large");
    Response r;
    r.status = 200;
    r.body = w.c_str();
    return r;
  }

 private:
  char buf_[224];

 public:
  Writer w;
};

inline Response startRace(const Params&, Backend& b) {
  b.startRace();
  return Reply("race_started").done();
}

inline Response stopRace(const Params&, Backend& b) {
  b.stopRace();
  return Reply("race_stopped").done();
}

inline Response clearLaps(const Params&, Backend& b) {
  b.clearLaps();
  return Reply("laps_cleared").done();
}

inline bool getSeat(const Params& p, long* seat) {
  return p.getInt("seat", 0, cfg::kMaxSeats - 1, seat);
}

// A valid frequency the link could not deliver is a link problem, not a bad
// parameter: 409, for the selected pilot and for an explicit seat alike.
inline Response setFrequency(const Params& p, Backend& b) {
  long mhz = 0;
  if (!p.has("frequency")) return fail(400, "missing_frequency");
  if (!p.getInt("frequency", cfg::kSeatFreqMin, cfg::kSeatFreqMax, &mhz)) {
    return fail(400, "invalid_frequency");
  }
  if (!b.setFrequency(static_cast<uint16_t>(mhz))) return fail(409, "link_not_c5");
  Reply r("frequency_set");
  r.w.kvInt("frequency", mhz);
  return r.done();
}

inline Response setSeatFrequency(const Params& p, Backend& b) {
  long seat = -1;
  long mhz = 0;
  if (!p.has("seat") || !p.has("frequency")) return fail(400, "missing_seat_or_frequency");
  if (!getSeat(p, &seat)) return fail(400, "invalid_seat");
  if (!p.getInt("frequency", cfg::kSeatFreqMin, cfg::kSeatFreqMax, &mhz)) {
    return fail(400, "invalid_frequency");
  }
  if (!b.setSeatFrequency(static_cast<uint8_t>(seat), static_cast<uint16_t>(mhz))) {
    return fail(409, "link_not_c5");
  }
  Reply r("seat_frequency_set");
  r.w.kvInt("seat", seat);
  r.w.kvInt("frequency", mhz);
  return r.done();
}

// seat=N makes the request that pilot's own override instead of the global
// pair; clear=1 (with seat) drops the override so the seat follows the global
// pair again.
inline Response setThreshold(const Params& p, Backend& b) {
  long seat = -1;
  if (p.has("seat") && !getSeat(p, &seat)) return fail(400, "invalid_seat");
  const uint8_t seat8 = static_cast<uint8_t>(seat);
  bool clear = false;
  if (p.has("clear") && !p.getFlag("clear", &clear)) return fail(400, "invalid_clear");

  bool pushed = false;
  if (seat >= 0 && clear) {
    if (!b.setSeatThresholds(seat8, 0, 0, &pushed)) return fail(409, "seat_not_active");
    Reply r("seat_threshold_cleared");
    r.w.kvInt("seat", seat);
    r.w.kvBool("override", false);
    r.w.kvBool("pushed", pushed);
    return r.done();
  }

  long enter = 0;
  long exit = 0;
  bool single = false;
  if (p.has("enter_rssi") && p.has("exit_rssi")) {
    // Raw pair, kept for scripts and experiments (the UI never sends it).
    if (!p.getInt("enter_rssi", 0, 255, &enter) || !p.getInt("exit_rssi", 0, 255, &exit)) {
      return fail(400, "invalid_threshold");
    }
  } else if (p.has("threshold")) {
    // The setting as the user sees it: ONE number, ENTER = threshold and
    // EXIT = threshold - kExitGap (the gap calibration derives as well).
    long t = 0;
    if (!p.getInt("threshold", 0, 255, &t)) return fail(400, "invalid_threshold");
    const sf::StoredThresholds pair = sf::thresholdsFromEnter(static_cast<uint8_t>(t));
    enter = pair.enter;
    exit = pair.exit;
    single = true;
  } else {
    return fail(400, "missing_threshold");
  }
  if (enter <= exit) return fail(400, "invalid_threshold");  // no hysteresis at all

  const uint8_t enter8 = static_cast<uint8_t>(enter);
  const uint8_t exit8 = static_cast<uint8_t>(exit);
  if (seat >= 0) {
    if (!b.setSeatThresholds(seat8, enter8, exit8, &pushed)) return fail(409, "seat_not_active");
  } else {
    b.setThresholds(enter8, exit8, &pushed);
  }
  Reply r(seat >= 0 ? "seat_threshold_set" : "threshold_set");
  if (seat >= 0) {
    r.w.kvInt("seat", seat);
    r.w.kvBool("override", true);
  }
  if (single) r.w.kvInt("threshold", enter);
  r.w.kvInt("enter_rssi", enter);
  r.w.kvInt("exit_rssi", exit);
  r.w.kvBool("pushed", pushed);
  return r.done();
}

inline Response calibrate(const Params&, Backend& b) {
  if (b.seatCount() == 0) return fail(409, "no_seats");
  uint8_t floor_rssi = 0;
  sf::ThresholdPair pair;
  if (!b.calibrate(&floor_rssi, &pair)) return fail(500, "calibration_failed");
  Reply r("calibrated");
  r.w.kvUInt("floor_rssi", floor_rssi);
  r.w.kvInt("enter_rssi", pair.enter);
  r.w.kvInt("exit_rssi", pair.exit);
  if (pair.floor_high) r.w.kv("warning", "floor_high");
  return r.done();
}

inline Response selectSeat(const Params& p, Backend& b) {
  long seat = -1;
  if (!getSeat(p, &seat) || seat >= b.seatCount()) return fail(400, "invalid_seat");
  if (!b.selectSeat(static_cast<uint8_t>(seat))) return fail(503, "no_session");
  Reply r(nullptr);
  r.w.kvInt("selected_seat", seat);
  return r.done();
}

inline Response setAudio(const Params& p, Backend& b) {
  bool on = false;
  if (!p.has("enabled")) return fail(400, "missing_enabled");
  if (!p.getFlag("enabled", &on)) return fail(400, "invalid_enabled");
  b.setAudioEnabled(on);
  Reply r("audio_set");
  r.w.kvBool("enabled", b.audioEnabled());
  return r.done();
}

inline Response testAudio(const Params&, Backend& b) {
  Reply r("audio_test");
  r.w.kvBool("played", b.testAudio());
  return r.done();
}

inline Response setView(const Params& p, Backend& b) {
  const char* v = p.getString("view");
  if (!v) return fail(400, "missing_view");
  if (std::strcmp(v, "pilots") != 0 && std::strcmp(v, "timer") != 0) {
    return fail(400, "invalid_view");
  }
  if (!b.setView(v)) return fail(500, "view_not_saved");
  Reply r("view_set");
  r.w.kv("view", b.view() ? b.view() : "pilots");
  return r.done();
}

inline Response setPilots(const Params& p, Backend& b) {
  const bool has_count = p.has("pilots");
  const bool has_ask = p.has("ask");
  long n = 0;
  bool ask = true;
  // Validate both before applying either, so a bad "ask" cannot leave a
  // half-applied count behind.
  if (!has_count && !has_ask) return fail(400, "missing_pilots");
  if (has_count && !p.getInt("pilots", 1, cfg::kMaxSeats, &n)) return fail(400, "invalid_pilots");
  if (has_ask && !p.getFlag("ask", &ask)) return fail(400, "invalid_ask");
  if (has_count && !b.setPilotCount(static_cast<uint8_t>(n))) return fail(500, "pilots_not_saved");
  if (has_ask && !b.setPilotsAsk(ask)) return fail(500, "pilots_ask_not_saved");
  Reply r("pilots_set");
  r.w.kvUInt("pilots", b.seatCount());
  r.w.kvBool("ask", b.pilotsAsk());
  return r.done();
}

inline Response setCountdown(const Params& p, Backend& b) {
  long s = 0;
  if (!p.has("seconds")) return fail(400, "missing_seconds");
  if (!p.getInt("seconds", 0, 255, &s) || !cfg::isCountdown(static_cast<uint8_t>(s))) {
    return fail(400, "invalid_countdown");
  }
  if (!b.setCountdownSeconds(static_cast<uint8_t>(s))) return fail(500, "countdown_not_saved");
  Reply r("countdown_set");
  r.w.kvUInt("seconds", b.countdownSeconds());
  return r.done();
}

struct Handler {
  const char* action;  // ActionDef::action
  Response (*run)(const Params&, Backend&);
};

inline constexpr Handler kHandlers[] = {
    {"start_race", startRace},
    {"stop_race", stopRace},
    {"clear_laps", clearLaps},
    {"set_frequency", setFrequency},
    {"set_seat_frequency", setSeatFrequency},
    {"set_threshold", setThreshold},
    {"calibrate", calibrate},
    {"select_seat", selectSeat},
    {"audio_set", setAudio},
    {"audio_test", testAudio},
    {"view_set", setView},
    {"pilots_set", setPilots},
    {"countdown_set", setCountdown},
};

}  // namespace detail

// Serves every POST action in the registry. The reads are built by the
// formatters in web_json.h, never here.
inline Response dispatch(const Request& req, Backend& backend) {
  const char* path = req.path ? req.path : "";
  // A registered path answers 405 to the wrong verb; an unregistered one 404.
  if (!findAnyActionByPath(path)) return detail::fail(404, "not_found");
  const ActionDef* action = findActionByPath(req.method, path);
  if (!action) return detail::fail(405, "method_not_allowed");

  Params p;
  p.parse(req.body);   // body first, so a form field beats a duplicate in the query
  p.parse(req.query);
  for (const detail::Handler& h : detail::kHandlers) {
    if (!std::strcmp(h.action, action->action)) return h.run(p, backend);
  }
  return detail::fail(404, "not_found");
}

}  // namespace api
