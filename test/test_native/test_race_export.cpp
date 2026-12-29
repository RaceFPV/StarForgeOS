#include <unity.h>

#include <string>

#include <cstring>

#include "web/race_export.h"

namespace {

api::ExportView smallView(void) {
  static const api::ExportLap laps[] = {
      {1, 15000, 5000, 210},
      {2, 21100, 6100, 198},
  };
  static const api::RssiRow rssi[] = {{0, 118}, {20, 121}, {40, 255}};
  api::ExportView v;
  v.firmware = "3.1.2";
  v.race_start_ms = 10000;
  v.enter_rssi = 128;
  v.exit_rssi = 122;
  v.frequency_mhz = 5800;
  v.racing = false;
  v.seat_count = 8;
  v.selected_seat = 2;
  v.laps = laps;
  v.lap_count = 2;
  v.rssi = rssi;
  v.rssi_count = 3;
  v.rssi_total = 3;
  return v;
}

}  // namespace

void test_export_json_shape(void) {
  const api::ExportView v = smallView();
  char buf[1024];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatExportJson(v, w));
  TEST_ASSERT_EQUAL_STRING(
      "{\"metadata\":{\"exportVersion\":\"1.0\",\"source\":\"StarForgeOS\",\"firmware\":\"3.1.2\","
      "\"clock\":\"uptime_ms\",\"raceStartMs\":10000,\"enterThreshold\":128,\"exitThreshold\":122,"
      "\"frequency\":5800,\"racing\":false,\"seatCount\":8,\"selectedSeat\":2,\"lapCount\":2,"
      "\"rssiSampleCount\":3,\"rssiSampleTotal\":3},"
      "\"laps\":[{\"lapNumber\":1,\"timestamp\":15000,\"lapTime\":5000,\"peakRSSI\":210},"
      "{\"lapNumber\":2,\"timestamp\":21100,\"lapTime\":6100,\"peakRSSI\":198}],"
      "\"rssiHistory\":[{\"timestamp\":0,\"rssi\":118},{\"timestamp\":20,\"rssi\":121},"
      "{\"timestamp\":40,\"rssi\":255}]}",
      buf);
}

void test_export_csv_shape(void) {
  const api::ExportView v = smallView();
  char buf[1024];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatExportCsv(v, w));
  TEST_ASSERT_EQUAL_STRING(
      "StarForgeOS Race Data Export\n"
      "Firmware,3.1.2\n"
      "Clock,uptime_ms\n"
      "Race Start (ms),10000\n"
      "Enter Threshold,128\n"
      "Exit Threshold,122\n"
      "Frequency,5800 MHz\n"
      "Seats,8\n"
      "Laps,2\n"
      "RSSI Samples,3\n"
      "\n"
      "LAP DATA\n"
      "Lap Number,Timestamp (ms),Lap Time (ms),Peak RSSI\n"
      "1,15000,5000,210\n"
      "2,21100,6100,198\n"
      "\n"
      "RSSI HISTORY\n"
      "Timestamp,RSSI\n"
      "0,118\n"
      "20,121\n"
      "40,255\n",
      buf);
}

void test_export_empty_is_still_valid(void) {
  api::ExportView v;
  v.firmware = nullptr;  // no version known -> "unknown", not a null deref
  v.enter_rssi = 120;
  v.exit_rssi = 100;
  char buf[512];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatExportJson(v, w));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"firmware\":\"unknown\""));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"laps\":[],\"rssiHistory\":[]}"));
  api::Writer c(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatExportCsv(v, c));
  TEST_ASSERT_NOT_NULL(strstr(buf, "LAP DATA\nLap Number,Timestamp (ms),Lap Time (ms),Peak RSSI\n\nRSSI HISTORY"));
}

// The handler's caps (MAX_LAPS_STORED laps, and as many samples as the 32 KB
// response buffer can actually carry) have to fit with room to spare.
void test_export_full_size_fits(void) {
  static api::ExportLap laps[50];
  for (int i = 0; i < 50; ++i) laps[i] = {static_cast<uint16_t>(i + 1), 4000000000u, 65535, 255};
  static api::RssiRow rssi[1500];
  for (int i = 0; i < 1500; ++i) rssi[i] = {4000000000u, 255};

  static char buf[32768];
  const size_t fit = 700;

  api::ExportView v;
  v.firmware = "3.1.2";
  v.race_start_ms = 4294967295u;
  v.enter_rssi = 255;
  v.exit_rssi = 254;
  v.frequency_mhz = 65535;
  v.seat_count = 8;
  v.laps = laps;
  v.lap_count = 50;
  v.rssi = rssi;
  v.rssi_count = fit;
  v.rssi_total = 1500;

  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatExportJson(v, w));
  TEST_ASSERT_TRUE(w.ok());
  TEST_ASSERT_TRUE(w.size() < sizeof(buf));

  // 1000 samples was the first guess and does not fit: fail rather than truncate.
  v.rssi_count = 1000;
  api::Writer over(buf, sizeof(buf));
  TEST_ASSERT_FALSE(api::formatExportJson(v, over));
  TEST_ASSERT_FALSE(over.ok());

  v.rssi_count = fit;
  api::Writer c(buf, sizeof(buf));
  TEST_ASSERT_TRUE(api::formatExportCsv(v, c));
  TEST_ASSERT_TRUE(c.size() < sizeof(buf));
}

void test_export_refuses_small_buffer(void) {
  const api::ExportView v = smallView();
  char buf[128];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_FALSE(api::formatExportJson(v, w));
  TEST_ASSERT_FALSE(w.ok());
  TEST_ASSERT_TRUE(strlen(buf) < sizeof(buf));
}

// The whole trace goes out however long it is: a writer with a sink streams it
// through a small buffer, and the pieces add up to the same document.
namespace {
struct Collect {
  std::string text;
  int calls = 0;
  int fail_at = -1;
};
bool collect(void* ctx, const char* data, size_t len) {
  Collect* c = static_cast<Collect*>(ctx);
  if (++c->calls == c->fail_at) return false;
  c->text.append(data, len);
  return true;
}
bool syntheticSample(const void*, size_t i, api::RssiRow& out) {
  out.t = 1000 + i * 50;
  out.r = i % 256;
  return true;
}
bool vanishingSample(const void* ctx, size_t i, api::RssiRow& out) {
  return i < 500 && syntheticSample(ctx, i, out);
}
}  // namespace

void test_export_streams_through_a_small_buffer(void) {
  api::ExportView v;
  v.rssi = api::RssiSource(syntheticSample, nullptr);
  v.rssi_count = v.rssi_total = 8000;

  static char big[400000];
  api::Writer whole(big, sizeof(big));
  TEST_ASSERT_TRUE(api::formatExportJson(v, whole));

  char small[512];
  Collect c;
  api::Writer w(small, sizeof(small), collect, &c);
  TEST_ASSERT_TRUE(api::formatExportJson(v, w));
  c.text.append(w.c_str(), w.size());
  TEST_ASSERT_TRUE(c.calls > 100);
  TEST_ASSERT_TRUE(c.text == big);
  TEST_ASSERT_TRUE(c.text.find("{\"timestamp\":400950,\"rssi\":63}]}") != std::string::npos);

  static char big_csv[200000];
  api::Writer whole_csv(big_csv, sizeof(big_csv));
  TEST_ASSERT_TRUE(api::formatExportCsv(v, whole_csv));
  Collect d;
  api::Writer wc(small, sizeof(small), collect, &d);
  TEST_ASSERT_TRUE(api::formatExportCsv(v, wc));
  d.text.append(wc.c_str(), wc.size());
  TEST_ASSERT_TRUE(d.text == big_csv);
}

// A client that goes away, or a trace cleared mid-response, fails the document.
void test_export_stream_failure_is_reported(void) {
  api::ExportView v;
  v.rssi = api::RssiSource(syntheticSample, nullptr);
  v.rssi_count = 8000;
  char small[512];
  Collect c;
  c.fail_at = 3;
  api::Writer w(small, sizeof(small), collect, &c);
  TEST_ASSERT_FALSE(api::formatExportJson(v, w));
  TEST_ASSERT_EQUAL_INT(3, c.calls);   // nothing is sent after the failure

  v.rssi = api::RssiSource(vanishingSample, nullptr);
  Collect d;
  api::Writer w2(small, sizeof(small), collect, &d);
  TEST_ASSERT_FALSE(api::formatExportJson(v, w2));
}
