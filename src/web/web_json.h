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
// Returns false (writer failed, ok() is false) rather than a short body.
inline bool formatStatus(const StatusView& v, Writer& w) {
  if (!w.ch('{')) return false;
  if (!w.kv("status", v.racing ? "racing" : "ready")) return false;
  if (!w.ch(',') || !w.kvUInt("lap_count", v.lap_count)) return false;
  if (!w.ch(',') || !w.kvUInt("uptime", v.uptime_ms)) return false;
  if (!w.ch(',') || !w.kvUInt("rssi", v.rssi)) return false;
  if (!w.ch(',') || !w.kvUInt("frequency", v.frequency)) return false;
  if (!w.ch(',') || !w.kvUInt("enter_rssi", v.enter_rssi)) return false;
  if (!w.ch(',') || !w.kvUInt("exit_rssi", v.exit_rssi)) return false;
  if (!w.ch(',') || !w.kvUInt("threshold", v.enter_rssi)) return false;
  if (!w.ch(',') || !w.kvBool("crossing", v.crossing)) return false;

  if (!w.ch(',') || !w.kv("receiver", v.receiver ? v.receiver : "none")) return false;
  if (!w.ch(',') || !w.kvUInt("seats", v.seats)) return false;
  if (!w.ch(',') || !w.kvBool("receiver_lost", v.receiver_lost)) return false;

  if (!w.ch(',') || !w.kvUInt("seat_count", v.seat_count)) return false;
  if (!w.ch(',') || !w.kvBool("race_active", v.race_active)) return false;
  if (!w.ch(',') || !w.kvUInt("selected_seat", v.selected_seat)) return false;
  if (!w.ch(',') || !w.key("seats_detail") || !w.ch('[')) return false;
  const uint8_t n = v.seat_detail_count > 8 ? 8 : v.seat_detail_count;
  for (uint8_t i = 0; i < n; ++i) {
    const SeatStatus& s = v.seat_detail[i];
    if (i && !w.ch(',')) return false;
    if (!w.ch('{')) return false;
    if (!w.kvUInt("s", s.index)) return false;
    if (!w.ch(',') || !w.kvUInt("rssi", s.rssi)) return false;
    if (!w.ch(',') || !w.kvUInt("laps", s.laps)) return false;
    if (!w.ch(',') || !w.kvUInt("peak", s.peak)) return false;
    if (!w.ch(',') || !w.kvUInt("mhz", s.mhz)) return false;
    if (!w.ch(',') || !w.kvUInt("last_lap_ms", s.last_lap_ms)) return false;
    if (!w.ch(',') || !w.kvUInt("best_lap_ms", s.best_lap_ms)) return false;
    if (!w.ch(',') || !w.kvUInt("e", s.enter_rssi)) return false;
    if (!w.ch(',') || !w.kvUInt("x", s.exit_rssi)) return false;
    if (!w.ch(',') || !w.kvBool("o", s.thr_override)) return false;
    if (!w.ch('}')) return false;
  }
  if (!w.ch(']')) return false;

  if (v.has_c5) {
    const char* proto = v.c5.transport == 1 ? "sflink" : (v.c5.transport == 2 ? "c5mk" : "none");
    if (!w.ch(',') || !w.key("c5") || !w.ch('{')) return false;
    if (!w.kvBool("connected", v.c5.connected)) return false;
    if (!w.ch(',') || !w.key("fw") || !w.fmt("\"%u.%u.%u\"", v.c5.fw_major, v.c5.fw_minor,
                                             v.c5.fw_patch)) {
      return false;
    }
    if (!w.ch(',') || !w.kvUInt("seats_max", v.c5.seats_max)) return false;
    if (!w.ch(',') || !w.kvUInt("seats_active", v.c5.seats_active)) return false;
    if (!w.ch(',') || !w.kvUInt("link_pair", v.c5.link_pair)) return false;
    if (!w.ch(',') || !w.kvUInt("frames_ok", v.c5.frames_ok)) return false;
    if (!w.ch(',') || !w.kv("proto", proto)) return false;
    if (!w.ch('}')) return false;
  }

  if (v.has_battery) {
    if (!w.ch(',') || !w.key("battery") || !w.ch('{')) return false;
    if (!w.kvFloat("voltage", v.battery.voltage)) return false;
    if (!w.ch(',') || !w.kvUInt("percentage", v.battery.percentage)) return false;
    if (!w.ch(',') || !w.kvBool("charging", v.battery.charging)) return false;
    if (!w.ch('}')) return false;
  }

  if (!w.ch(',') || !w.kvBool("audio_enabled", v.audio_enabled)) return false;
  if (!w.ch(',') || !w.kv("view", v.view ? v.view : "pilots")) return false;
  if (!w.ch(',') || !w.kvBool("pilots_chosen", v.pilots_chosen)) return false;
  if (!w.ch(',') || !w.kvBool("pilots_ask", v.pilots_ask)) return false;
  if (!w.ch(',') || !w.kvBool("pilots_pending", v.pilots_pending)) return false;
  if (!w.ch(',') || !w.kvUInt("countdown", v.countdown)) return false;
  if (v.firmware) {
    if (!w.ch(',') || !w.kv("firmware", v.firmware)) return false;
  }
  if (!w.ch('}')) return false;
  return w.ok();
}

// --- /api/laps --------------------------------------------------------------

struct LapRow {
  uint16_t lap_number = 0;
  uint32_t timestamp_ms = 0;
  uint32_t lap_time_ms = 0;
  uint8_t peak_rssi = 0;
};

// The first lap is measured from the race start, every later one from the lap
// before it. A timestamp that predates the start (a lap that arrived before
// the clock was set) clamps to 0 rather than wrapping to 4 294 967 295 ms.
inline uint32_t lapTimeMs(uint32_t timestamp_ms, uint32_t previous_ms) {
  return timestamp_ms >= previous_ms ? timestamp_ms - previous_ms : 0;
}

inline size_t buildLapRows(const uint32_t* timestamps_ms, const uint8_t* peaks, size_t count,
                           uint32_t race_start_ms, LapRow* out, size_t cap) {
  if (!timestamps_ms || !peaks || !out) return 0;
  const size_t n = count < cap ? count : cap;
  for (size_t i = 0; i < n; ++i) {
    LapRow& r = out[i];
    r.lap_number = static_cast<uint16_t>(i + 1);
    r.timestamp_ms = timestamps_ms[i];
    r.peak_rssi = peaks[i];
    if (i == 0) {
      r.lap_time_ms = lapTimeMs(timestamps_ms[0], race_start_ms);
    } else {
      r.lap_time_ms = lapTimeMs(timestamps_ms[i], timestamps_ms[i - 1]);
    }
  }
  return n;
}

inline bool formatLaps(const LapRow* rows, size_t count, Writer& w) {
  if (!w.ch('[')) return false;
  for (size_t i = 0; i < count; ++i) {
    const LapRow& r = rows[i];
    if (i && !w.ch(',')) return false;
    if (!w.ch('{')) return false;
    if (!w.kvUInt("lap_number", r.lap_number)) return false;
    if (!w.ch(',') || !w.kvUInt("timestamp_ms", r.timestamp_ms)) return false;
    if (!w.ch(',') || !w.kvUInt("peak_rssi", r.peak_rssi)) return false;
    if (!w.ch(',') || !w.kvUInt("lap_time_ms", r.lap_time_ms)) return false;
    if (!w.ch('}')) return false;
  }
  return w.ch(']') && w.ok();
}

// --- /api/seat_laps ---------------------------------------------------------

struct SeatLapsView {
  uint8_t seat = 0;
  uint8_t count = 0;
  uint16_t laps[20];
};

inline bool formatSeatLaps(const SeatLapsView* seats, size_t count, Writer& w) {
  if (!w.raw("{\"seats\":[") ) return false;
  for (size_t i = 0; i < count; ++i) {
    const SeatLapsView& s = seats[i];
    if (i && !w.ch(',')) return false;
    if (!w.ch('{') || !w.kvUInt("s", s.seat) || !w.ch(',') || !w.key("laps") || !w.ch('[')) {
      return false;
    }
    const uint8_t n = s.count > 20 ? 20 : s.count;
    for (uint8_t k = 0; k < n; ++k) {
      if (k && !w.ch(',')) return false;
      if (!w.fmt("%u", s.laps[k])) return false;
    }
    if (!w.raw("]}")) return false;
  }
  return w.raw("]}") && w.ok();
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
  if (!w.ch('{')) return false;
  if (only >= 0) {
    if (!w.kv("band", sf::bandName(only)) || !w.ch(',')) return false;
  }
  if (!w.key("bands") || !w.ch('{')) return false;
  bool first_band = true;
  for (uint8_t b = 0; b < sf::kBandCount; ++b) {
    if (only >= 0 && b != only) continue;
    if (!first_band && !w.ch(',')) return false;
    first_band = false;
    if (!w.key(sf::bandName(b)) || !w.ch('[')) return false;
    for (uint8_t c = 0; c < sf::kChannelsPerBand; ++c) {
      if (c && !w.ch(',')) return false;
      // channel label: band letter + 1-based number, e.g. "R3"
      if (!w.ch('{') || !w.key("channel") || !w.fmt("\"%s%u\"", sf::bandName(b), c + 1)) {
        return false;
      }
      if (!w.ch(',') || !w.kvUInt("frequency", sf::kBandTable[b][c])) return false;
      if (!w.ch('}')) return false;
    }
    if (!w.ch(']')) return false;
  }
  return w.ch('}') && w.ch('}') && w.ok();
}

// --- /api/rssi_history ------------------------------------------------------

struct RssiRow {
  uint32_t t = 0;
  uint16_t r = 0;
};

// Worst-case JSON for one sample: {"t":4294967295,"r":255} is 27 bytes plus the
// separating comma. The old handler budgeted 20 bytes a sample and therefore
// believed 1 633 samples would fit a 32 KB buffer; at the top of the range
// they need 45 KB, and the loop stopped mid-array.
inline constexpr size_t kRssiSampleJsonBytes = 30;

// How many samples fit in `cap` bytes of response buffer (64 bytes of header).
inline size_t maxRssiHistorySamples(size_t cap) {
  if (cap <= 64 + kRssiSampleJsonBytes) return 0;
  return (cap - 64) / kRssiSampleJsonBytes;
}

inline bool formatRssiHistory(const RssiRow* rows, size_t count, Writer& w) {
  if (!w.raw("{\"count\":") || !w.fmt("%lu", static_cast<unsigned long>(count)) ||
      !w.raw(",\"samples\":[")) {
    return false;
  }
  for (size_t i = 0; i < count; ++i) {
    if (i && !w.ch(',')) return false;
    if (!w.ch('{') || !w.kvUInt("t", rows[i].t) || !w.ch(',') || !w.kvUInt("r", rows[i].r) ||
        !w.ch('}')) {
      return false;
    }
  }
  return w.raw("]}") && w.ok();
}

}  // namespace api
