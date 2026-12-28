#include <unity.h>

#include <cstring>
#include <string>

#include "web/web_api.h"

namespace {

struct FakeBackend : api::Backend {
  uint8_t seat_count = 8;
  int starts = 0;
  int stops = 0;
  int clears = 0;
  uint16_t last_freq = 0;
  int last_seat = -1;
  uint8_t last_enter = 0;
  uint8_t last_exit = 0;
  bool pushed = true;
  bool link_up = true;
  bool audio = true;
  bool test_audio_result = true;
  bool select_result = true;
  int selected = -1;
  uint8_t floor = 118;
  sf::ThresholdPair pair{128, 122, false};
  bool calibrate_ok = true;
  std::string view_ = "pilots";
  uint8_t pilots = 8;
  bool pilot_saved = true;
  bool pilots_ask = true;
  bool ask_saved = true;

  uint8_t seatCount() const override { return seat_count; }
  void startRace() override { ++starts; }
  void stopRace() override { ++stops; }
  void clearLaps() override { ++clears; }
  bool setFrequency(uint16_t mhz) override {
    last_freq = mhz;
    return link_up;
  }
  bool setSeatFrequency(uint8_t seat, uint16_t mhz) override {
    last_seat = seat;
    last_freq = mhz;
    return link_up;
  }
  void setThresholds(uint8_t enter, uint8_t exit, bool* p) override {
    last_enter = enter;
    last_exit = exit;
    if (p) *p = pushed;
  }
  uint8_t seat_thr_enter = 0;
  uint8_t seat_thr_exit = 0;
  bool seat_thr_override = false;
  bool setSeatThresholds(uint8_t seat, uint8_t enter, uint8_t exit, bool* p) override {
    if (seat >= seat_count) return false;   // outside the active pilots
    last_seat = seat;
    seat_thr_enter = enter;
    seat_thr_exit = exit;
    seat_thr_override = enter != 0;
    if (p) *p = pushed;
    return true;
  }
  bool calibrate(uint8_t* f, sf::ThresholdPair* out) override {
    if (!calibrate_ok) return false;
    if (f) *f = floor;
    if (out) *out = pair;
    return true;
  }
  bool selectSeat(uint8_t seat) override {
    selected = seat;
    return select_result;
  }
  bool audioEnabled() const override { return audio; }
  void setAudioEnabled(bool on) override { audio = on; }
  bool testAudio() override { return test_audio_result; }
  const char* view() const override { return view_.c_str(); }
  bool setView(const char* v) override {
    view_ = v;
    return true;
  }
  bool setPilotCount(uint8_t count) override {
    if (!pilot_saved) return false;
    pilots = count;
    seat_count = count;  // the real backend reports the new count as seat_count
    return true;
  }
  uint8_t countdown = 5;
  bool countdown_saved = true;
  uint8_t countdownSeconds() const override { return countdown; }
  bool setCountdownSeconds(uint8_t s) override {
    if (!countdown_saved) return false;
    countdown = s;
    return true;
  }
  bool pilotsAsk() const override { return pilots_ask; }
  bool setPilotsAsk(bool ask) override {
    if (!ask_saved) return false;
    pilots_ask = ask;
    return true;
  }
};

api::Response post(const char* path, const char* body, FakeBackend& b) {
  api::Request r;
  r.method = api::Method::Post;
  r.path = path;
  r.body = body;
  return api::dispatch(r, b);
}

api::Response get(const char* path, const char* query, FakeBackend& b) {
  api::Request r;
  r.method = api::Method::Get;
  r.path = path;
  r.query = query;
  return api::dispatch(r, b);
}

}  // namespace

void test_web_api_params(void) {
  api::Params p;
  p.parse("?seat=3&frequency=5800&band=R");
  TEST_ASSERT_EQUAL_INT(3, p.count());
  long v = 0;
  TEST_ASSERT_TRUE(p.getInt("seat", 0, 7, &v));
  TEST_ASSERT_EQUAL_INT(3, v);
  TEST_ASSERT_TRUE(p.getInt("frequency", 5000, 6000, &v));
  TEST_ASSERT_EQUAL_INT(5800, v);
  TEST_ASSERT_EQUAL_STRING("R", p.getString("band"));
  TEST_ASSERT_FALSE(p.getInt("frequency", 5000, 5799, &v));  // out of range
  TEST_ASSERT_FALSE(p.has("missing"));

  // Garbage is not zero. std::atoi would have accepted all of these.
  api::Params q;
  q.parse("frequency=58x0&seat=&enter_rssi=12abc&exit_rssi=-5");
  long w = 99;
  TEST_ASSERT_FALSE(q.getInt("frequency", 0, 9999, &w));
  TEST_ASSERT_FALSE(q.getInt("seat", 0, 9999, &w));
  TEST_ASSERT_FALSE(q.getInt("enter_rssi", 0, 9999, &w));
  TEST_ASSERT_TRUE(q.getInt("exit_rssi", -10, 9999, &w));
  TEST_ASSERT_EQUAL_INT(-5, w);

  // A bare key, an empty segment and a key with no '=' do not crash or lie.
  api::Params r;
  r.parse("&&flag&x=1");
  TEST_ASSERT_EQUAL_INT(2, r.count());
  TEST_ASSERT_TRUE(r.has("flag"));
  TEST_ASSERT_EQUAL_STRING("", r.getString("flag"));
  TEST_ASSERT_EQUAL_STRING("1", r.getString("x"));

  // A value longer than the slot is truncated, never overruns it.
  api::Params s;
  s.parse("band=ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ABCDEFGHIJ");
  TEST_ASSERT_EQUAL_INT(39, (int)strlen(s.getString("band")));

  // The bag is bounded: 20 parameters in, 12 kept.
  api::Params t;
  t.parse("a=1&b=2&c=3&d=4&e=5&f=6&g=7&h=8&i=9&j=10&k=11&l=12&m=13&n=14");
  TEST_ASSERT_EQUAL_INT(12, t.count());

  bool flag = false;
  api::Params f;
  f.parse("enabled=1");
  TEST_ASSERT_TRUE(f.getFlag("enabled", &flag));
  TEST_ASSERT_TRUE(flag);
  f.parse("enabled=off");
  TEST_ASSERT_TRUE(f.getFlag("enabled", &flag));  // first match wins
  TEST_ASSERT_TRUE(flag);
  api::Params g;
  g.parse("enabled=yes");
  TEST_ASSERT_FALSE(g.getFlag("enabled", &flag));
}

void test_web_api_registry_is_consistent(void) {
  TEST_ASSERT_TRUE(api::kActionCount > 15);
  for (int i = 0; i < api::kActionCount; ++i) {
    const api::ActionDef& a = api::kActions[i];
    TEST_ASSERT_NOT_NULL(a.handler);
    TEST_ASSERT_NOT_NULL(a.action);
    TEST_ASSERT_NOT_NULL(a.summary);
    const bool client_only = std::strcmp(a.action, "client_only") == 0;
    TEST_ASSERT_EQUAL_INT(client_only, a.path[0] == '\0');
    if (!client_only) TEST_ASSERT_EQUAL_INT(0, std::strncmp(a.path, "/api/", 5));
    // No action id may name two different endpoints.
    for (int j = i + 1; j < api::kActionCount; ++j) {
      if (std::strcmp(a.action, api::kActions[j].action) == 0) {
        TEST_ASSERT_EQUAL_STRING(a.path, api::kActions[j].path);
        TEST_ASSERT_TRUE(a.method == api::kActions[j].method);
      }
    }
    TEST_ASSERT_TRUE(api::findAction(a.handler) != nullptr);
    if (!client_only) {
      TEST_ASSERT_TRUE(api::findActionByPath(a.method, a.path) != nullptr);
      TEST_ASSERT_TRUE(api::findAnyActionByPath(a.path) != nullptr);
    }
  }
  TEST_ASSERT_NULL(api::findAction("noSuchHandler"));
  TEST_ASSERT_NULL(api::findAnyActionByPath("/api/nope"));
}

void test_web_api_race_control(void) {
  FakeBackend b;
  api::Response r = post("/api/start_race", "", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"race_started\"}", r.body.c_str());
  TEST_ASSERT_EQUAL_INT(1, b.starts);

  r = post("/api/stop_race", nullptr, b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"race_stopped\"}", r.body.c_str());
  TEST_ASSERT_EQUAL_INT(1, b.stops);

  r = post("/api/clear_laps", "", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"laps_cleared\"}", r.body.c_str());
  TEST_ASSERT_EQUAL_INT(1, b.clears);
}

void test_web_api_unknown_path_and_wrong_verb(void) {
  FakeBackend b;
  api::Response r = post("/api/does_not_exist", "", b);
  TEST_ASSERT_EQUAL_INT(404, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"not_found\"}", r.body.c_str());

  // A read path refuses a POST, a control path refuses a GET.
  r = post("/api/status", "", b);
  TEST_ASSERT_EQUAL_INT(405, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"method_not_allowed\"}", r.body.c_str());
  r = get("/api/start_race", nullptr, b);
  TEST_ASSERT_EQUAL_INT(405, r.status);
  TEST_ASSERT_EQUAL_INT(0, b.starts);
}

void test_web_api_set_frequency(void) {
  FakeBackend b;
  api::Response r = post("/api/set_frequency", "", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"missing_frequency\"}", r.body.c_str());

  r = post("/api/set_frequency", "frequency=4999", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  r = post("/api/set_frequency", "frequency=6001", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  r = post("/api/set_frequency", "frequency=58oo", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_frequency\"}", r.body.c_str());

  r = post("/api/set_frequency", "frequency=5800", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"frequency_set\",\"frequency\":5800}", r.body.c_str());
  TEST_ASSERT_EQUAL_UINT16(5800, b.last_freq);

  // The node's window (5000..6000, LowRace included) is what the control takes.
  TEST_ASSERT_EQUAL_INT(200, post("/api/set_frequency", "frequency=5362", b).status);
  TEST_ASSERT_EQUAL_INT(200, post("/api/set_frequency", "frequency=6000", b).status);

  // A valid frequency the link could not deliver is 409 link_not_c5, not 400
  // invalid_frequency (the old code merged the two).
  b.link_up = false;
  r = post("/api/set_frequency", "frequency=5800", b);
  TEST_ASSERT_EQUAL_INT(409, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"link_not_c5\"}", r.body.c_str());
  b.link_up = true;
}

void test_web_api_set_seat_frequency(void) {
  FakeBackend b;
  api::Response r = post("/api/set_seat_frequency", "seat=0", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"missing_seat_or_frequency\"}", r.body.c_str());

  r = post("/api/set_seat_frequency", "seat=8&frequency=5800", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_seat\"}", r.body.c_str());

  r = post("/api/set_seat_frequency", "seat=2&frequency=4999", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_frequency\"}", r.body.c_str());
  r = post("/api/set_seat_frequency", "seat=2&frequency=6001", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);

  // LowRace L1 = 5362 is well below Raceband and the node tunes it.
  r = post("/api/set_seat_frequency", "seat=1&frequency=5362", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING(
      "{\"status\":\"seat_frequency_set\",\"seat\":1,\"frequency\":5362}", r.body.c_str());
  TEST_ASSERT_EQUAL_INT(1, b.last_seat);
  TEST_ASSERT_EQUAL_UINT16(5362, b.last_freq);

  r = post("/api/set_seat_frequency", "frequency=5800&seat=7", b);  // order must not matter
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_INT(7, b.last_seat);

  b.link_up = false;
  r = post("/api/set_seat_frequency", "seat=0&frequency=5800", b);
  TEST_ASSERT_EQUAL_INT(409, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"link_not_c5\"}", r.body.c_str());
}

void test_web_api_set_threshold(void) {
  FakeBackend b;
  api::Response r = post("/api/set_threshold", "", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"missing_threshold\"}", r.body.c_str());

  r = post("/api/set_threshold", "enter_rssi=120&exit_rssi=120", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_threshold\"}", r.body.c_str());
  r = post("/api/set_threshold", "enter_rssi=100&exit_rssi=120", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  r = post("/api/set_threshold", "enter_rssi=256&exit_rssi=100", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  r = post("/api/set_threshold", "enter_rssi=130", b);  // half a pair, no legacy key
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"missing_threshold\"}", r.body.c_str());

  r = post("/api/set_threshold", "enter_rssi=130&exit_rssi=118", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING(
      "{\"status\":\"threshold_set\",\"enter_rssi\":130,\"exit_rssi\":118,\"pushed\":true}",
      r.body.c_str());
  TEST_ASSERT_EQUAL_UINT8(130, b.last_enter);
  TEST_ASSERT_EQUAL_UINT8(118, b.last_exit);

  // The one-number setting: ENTER = threshold, EXIT = threshold - kExitGap (6),
  // the same gap calibration derives (floor+10 vs floor+4).
  r = post("/api/set_threshold", "threshold=120", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING(
      "{\"status\":\"threshold_set\",\"threshold\":120,\"enter_rssi\":120,\"exit_rssi\":114,"
      "\"pushed\":true}",
      r.body.c_str());
  TEST_ASSERT_EQUAL_UINT8(120, b.last_enter);
  TEST_ASSERT_EQUAL_UINT8(114, b.last_exit);

  r = post("/api/set_threshold", "threshold=7", b);  // smallest with exit > 0
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_UINT8(7, b.last_enter);
  TEST_ASSERT_EQUAL_UINT8(1, b.last_exit);

  // threshold 0 would leave enter == exit (no hysteresis): refused, not stored.
  r = post("/api/set_threshold", "threshold=0", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_threshold\"}", r.body.c_str());
  TEST_ASSERT_EQUAL_UINT8(7, b.last_enter);  // unchanged

  r = post("/api/set_threshold", "threshold=300", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);

  // A pair that could not be pushed still applies locally and says so.
  b.pushed = false;
  r = post("/api/set_threshold", "enter_rssi=140&exit_rssi=120", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_TRUE(strstr(r.body.c_str(), "\"pushed\":false") != nullptr);
}

// seat=N on the same endpoint is that pilot's own override; clear=1 drops it
// so the seat follows the global pair again.
void test_web_api_set_seat_threshold(void) {
  FakeBackend b;
  b.seat_count = 3;

  api::Response r = post("/api/set_threshold", "seat=1&enter_rssi=140&exit_rssi=120", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING(
      "{\"status\":\"seat_threshold_set\",\"seat\":1,\"override\":true,\"enter_rssi\":140,"
      "\"exit_rssi\":120,\"pushed\":true}",
      r.body.c_str());
  TEST_ASSERT_EQUAL_INT(1, b.last_seat);
  TEST_ASSERT_EQUAL_UINT8(140, b.seat_thr_enter);
  TEST_ASSERT_EQUAL_UINT8(120, b.seat_thr_exit);
  TEST_ASSERT_TRUE(b.seat_thr_override);

  // The one-number form works for an override too (exit = threshold - 6).
  r = post("/api/set_threshold", "seat=0&threshold=130", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING(
      "{\"status\":\"seat_threshold_set\",\"seat\":0,\"override\":true,\"threshold\":130,"
      "\"enter_rssi\":130,\"exit_rssi\":124,\"pushed\":true}",
      r.body.c_str());
  TEST_ASSERT_EQUAL_UINT8(130, b.seat_thr_enter);
  TEST_ASSERT_EQUAL_UINT8(124, b.seat_thr_exit);

  r = post("/api/set_threshold", "seat=0&clear=1", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING(
      "{\"status\":\"seat_threshold_cleared\",\"seat\":0,\"override\":false,\"pushed\":true}",
      r.body.c_str());
  TEST_ASSERT_EQUAL_UINT8(0, b.seat_thr_enter);
  TEST_ASSERT_FALSE(b.seat_thr_override);

  // Same validation as the global pair.
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_seat\"}",
                           post("/api/set_threshold", "seat=8&clear=1", b).body.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_seat\"}",
                           post("/api/set_threshold", "seat=x&clear=1", b).body.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_threshold\"}",
                           post("/api/set_threshold", "seat=1&enter_rssi=120&exit_rssi=120", b)
                               .body.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"missing_threshold\"}",
                           post("/api/set_threshold", "seat=1", b).body.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_clear\"}",
                           post("/api/set_threshold", "seat=1&clear=2", b).body.c_str());

  // A seat outside the active count is a 409, not a stored override.
  r = post("/api/set_threshold", "seat=5&enter_rssi=140&exit_rssi=120", b);
  TEST_ASSERT_EQUAL_INT(409, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"seat_not_active\"}", r.body.c_str());
  r = post("/api/set_threshold", "seat=5&clear=1", b);
  TEST_ASSERT_EQUAL_INT(409, r.status);

  // No seat parameter: still the global pair.
  b.seat_count = 8;
  r = post("/api/set_threshold", "enter_rssi=130&exit_rssi=118", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_TRUE(strstr(r.body.c_str(), "\"status\":\"threshold_set\"") != nullptr);
}

void test_web_api_calibrate(void) {
  FakeBackend b;
  b.seat_count = 0;
  api::Response r = post("/api/calibrate", "", b);
  r = post("/api/calibrate", "", b);
  TEST_ASSERT_EQUAL_INT(409, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"no_seats\"}", r.body.c_str());

  b.seat_count = 8;
  r = post("/api/calibrate", "", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING(
      "{\"status\":\"calibrated\",\"floor_rssi\":118,\"enter_rssi\":128,\"exit_rssi\":122}",
      r.body.c_str());

  b.floor = 130;
  b.pair = sf::deriveThresholds(130);
  r = post("/api/calibrate", "", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING(
      "{\"status\":\"calibrated\",\"floor_rssi\":130,\"enter_rssi\":140,\"exit_rssi\":134,"
      "\"warning\":\"floor_high\"}",
      r.body.c_str());

  b.calibrate_ok = false;
  r = post("/api/calibrate", "", b);
  TEST_ASSERT_EQUAL_INT(500, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"calibration_failed\"}", r.body.c_str());
}

void test_web_api_select_seat(void) {
  FakeBackend b;
  b.seat_count = 4;
  api::Response r = post("/api/select_seat", "", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_seat\"}", r.body.c_str());
  r = post("/api/select_seat", "seat=-1", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  r = post("/api/select_seat", "seat=8", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  // Only four seats exist right now: 4 is not selectable.
  r = post("/api/select_seat", "seat=4", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);

  r = post("/api/select_seat", "seat=3", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"selected_seat\":3}", r.body.c_str());
  TEST_ASSERT_EQUAL_INT(3, b.selected);

  b.select_result = false;
  r = post("/api/select_seat", "seat=1", b);
  TEST_ASSERT_EQUAL_INT(503, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"no_session\"}", r.body.c_str());
}

void test_web_api_audio_and_view(void) {
  FakeBackend b;
  // State is read from /api/status, not from these paths: they are writes only.
  TEST_ASSERT_EQUAL_INT(405, get("/api/audio", nullptr, b).status);

  api::Response r = post("/api/audio", "", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"missing_enabled\"}", r.body.c_str());
  r = post("/api/audio", "enabled=maybe", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_enabled\"}", r.body.c_str());

  r = post("/api/audio", "enabled=0", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"audio_set\",\"enabled\":false}", r.body.c_str());
  TEST_ASSERT_FALSE(b.audio);
  r = post("/api/audio", "enabled=true", b);
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"audio_set\",\"enabled\":true}", r.body.c_str());

  r = post("/api/audio/test", "", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"audio_test\",\"played\":true}", r.body.c_str());
  b.test_audio_result = false;  // no DAC on this board
  r = post("/api/audio/test", "", b);
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"audio_test\",\"played\":false}", r.body.c_str());

  r = post("/api/view", "", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"missing_view\"}", r.body.c_str());
  r = post("/api/view", "view=grid", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_view\"}", r.body.c_str());
  r = post("/api/view", "view=timer", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"view_set\",\"view\":\"timer\"}", r.body.c_str());
  TEST_ASSERT_EQUAL_STRING("timer", b.view_.c_str());
  TEST_ASSERT_EQUAL_INT(405, get("/api/view", nullptr, b).status);
}

void test_web_api_pilots(void) {
  FakeBackend b;
  api::Response r = post("/api/pilots", "", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"missing_pilots\"}", r.body.c_str());

  // 1..8 only: 0 and 9 exist no more than "two" or "3a" do.
  r = post("/api/pilots", "pilots=0", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_pilots\"}", r.body.c_str());
  TEST_ASSERT_EQUAL_INT(400, post("/api/pilots", "pilots=9", b).status);
  TEST_ASSERT_EQUAL_INT(400, post("/api/pilots", "pilots=two", b).status);
  TEST_ASSERT_EQUAL_INT(400, post("/api/pilots", "pilots=3a", b).status);
  TEST_ASSERT_EQUAL_UINT8(8, b.pilots);  // nothing reached the backend

  // ask is a flag; a bad one rejects the whole request before the count is
  // applied (no half-applied settings).
  r = post("/api/pilots", "pilots=3&ask=maybe", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_ask\"}", r.body.c_str());
  TEST_ASSERT_EQUAL_UINT8(8, b.pilots);
  TEST_ASSERT_TRUE(b.pilots_ask);

  r = post("/api/pilots", "pilots=1", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"pilots_set\",\"pilots\":1,\"ask\":true}", r.body.c_str());
  TEST_ASSERT_EQUAL_UINT8(1, b.pilots);

  r = post("/api/pilots", "pilots=8", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_UINT8(8, b.pilots);

  // ask only: the count is left alone, the response echoes what is in force.
  r = post("/api/pilots", "ask=0", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"pilots_set\",\"pilots\":8,\"ask\":false}",
                           r.body.c_str());
  TEST_ASSERT_EQUAL_UINT8(8, b.pilots);
  TEST_ASSERT_FALSE(b.pilots_ask);

  // Both together, the way the Configuration row posts them.
  r = post("/api/pilots", "pilots=4&ask=1", b);
  TEST_ASSERT_EQUAL_INT(200, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"pilots_set\",\"pilots\":4,\"ask\":true}",
                           r.body.c_str());
  TEST_ASSERT_EQUAL_UINT8(4, b.pilots);
  TEST_ASSERT_TRUE(b.pilots_ask);

  // A setting NVS refused to keep is a 500, not a silent success.
  b.pilot_saved = false;
  r = post("/api/pilots", "pilots=3", b);
  TEST_ASSERT_EQUAL_INT(500, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"pilots_not_saved\"}", r.body.c_str());
  b.pilot_saved = true;
  b.ask_saved = false;
  r = post("/api/pilots", "ask=1", b);
  TEST_ASSERT_EQUAL_INT(500, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"pilots_ask_not_saved\"}", r.body.c_str());
  b.ask_saved = true;

  TEST_ASSERT_EQUAL_INT(405, get("/api/pilots", nullptr, b).status);
}

// Start countdown: 5, 10 or 15 seconds only; anything else is refused before
// the backend sees it.
void test_web_api_set_countdown(void) {
  FakeBackend b;
  api::Response r = post("/api/countdown", "", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"missing_seconds\"}", r.body.c_str());

  r = post("/api/countdown", "seconds=7", b);
  TEST_ASSERT_EQUAL_INT(400, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"invalid_countdown\"}", r.body.c_str());
  TEST_ASSERT_EQUAL_INT(400, post("/api/countdown", "seconds=x", b).status);
  TEST_ASSERT_EQUAL_INT(400, post("/api/countdown", "seconds=0", b).status);
  TEST_ASSERT_EQUAL_INT(400, post("/api/countdown", "seconds=16", b).status);
  TEST_ASSERT_EQUAL_UINT8(5, b.countdown);   // nothing applied

  const uint8_t want[] = {10, 15, 5};
  for (uint8_t s : want) {
    char body[32];
    snprintf(body, sizeof(body), "seconds=%u", (unsigned)s);
    r = post("/api/countdown", body, b);
    TEST_ASSERT_EQUAL_INT(200, r.status);
    char expect[96];
    snprintf(expect, sizeof(expect), "{\"status\":\"countdown_set\",\"seconds\":%u}",
             (unsigned)s);
    TEST_ASSERT_EQUAL_STRING(expect, r.body.c_str());
    TEST_ASSERT_EQUAL_UINT8(s, b.countdown);
  }

  // A setting NVS refused to keep is a 500, not a silent success.
  b.countdown_saved = false;
  r = post("/api/countdown", "seconds=10", b);
  TEST_ASSERT_EQUAL_INT(500, r.status);
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"countdown_not_saved\"}", r.body.c_str());
  b.countdown_saved = true;

  TEST_ASSERT_EQUAL_INT(405, get("/api/countdown", nullptr, b).status);
}

// Every POST control in the registry must reach a handler: a path added to the
// table with no branch in dispatch() fails here rather than on the bench.
void test_web_api_every_post_action_is_dispatched(void) {
  struct Case {
    const char* path;
    const char* body;
  };
  const Case cases[] = {
      {"/api/start_race", ""},
      {"/api/stop_race", ""},
      {"/api/clear_laps", ""},
      {"/api/set_frequency", "frequency=5800"},
      {"/api/set_seat_frequency", "seat=0&frequency=5800"},
      {"/api/set_threshold", "enter_rssi=130&exit_rssi=118"},
      {"/api/calibrate", ""},
      {"/api/select_seat", "seat=0"},
      {"/api/audio", "enabled=1"},
      {"/api/audio/test", ""},
      {"/api/view", "view=pilots"},
      {"/api/pilots", "pilots=4"},
      {"/api/countdown", "seconds=10"},
  };
  int covered = 0;
  for (int i = 0; i < api::kActionCount; ++i) {
    const api::ActionDef& a = api::kActions[i];
    if (a.method != api::Method::Post || !a.path[0]) continue;
    bool found = false;
    for (const Case& c : cases) {
      if (std::strcmp(c.path, a.path) == 0) {
        found = true;
        FakeBackend b;
        api::Response r = post(a.path, c.body, b);
        TEST_ASSERT_TRUE_MESSAGE(r.status != 404 && r.status != 405, a.path);
        TEST_ASSERT_TRUE_MESSAGE(r.status == 200 || r.status >= 400, a.path);
      }
    }
    TEST_ASSERT_TRUE_MESSAGE(found, a.path);
    ++covered;
  }
  TEST_ASSERT_TRUE(covered >= 11);
}

// The GET-only paths are built by web_json.h and must not be POST-able; the
// writes must not be GET-able.
void test_web_api_get_paths(void) {
  FakeBackend b;
  TEST_ASSERT_EQUAL_INT(405, get("/api/audio", nullptr, b).status);
  TEST_ASSERT_EQUAL_INT(405, get("/api/view", nullptr, b).status);
  TEST_ASSERT_EQUAL_INT(405, get("/api/pilots", nullptr, b).status);
  TEST_ASSERT_EQUAL_INT(405, post("/api/laps", "", b).status);
  TEST_ASSERT_EQUAL_INT(405, post("/api/get_channels", "", b).status);
  TEST_ASSERT_EQUAL_INT(405, post("/api/race_export", "", b).status);
  TEST_ASSERT_EQUAL_INT(405, post("/api/seat_laps", "", b).status);
}
