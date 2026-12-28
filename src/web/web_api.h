// The web control API.
//
// One action per control the page offers. `kActions` is the registry: the
// page's onclick/onchange handlers resolve to an ActionDef here, and each
// ActionDef with a path is served either by dispatch() (POST controls, plus
// the two small GET state reads /api/audio and /api/view) or by the formatters
// in web_json.h (the response-sized reads). Two host tests keep the halves
// honest:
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
#include "config/settings_rules.h"
#include "web/calibration.h"
#include "web/json_writer.h"

namespace api {

enum class Method : uint8_t { Get = 0, Post = 1 };

// The range the C5 node accepts for one seat (T_SET_FREQ). Wider than the
// RX5808-era 5645..5945 window because LowRace starts at 5362.
inline constexpr int kSeatFreqMin = 5000;
inline constexpr int kSeatFreqMax = 6000;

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

namespace detail {

inline Response errorResponse(int status, const char* code) {
  Response r;
  r.status = status;
  char buf[96];
  Writer w(buf, sizeof(buf));
  w.ch('{');
  w.kv("error", code);
  w.ch('}');
  r.body = w.c_str();
  return r;
}

inline Response okResponse(const Writer& w) {
  Response r;
  if (!w.ok()) {
    r.status = 500;
    r.body = "{\"error\":\"response_too_large\"}";
    return r;
  }
  r.status = 200;
  r.body = w.c_str();
  return r;
}

}  // namespace detail

// Serves every POST action in the registry, plus GET /api/audio and
// GET /api/view. Bodies that need a response-sized buffer (status, laps,
// seat_laps, RSSI history, channels, export) are built by web_json.h instead.
inline Response dispatch(const Request& req, Backend& backend) {
  const char* path = req.path ? req.path : "";
  const bool post = req.method == Method::Post;

  // A registered path answers 405 to the wrong verb; an unregistered one 404.
  if (!findAnyActionByPath(path)) return detail::errorResponse(404, "not_found");
  if (!findActionByPath(req.method, path)) return detail::errorResponse(405, "method_not_allowed");

  Params p;
  p.parse(req.body);   // body first, so a form field beats a duplicate in the query
  p.parse(req.query);

  char buf[224];
  Writer w(buf, sizeof(buf));

  if (!std::strcmp(path, "/api/start_race")) {
    backend.startRace();
    w.ch('{');
    w.kv("status", "race_started");
    w.ch('}');
    return detail::okResponse(w);
  }

  if (!std::strcmp(path, "/api/stop_race")) {
    backend.stopRace();
    w.ch('{');
    w.kv("status", "race_stopped");
    w.ch('}');
    return detail::okResponse(w);
  }

  if (!std::strcmp(path, "/api/clear_laps")) {
    backend.clearLaps();
    w.ch('{');
    w.kv("status", "laps_cleared");
    w.ch('}');
    return detail::okResponse(w);
  }

  if (!std::strcmp(path, "/api/set_frequency")) {
    if (!p.has("frequency")) return detail::errorResponse(400, "missing_frequency");
    long mhz = 0;
    if (!p.getInt("frequency", kSeatFreqMin, kSeatFreqMax, &mhz)) {
      return detail::errorResponse(400, "invalid_frequency");
    }
    // A valid frequency the link could not deliver is a link problem, not a
    // bad parameter: the same 409 the seat variant answers.
    if (!backend.setFrequency(static_cast<uint16_t>(mhz))) {
      return detail::errorResponse(409, "link_not_c5");
    }
    w.ch('{');
    w.kv("status", "frequency_set");
    w.ch(',');
    w.kvInt("frequency", mhz);
    w.ch('}');
    return detail::okResponse(w);
  }

  if (!std::strcmp(path, "/api/set_seat_frequency")) {
    if (!p.has("seat") || !p.has("frequency")) {
      return detail::errorResponse(400, "missing_seat_or_frequency");
    }
    long seat = -1;
    long mhz = 0;
    if (!p.getInt("seat", 0, 7, &seat)) return detail::errorResponse(400, "invalid_seat");
    if (!p.getInt("frequency", kSeatFreqMin, kSeatFreqMax, &mhz)) {
      return detail::errorResponse(400, "invalid_frequency");
    }
    if (!backend.setSeatFrequency(static_cast<uint8_t>(seat), static_cast<uint16_t>(mhz))) {
      return detail::errorResponse(409, "link_not_c5");
    }
    w.ch('{');
    w.kv("status", "seat_frequency_set");
    w.ch(',');
    w.kvInt("seat", seat);
    w.ch(',');
    w.kvInt("frequency", mhz);
    w.ch('}');
    return detail::okResponse(w);
  }

  if (!std::strcmp(path, "/api/set_threshold")) {
    // seat=N makes the request that pilot's own override instead of the
    // global pair; clear=1 (with seat) drops the override so the seat follows
    // the global pair again.
    long seat = -1;
    if (p.has("seat") && !p.getInt("seat", 0, 7, &seat)) {
      return detail::errorResponse(400, "invalid_seat");
    }
    bool clear = false;
    if (p.has("clear") && !p.getFlag("clear", &clear)) {
      return detail::errorResponse(400, "invalid_clear");
    }
    if (seat >= 0 && clear) {
      bool pushed = false;
      if (!backend.setSeatThresholds(static_cast<uint8_t>(seat), 0, 0, &pushed)) {
        return detail::errorResponse(409, "seat_not_active");
      }
      w.ch('{');
      w.kv("status", "seat_threshold_cleared");
      w.ch(',');
      w.kvInt("seat", seat);
      w.ch(',');
      w.kvBool("override", false);
      w.ch(',');
      w.kvBool("pushed", pushed);
      w.ch('}');
      return detail::okResponse(w);
    }
    long enter = 0;
    long exit = 0;
    bool single = false;
    if (p.has("enter_rssi") && p.has("exit_rssi")) {
      // Raw pair, kept for scripts and experiments (the UI never sends it).
      if (!p.getInt("enter_rssi", 0, 255, &enter) || !p.getInt("exit_rssi", 0, 255, &exit) ||
          enter <= exit) {
        return detail::errorResponse(400, "invalid_threshold");
      }
    } else if (p.has("threshold")) {
      // The setting as the user sees it: ONE number, ENTER = threshold and
      // EXIT = threshold - kExitGap (the gap calibration derives as well).
      // Anything that would leave enter == exit (threshold 0) is refused.
      long t = 0;
      if (!p.getInt("threshold", 0, 255, &t)) {
        return detail::errorResponse(400, "invalid_threshold");
      }
      const sf::StoredThresholds pair = sf::thresholdsFromEnter(static_cast<uint8_t>(t));
      enter = pair.enter;
      exit = pair.exit;
      if (enter <= exit) {
        return detail::errorResponse(400, "invalid_threshold");
      }
      single = true;
    } else {
      return detail::errorResponse(400, "missing_threshold");
    }
    bool pushed = false;
    if (seat >= 0) {
      if (!backend.setSeatThresholds(static_cast<uint8_t>(seat), static_cast<uint8_t>(enter),
                                     static_cast<uint8_t>(exit), &pushed)) {
        return detail::errorResponse(409, "seat_not_active");
      }
      w.ch('{');
      w.kv("status", "seat_threshold_set");
      w.ch(',');
      w.kvInt("seat", seat);
      w.ch(',');
      w.kvBool("override", true);
      if (single) {
        w.ch(',');
        w.kvInt("threshold", enter);
      }
      w.ch(',');
      w.kvInt("enter_rssi", enter);
      w.ch(',');
      w.kvInt("exit_rssi", exit);
      w.ch(',');
      w.kvBool("pushed", pushed);
      w.ch('}');
      return detail::okResponse(w);
    }
    backend.setThresholds(static_cast<uint8_t>(enter), static_cast<uint8_t>(exit), &pushed);
    w.ch('{');
    w.kv("status", "threshold_set");
    if (single) {
      w.ch(',');
      w.kvInt("threshold", enter);
    }
    w.ch(',');
    w.kvInt("enter_rssi", enter);
    w.ch(',');
    w.kvInt("exit_rssi", exit);
    w.ch(',');
    w.kvBool("pushed", pushed);
    w.ch('}');
    return detail::okResponse(w);
  }

  if (!std::strcmp(path, "/api/calibrate")) {
    if (backend.seatCount() == 0) return detail::errorResponse(409, "no_seats");
    uint8_t floor_rssi = 0;
    sf::ThresholdPair pair;
    if (!backend.calibrate(&floor_rssi, &pair)) {
      return detail::errorResponse(500, "calibration_failed");
    }
    w.ch('{');
    w.kv("status", "calibrated");
    w.ch(',');
    w.kvUInt("floor_rssi", floor_rssi);
    w.ch(',');
    w.kvInt("enter_rssi", pair.enter);
    w.ch(',');
    w.kvInt("exit_rssi", pair.exit);
    if (pair.floor_high) {
      w.ch(',');
      w.kv("warning", "floor_high");
    }
    w.ch('}');
    return detail::okResponse(w);
  }

  if (!std::strcmp(path, "/api/select_seat")) {
    long seat = -1;
    if (!p.has("seat") || !p.getInt("seat", 0, 7, &seat) || seat >= backend.seatCount()) {
      return detail::errorResponse(400, "invalid_seat");
    }
    if (!backend.selectSeat(static_cast<uint8_t>(seat))) {
      return detail::errorResponse(503, "no_session");
    }
    w.ch('{');
    w.kvInt("selected_seat", seat);
    w.ch('}');
    return detail::okResponse(w);
  }

  if (!std::strcmp(path, "/api/audio")) {
    bool on = false;
    if (!p.has("enabled")) return detail::errorResponse(400, "missing_enabled");
    if (!p.getFlag("enabled", &on)) return detail::errorResponse(400, "invalid_enabled");
    backend.setAudioEnabled(on);
    w.ch('{');
    w.kv("status", "audio_set");
    w.ch(',');
    w.kvBool("enabled", backend.audioEnabled());
    w.ch('}');
    return detail::okResponse(w);
  }

  if (!std::strcmp(path, "/api/audio/test")) {
    const bool played = backend.testAudio();
    w.ch('{');
    w.kv("status", "audio_test");
    w.ch(',');
    w.kvBool("played", played);
    w.ch('}');
    return detail::okResponse(w);
  }

  if (!std::strcmp(path, "/api/view")) {
    const char* v = p.getString("view");
    if (!v) return detail::errorResponse(400, "missing_view");
    if (std::strcmp(v, "pilots") != 0 && std::strcmp(v, "timer") != 0) {
      return detail::errorResponse(400, "invalid_view");
    }
    if (!backend.setView(v)) return detail::errorResponse(500, "view_not_saved");
    w.ch('{');
    w.kv("status", "view_set");
    w.ch(',');
    w.kv("view", backend.view() ? backend.view() : "pilots");
    w.ch('}');
    return detail::okResponse(w);
  }

  if (!std::strcmp(path, "/api/pilots")) {
    const bool has_count = p.has("pilots");
    const bool has_ask = p.has("ask");
    if (!has_count && !has_ask) return detail::errorResponse(400, "missing_pilots");
    long n = 0;
    if (has_count && !p.getInt("pilots", 1, 8, &n)) {
      return detail::errorResponse(400, "invalid_pilots");
    }
    bool ask = true;
    if (has_ask && !p.getFlag("ask", &ask)) return detail::errorResponse(400, "invalid_ask");
    // Validate both before applying either, so a bad "ask" cannot leave a
    // half-applied count behind.
    if (has_count && !backend.setPilotCount(static_cast<uint8_t>(n))) {
      return detail::errorResponse(500, "pilots_not_saved");
    }
    if (has_ask && !backend.setPilotsAsk(ask)) {
      return detail::errorResponse(500, "pilots_ask_not_saved");
    }
    w.ch('{');
    w.kv("status", "pilots_set");
    w.ch(',');
    w.kvUInt("pilots", backend.seatCount());
    w.ch(',');
    w.kvBool("ask", backend.pilotsAsk());
    w.ch('}');
    return detail::okResponse(w);
  }

  if (!std::strcmp(path, "/api/countdown")) {
    if (!p.has("seconds")) return detail::errorResponse(400, "missing_seconds");
    long s = 0;
    // Only the three offered lengths: the touchscreen and the page both build
    // their countdown loop from this number.
    if (!p.getInt("seconds", 0, 255, &s) || (s != 5 && s != 10 && s != 15)) {
      return detail::errorResponse(400, "invalid_countdown");
    }
    if (!backend.setCountdownSeconds(static_cast<uint8_t>(s))) {
      return detail::errorResponse(500, "countdown_not_saved");
    }
    w.ch('{');
    w.kv("status", "countdown_set");
    w.ch(',');
    w.kvUInt("seconds", backend.countdownSeconds());
    w.ch('}');
    return detail::okResponse(w);
  }

  // Registered but served by a formatter (status, laps, seat_laps, channels,
  // race_export, rssi_history) - dispatch is never the handler for those.
  return detail::errorResponse(404, "not_found");
}

}  // namespace api
