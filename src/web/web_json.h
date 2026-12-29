// Response formatters for the read endpoints.
//
// Each one is a pure function over a plain view struct, so test/test_native
// can pin the shapes and - more usefully - the buffer limits: /api/status has
// to fit eight seats with lap fields in 2 KB, and every builder has to refuse
// rather than emit half a document when it cannot.
#pragma once

#include <cstddef>
#include <cstdint>

#include "config/bands.h"
#include "web/json_writer.h"

namespace api {

// --- /api/status ------------------------------------------------------------

struct SeatStatus {
  uint8_t index = 0;
  uint8_t rssi = 0;
  uint8_t peak = 0;
  uint16_t laps = 0;
  uint16_t mhz = 0;
  uint16_t last_lap_ms = 0;
  uint16_t best_lap_ms = 0;
  // The pair this seat actually uses (its own override, else the global one)
  // and whether it is the seat's own. Short keys ("e"/"x"/"o") to keep eight
  // seats inside the 2 KB status buffer.
  uint8_t enter_rssi = 0;
  uint8_t exit_rssi = 0;
  bool thr_override = false;
};

struct C5Status {
  bool connected = false;
  uint8_t fw_major = 0;
  uint8_t fw_minor = 0;
  uint8_t fw_patch = 0;
  uint8_t seats_max = 0;
  uint8_t seats_active = 0;
  uint8_t link_pair = 0;
  uint32_t frames_ok = 0;
  uint8_t transport = 0;  // 0 none, 1 sflink, 2 c5mk
};

struct BatteryStatus {
  float voltage = 0.0f;
  uint8_t percentage = 0;
  bool charging = false;
};

struct StatusView {
  // Scalars report the selected pilot (4.x has no single-seat source any more).
  bool racing = false;
  uint32_t lap_count = 0;
  uint32_t uptime_ms = 0;
  uint8_t rssi = 0;
  uint16_t frequency = 0;
  uint8_t enter_rssi = 0;
  uint8_t exit_rssi = 0;
  // There is no local crossing detector any more; per-seat PASS events drive
  // the tiles. Kept in the shape so an older page does not read undefined.
  bool crossing = false;

  const char* receiver = "none";
  uint8_t seats = 0;
  bool receiver_lost = false;

  uint8_t seat_count = 0;
  bool race_active = false;
  uint8_t selected_seat = 0;
  uint8_t seat_detail_count = 0;
  SeatStatus seat_detail[8];

  bool has_c5 = false;
  C5Status c5;

  bool has_battery = false;
  BatteryStatus battery;

  bool audio_enabled = true;
  const char* view = "pilots";
  // False until the user has picked a pilot count at least once. Kept for
  // older pages (their first-run prompt keys off it); new pages use
  // pilots_pending.
  bool pilots_chosen = false;
  // Whether the "How many pilots?" question is asked at boot (sfos/pilots_ask).
  // The Configuration "Ask at boot" box mirrors it.
  bool pilots_ask = true;
  // True from boot while that question is unanswered this boot. The page
  // shows the same "How many pilots?" prompt as the touchscreen welcome while
  // it is true; answering on either UI (any pilots/ask write) clears it.
  bool pilots_pending = false;
  // Start countdown before a race: 5, 10 or 15 seconds (sfos/countdown).
  uint8_t countdown = 5;
  const char* firmware = nullptr;
};

// `seats` (int) is the seat count and `seats_detail[]` the per-seat array.
// The writer is sticky: the first append that does not fit fails everything
// after it, so one ok() at the end is the whole check.
inline bool formatStatus(const StatusView& v, Writer& w) {
  w.obj();
  w.kv("status", v.racing ? "racing" : "ready");
  w.kvUInt("lap_count", v.lap_count);
  w.kvUInt("uptime", v.uptime_ms);
  w.kvUInt("rssi", v.rssi);
  w.kvUInt("frequency", v.frequency);
  w.kvUInt("enter_rssi", v.enter_rssi);
  w.kvUInt("exit_rssi", v.exit_rssi);
  w.kvUInt("threshold", v.enter_rssi);
  w.kvBool("crossing", v.crossing);
  w.kv("receiver", v.receiver ? v.receiver : "none");
  w.kvUInt("seats", v.seats);
  w.kvBool("receiver_lost", v.receiver_lost);
  w.kvUInt("seat_count", v.seat_count);
  w.kvBool("race_active", v.race_active);
  w.kvUInt("selected_seat", v.selected_seat);

  w.arr("seats_detail");
  const uint8_t n = v.seat_detail_count > 8 ? 8 : v.seat_detail_count;
  for (uint8_t i = 0; i < n; ++i) {
    const SeatStatus& s = v.seat_detail[i];
    w.obj();
    w.kvUInt("s", s.index);
    w.kvUInt("rssi", s.rssi);
    w.kvUInt("laps", s.laps);
    w.kvUInt("peak", s.peak);
    w.kvUInt("mhz", s.mhz);
    w.kvUInt("last_lap_ms", s.last_lap_ms);
    w.kvUInt("best_lap_ms", s.best_lap_ms);
    w.kvUInt("e", s.enter_rssi);
    w.kvUInt("x", s.exit_rssi);
    w.kvBool("o", s.thr_override);
    w.ch('}');
  }
  w.ch(']');

  if (v.has_c5) {
    w.obj("c5");
    w.kvBool("connected", v.c5.connected);
    w.key("fw");
    w.fmt("\"%u.%u.%u\"", v.c5.fw_major, v.c5.fw_minor, v.c5.fw_patch);
    w.kvUInt("seats_max", v.c5.seats_max);
    w.kvUInt("seats_active", v.c5.seats_active);
    w.kvUInt("link_pair", v.c5.link_pair);
    w.kvUInt("frames_ok", v.c5.frames_ok);
    w.kv("proto", v.c5.transport == 1 ? "sflink" : (v.c5.transport == 2 ? "c5mk" : "none"));
    w.ch('}');
  }

  if (v.has_battery) {
    w.obj("battery");
    w.kvFloat("voltage", v.battery.voltage);
    w.kvUInt("percentage", v.battery.percentage);
    w.kvBool("charging", v.battery.charging);
    w.ch('}');
  }

  w.kvBool("audio_enabled", v.audio_enabled);
  w.kv("view", v.view ? v.view : "pilots");
  w.kvBool("pilots_chosen", v.pilots_chosen);
  w.kvBool("pilots_ask", v.pilots_ask);
  w.kvBool("pilots_pending", v.pilots_pending);
  w.kvUInt("countdown", v.countdown);
  if (v.firmware) w.kv("firmware", v.firmware);
  w.ch('}');
  return w.ok();
}

// --- /api/laps --------------------------------------------------------------

struct LapRow {
  uint16_t lap_number = 0;
  uint32_t timestamp_ms = 0;
  uint32_t lap_time_ms = 0;
  uint8_t peak_rssi = 0;
};

// Rows for the last `count` laps of a pilot (oldest first), for /api/laps and
// the export alike. `first_lap` is the 1-based number of the first one and
// `start_ms` the clock at which it began, so a lap keeps its real number and
// time after older ones have dropped out of the window.
inline size_t buildLapRows(const uint16_t* times_ms, const uint8_t* peaks, size_t count,
                           uint16_t first_lap, uint32_t start_ms, LapRow* out) {
  if (!times_ms || !peaks || !out) return 0;
  uint32_t t = start_ms;
  for (size_t i = 0; i < count; ++i) {
    t += times_ms[i];
    out[i].lap_number = static_cast<uint16_t>(first_lap + i);
    out[i].timestamp_ms = t;
    out[i].lap_time_ms = times_ms[i];
    out[i].peak_rssi = peaks[i];
  }
  return count;
}

inline bool formatLaps(const LapRow* rows, size_t count, Writer& w) {
  w.ch('[');
  for (size_t i = 0; i < count; ++i) {
    w.obj();
    w.kvUInt("lap_number", rows[i].lap_number);
    w.kvUInt("timestamp_ms", rows[i].timestamp_ms);
    w.kvUInt("peak_rssi", rows[i].peak_rssi);
    w.kvUInt("lap_time_ms", rows[i].lap_time_ms);
    w.ch('}');
  }
  w.ch(']');
  return w.ok();
}

// --- /api/seat_laps ---------------------------------------------------------

struct SeatLapsView {
  static constexpr uint8_t kMax = 20;
  uint8_t seat = 0;
  uint8_t count = 0;
  uint16_t laps[kMax];
};

inline bool formatSeatLaps(const SeatLapsView* seats, size_t count, Writer& w) {
  w.obj();
  w.arr("seats");
  for (size_t i = 0; i < count; ++i) {
    const SeatLapsView& s = seats[i];
    w.obj();
    w.kvUInt("s", s.seat);
    w.arr("laps");
    const uint8_t n = s.count > SeatLapsView::kMax ? SeatLapsView::kMax : s.count;
    for (uint8_t k = 0; k < n; ++k) w.value(s.laps[k]);
    w.raw("]}");
  }
  w.raw("]}");
  return w.ok();
}

// --- /api/get_channels ------------------------------------------------------

// "A".."L" and "HD", exactly as sf::bandName() spells them.
inline bool isBandName(const char* name) {
  if (!name || !name[0]) return false;
  // Whole-string match: the first-character test this replaced rejected "HD"
  // (two characters) even though the band table defines it.
  for (uint8_t b = 0; b < sf::kBandCount; ++b) {
    if (std::strcmp(name, sf::bandName(b)) == 0) return true;
  }
  return false;
}

// Built from sf::kBandTable, not a second copy of the numbers. `band` may be
// null for every band, or one name ("R") to answer just that row.
inline bool formatChannels(const char* band, Writer& w) {
  int only = -1;
  if (band && band[0]) {
    for (uint8_t b = 0; b < sf::kBandCount; ++b) {
      if (std::strcmp(band, sf::bandName(b)) == 0) only = b;
    }
    if (only < 0) return false;
  }
  w.obj();
  if (only >= 0) w.kv("band", sf::bandName(only));
  w.obj("bands");
  for (uint8_t b = 0; b < sf::kBandCount; ++b) {
    if (only >= 0 && b != only) continue;
    w.arr(sf::bandName(b));
    for (uint8_t c = 0; c < sf::kChannelsPerBand; ++c) {
      w.obj();
      w.key("channel");  // band name + 1-based number, e.g. "R3"
      w.fmt("\"%s%u\"", sf::bandName(b), c + 1);
      w.kvUInt("frequency", sf::kBandTable[b][c]);
      w.ch('}');
    }
    w.ch(']');
  }
  w.raw("}}");
  return w.ok();
}

// --- /api/rssi_history ------------------------------------------------------

struct RssiRow {
  uint32_t t = 0;
  uint16_t r = 0;
};

// Where the samples of a trace come from. The firmware reads them out of the
// Session ring one at a time while the response streams, so a full trace needs
// no copy; a plain array converts implicitly. at() answering false means the
// sample is gone (the trace was cleared mid-response) and fails the response.
struct RssiSource {
  bool (*at)(const void* ctx, size_t i, RssiRow& out) = nullptr;
  const void* ctx = nullptr;

  RssiSource() = default;
  RssiSource(bool (*fn)(const void*, size_t, RssiRow&), const void* c) : at(fn), ctx(c) {}
  RssiSource(const RssiRow* rows)
      : at([](const void* c, size_t i, RssiRow& out) {
          out = static_cast<const RssiRow*>(c)[i];
          return true;
        }),
        ctx(rows) {}
};

inline bool formatRssiHistory(const RssiSource& rows, size_t count, Writer& w) {
  w.obj();
  w.kvUInt("count", count);
  w.arr("samples");
  RssiRow r;
  for (size_t i = 0; i < count && w.ok(); ++i) {
    if (!rows.at || !rows.at(rows.ctx, i, r)) return false;
    w.obj();
    w.kvUInt("t", r.t);
    w.kvUInt("r", r.r);
    w.ch('}');
  }
  w.raw("]}");
  return w.ok();
}

}  // namespace api
