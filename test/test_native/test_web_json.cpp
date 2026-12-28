#include <unity.h>

#include <cstring>

#include "web/web_json.h"

namespace {

constexpr size_t kStatusBuffer = 2048;   // JSON_STATUS_BUFFER_SIZE in web_server.cpp
constexpr size_t kSeatLapsBuffer = 2048; // handleSeatLaps' static buffer

api::StatusView fullStatus(void) {
  api::StatusView v;
  v.racing = true;
  v.lap_count = 12;
  v.uptime_ms = 1234567;
  v.rssi = 120;
  v.frequency = 5800;
  v.enter_rssi = 128;
  v.exit_rssi = 122;
  v.crossing = true;
  v.receiver = "c5";
  v.seats = 8;
  v.receiver_lost = false;
  v.seat_count = 8;
  v.race_active = true;
  v.selected_seat = 3;
  v.seat_detail_count = 8;
  for (uint8_t i = 0; i < 8; ++i) {
    v.seat_detail[i].index = i;
    v.seat_detail[i].rssi = 100 + i;
    v.seat_detail[i].peak = 200 - i;
    v.seat_detail[i].laps = 65535;
    v.seat_detail[i].mhz = 5917;
    v.seat_detail[i].last_lap_ms = 65535;
    v.seat_detail[i].best_lap_ms = 65535;
    v.seat_detail[i].enter_rssi = 128;
    v.seat_detail[i].exit_rssi = 122;
    v.seat_detail[i].thr_override = (i == 3);   // one pilot on its own pair
  }
  v.has_c5 = true;
  v.c5.connected = true;
  v.c5.fw_major = 1;
  v.c5.fw_minor = 3;
  v.c5.fw_patch = 0;
  v.c5.seats_max = 8;
  v.c5.seats_active = 8;
  v.c5.link_pair = 1;
  v.c5.frames_ok = 4294967295u;
  v.c5.transport = 2;
  v.has_battery = true;
  v.battery.voltage = 3.85f;
  v.battery.percentage = 68;
  v.battery.charging = true;
  v.audio_enabled = false;
  v.view = "timer";
  v.pilots_chosen = true;
  v.pilots_ask = false;
  v.pilots_pending = false;
  v.countdown = 10;
  v.firmware = "3.1.2";
  return v;
}

}  // namespace

void test_status_minimal_shape(void) {
  api::StatusView v;
  char buf[512];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatStatus(v, w));
  TEST_ASSERT_EQUAL_STRING(
      "{\"status\":\"ready\",\"lap_count\":0,\"uptime\":0,\"rssi\":0,\"frequency\":0,"
      "\"enter_rssi\":0,\"exit_rssi\":0,\"threshold\":0,\"crossing\":false,"
      "\"receiver\":\"none\",\"seats\":0,\"receiver_lost\":false,"
      "\"seat_count\":0,\"race_active\":false,\"selected_seat\":0,\"seats_detail\":[],"
      "\"audio_enabled\":true,\"view\":\"pilots\",\"pilots_chosen\":false,\"pilots_ask\":true,\""
      "pilots_pending\":false,\"countdown\":5}",
      buf);
  // The seat model is always there; c5/battery/firmware only when known.
  TEST_ASSERT_NULL(strstr(buf, "\"c5\""));
  TEST_ASSERT_NULL(strstr(buf, "\"battery\""));
  TEST_ASSERT_NULL(strstr(buf, "\"firmware\""));
}

// Eight seats with maximum lap fields must fit the 2 KB status buffer. The old
// builder gave up silently at 600 bytes of headroom and sent `"seats_detail":[`
// with no closing bracket.
void test_status_full_fits_two_kilobytes(void) {
  const api::StatusView v = fullStatus();
  char buf[kStatusBuffer];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatStatus(v, w));
  TEST_ASSERT_TRUE(w.ok());
  TEST_ASSERT_TRUE(w.size() < kStatusBuffer);

  TEST_ASSERT_NOT_NULL(strstr(buf, "\"receiver\":\"c5\""));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"seats\":8,\"receiver_lost\":false"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"seat_count\":8,\"race_active\":true,\"selected_seat\":3"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"seats_detail\":["));
  TEST_ASSERT_NOT_NULL(strstr(buf, "{\"s\":7,\"rssi\":107,\"laps\":65535,\"peak\":193,"
                                   "\"mhz\":5917,\"last_lap_ms\":65535,\"best_lap_ms\":65535,"
                                   "\"e\":128,\"x\":122,\"o\":false}]"));
  TEST_ASSERT_NOT_NULL(strstr(buf,
      "\"c5\":{\"connected\":true,\"fw\":\"1.3.0\",\"seats_max\":8,\"seats_active\":8,"
      "\"link_pair\":1,\"frames_ok\":4294967295,\"proto\":\"c5mk\"}"));
  TEST_ASSERT_NOT_NULL(strstr(buf,
      "\"battery\":{\"voltage\":3.85,\"percentage\":68,\"charging\":true}"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"audio_enabled\":false,\"view\":\"timer\",\"pilots_chosen\":true,\"pilots_ask\":false,\"pilots_pending\":false,\"countdown\":10,\"firmware\":\"3.1.2\""));
  TEST_ASSERT_EQUAL_CHAR('}', buf[w.size() - 1]);
}

void test_status_refuses_rather_than_truncates(void) {
  const api::StatusView v = fullStatus();
  char buf[400];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_FALSE(api::formatStatus(v, w));
  TEST_ASSERT_FALSE(w.ok());
  TEST_ASSERT_TRUE(strlen(buf) < sizeof(buf));
  // The buffer holds a prefix that stops mid-value: the document was never
  // closed, so a caller that ignored the return would not pass it off as JSON.
  TEST_ASSERT_TRUE(strlen(buf) > 0);
  TEST_ASSERT_NOT_EQUAL_CHAR('}', buf[strlen(buf) - 1]);
}

void test_status_caps_seat_detail_at_eight(void) {
  api::StatusView v;
  v.seat_count = 12;
  v.seat_detail_count = 12;  // a caller that counted wrong
  for (uint8_t i = 0; i < 8; ++i) v.seat_detail[i].index = i;
  char buf[kStatusBuffer];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatStatus(v, w));
  TEST_ASSERT_NOT_NULL(strstr(buf, "{\"s\":7,"));
  TEST_ASSERT_NULL(strstr(buf, "{\"s\":8,"));
  // The array still closes exactly once.
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"best_lap_ms\":0,\"e\":0,\"x\":0,\"o\":false}]"));
}

// Per-seat thresholds ride in seats_detail as e/x/o: effective pair (override
// else global) plus the override flag.
void test_status_seat_threshold_fields(void) {
  api::StatusView v;
  v.seat_count = 2;
  v.seat_detail_count = 2;
  v.seat_detail[0].index = 0;
  v.seat_detail[0].enter_rssi = 120;
  v.seat_detail[0].exit_rssi = 100;
  v.seat_detail[0].thr_override = false;
  v.seat_detail[1].index = 1;
  v.seat_detail[1].enter_rssi = 140;
  v.seat_detail[1].exit_rssi = 118;
  v.seat_detail[1].thr_override = true;
  char buf[kStatusBuffer];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatStatus(v, w));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"e\":120,\"x\":100,\"o\":false},{\"s\":1,"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"e\":140,\"x\":118,\"o\":true}]"));
}

void test_status_c5_proto_names(void) {
  api::StatusView v;
  v.has_c5 = true;
  char buf[512];
  for (uint8_t t = 0; t < 3; ++t) {
    v.c5.transport = t;
    api::Writer w(buf, sizeof(buf));
    TEST_ASSERT_TRUE(api::formatStatus(v, w));
    const char* want = t == 0 ? "\"proto\":\"none\"" : (t == 1 ? "\"proto\":\"sflink\"" : "\"proto\":\"c5mk\"");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(buf, want), want);
  }
}

void test_laps_rows_and_json(void) {
  const uint32_t ts[] = {10500, 16700, 22800};
  const uint8_t peaks[] = {210, 205, 199};
  api::LapRow rows[3];
  TEST_ASSERT_EQUAL_UINT(3, api::buildLapRows(ts, peaks, 3, 10000, rows, 3));
  TEST_ASSERT_EQUAL_UINT32(500, rows[0].lap_time_ms);   // from the race start
  TEST_ASSERT_EQUAL_UINT32(6200, rows[1].lap_time_ms);
  TEST_ASSERT_EQUAL_UINT32(6100, rows[2].lap_time_ms);
  TEST_ASSERT_EQUAL_UINT16(3, rows[2].lap_number);
  TEST_ASSERT_EQUAL_UINT8(205, rows[1].peak_rssi);

  // A lap timestamp earlier than the start clamps to 0 instead of wrapping.
  const uint32_t early[] = {9000, 9600};
  api::LapRow e[2];
  TEST_ASSERT_EQUAL_UINT(2, api::buildLapRows(early, peaks, 2, 10000, e, 2));
  TEST_ASSERT_EQUAL_UINT32(0, e[0].lap_time_ms);

  // The output array is a hard cap.
  api::LapRow one[1];
  TEST_ASSERT_EQUAL_UINT(1, api::buildLapRows(ts, peaks, 3, 10000, one, 1));

  char buf[512];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatLaps(rows, 2, w));
  TEST_ASSERT_EQUAL_STRING(
      "[{\"lap_number\":1,\"timestamp_ms\":10500,\"peak_rssi\":210,\"lap_time_ms\":500},"
      "{\"lap_number\":2,\"timestamp_ms\":16700,\"peak_rssi\":205,\"lap_time_ms\":6200}]",
      buf);

  api::Writer empty(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatLaps(rows, 0, empty));
  TEST_ASSERT_EQUAL_STRING("[]", buf);
}

void test_seat_laps_fits_its_buffer(void) {
  api::SeatLapsView seats[8];
  for (uint8_t i = 0; i < 8; ++i) {
    seats[i].seat = i;
    seats[i].count = 20;
    for (uint8_t k = 0; k < 20; ++k) seats[i].laps[k] = (uint16_t)(60000 + k * 111);
  }
  char buf[kSeatLapsBuffer];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatSeatLaps(seats, 8, w));
  TEST_ASSERT_TRUE(w.ok());
  TEST_ASSERT_TRUE(w.size() < kSeatLapsBuffer);
  TEST_ASSERT_NOT_NULL(strstr(buf, "{\"s\":0,\"laps\":[60000,60111,"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "{\"s\":7,\"laps\":["));
  TEST_ASSERT_EQUAL_CHAR('}', buf[w.size() - 1]);

  api::SeatLapsView one{};
  one.seat = 3;
  one.count = 2;
  one.laps[0] = 6000;
  one.laps[1] = 6100;
  api::Writer small(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatSeatLaps(&one, 1, small));
  TEST_ASSERT_EQUAL_STRING("{\"seats\":[{\"s\":3,\"laps\":[6000,6100]}]}", buf);

  api::Writer none(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatSeatLaps(nullptr, 0, none));
  TEST_ASSERT_EQUAL_STRING("{\"seats\":[]}", buf);

  // A count larger than the row holds is clamped, not read past.
  one.count = 200;
  api::Writer clamp(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatSeatLaps(&one, 1, clamp));
  TEST_ASSERT_NOT_NULL(strstr(buf, "[6000,6100,0,"));
  TEST_ASSERT_EQUAL_CHAR('}', buf[clamp.size() - 1]);
  TEST_ASSERT_EQUAL_CHAR(']', buf[clamp.size() - 2]);
}

void test_channels_come_from_the_band_table(void) {
  char buf[4096];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatChannels(nullptr, w));
  TEST_ASSERT_TRUE(w.ok());

  // Every band sf::kBandTable defines, with the labels the LCD uses.
  for (uint8_t b = 0; b < sf::kBandCount; ++b) {
    const char* name = sf::bandName(b);
    char key[16];
    snprintf(key, sizeof(key), "\"%s\":[", name);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(buf, key), key);
  }
  TEST_ASSERT_NOT_NULL(strstr(buf, "{\"channel\":\"R1\",\"frequency\":5658}"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "{\"channel\":\"R8\",\"frequency\":5917}"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "{\"channel\":\"L1\",\"frequency\":5362}"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "{\"channel\":\"L8\",\"frequency\":5621}"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "{\"channel\":\"A1\",\"frequency\":5865}"));

  // Every entry in the table appears: no hand-written copy left behind.
  char entry[48];
  for (uint8_t b = 0; b < sf::kBandCount; ++b) {
    for (uint8_t c = 0; c < sf::kChannelsPerBand; ++c) {
      snprintf(entry, sizeof(entry), "\"%s%u\",\"frequency\":%u", sf::bandName(b), c + 1,
               sf::kBandTable[b][c]);
      TEST_ASSERT_NOT_NULL_MESSAGE(strstr(buf, entry), entry);
    }
  }

  // One band only, with its name echoed back.
  api::Writer one(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatChannels("L", one));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"band\":\"L\""));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"L\":["));
  TEST_ASSERT_NULL(strstr(buf, "\"A\":["));
  TEST_ASSERT_NOT_NULL(strstr(buf, "{\"channel\":\"L8\",\"frequency\":5621}]}}"));

  api::Writer bad(buf, sizeof(buf));
  TEST_ASSERT_FALSE(api::formatChannels("Q", bad));
  TEST_ASSERT_FALSE(api::formatChannels("Raceband", bad));  // legacy name is not a band id
  TEST_ASSERT_TRUE(api::isBandName("R"));
  TEST_ASSERT_FALSE(api::isBandName("R1"));
  TEST_ASSERT_FALSE(api::isBandName(""));
}

void test_rssi_history_json(void) {
  const api::RssiRow rows[] = {{0, 118}, {20, 121}, {40, 255}};
  char buf[256];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatRssiHistory(rows, 3, w));
  TEST_ASSERT_EQUAL_STRING(
      "{\"count\":3,\"samples\":[{\"t\":0,\"r\":118},{\"t\":20,\"r\":121},{\"t\":40,\"r\":255}]}",
      buf);

  api::Writer empty(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatRssiHistory(rows, 0, empty));
  TEST_ASSERT_EQUAL_STRING("{\"count\":0,\"samples\":[]}", buf);

  // 1500 samples (the old cap) do not fit a 32 KB buffer at worst-case width;
  // the helper's own answer does. This is the arithmetic that used to be 20
  // bytes a sample.
  static api::RssiRow big[1500];
  static char bigbuf[32768];
  for (int i = 0; i < 1500; ++i) {
    big[i].t = 4294967295u - (uint32_t)i;
    big[i].r = 255;
  }
  const size_t fit = api::maxRssiHistorySamples(sizeof(bigbuf));
  TEST_ASSERT_TRUE(fit > 800);
  TEST_ASSERT_TRUE(fit < 1500);
  api::Writer bw(bigbuf, sizeof(bigbuf));
  TEST_ASSERT_TRUE(api::formatRssiHistory(big, fit, bw));
  TEST_ASSERT_TRUE(bw.size() < sizeof(bigbuf));
  api::Writer over(bigbuf, sizeof(bigbuf));
  TEST_ASSERT_FALSE(api::formatRssiHistory(big, 1500, over));
}

void test_web_json_isbandname_accepts_hd(void) {
  TEST_ASSERT_TRUE(api::isBandName("HD"));
  TEST_ASSERT_TRUE(api::isBandName("R"));
  TEST_ASSERT_FALSE(api::isBandName("H"));
  TEST_ASSERT_FALSE(api::isBandName("HD1"));
  TEST_ASSERT_FALSE(api::isBandName(""));
  TEST_ASSERT_FALSE(api::isBandName(nullptr));
}
