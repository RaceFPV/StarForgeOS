// /api/race_export - the Download Race Data button's server side.
//
// The page used to build the JSON and CSV in the browser from samples it had
// collected itself, merged with /api/rssi_history. That meant the export
// format lived nowhere the host suite could see it, and a reload lost it.
// Same shape, built here instead, so the button is one GET and the format is
// pinned by test/test_native/test_race_export.cpp.
//
// Timestamps are the device's uptime clock in milliseconds (there is no RTC
// and no NTP), which the metadata says out loud: "clock":"uptime_ms".
#pragma once

#include <cstddef>
#include <cstdint>

#include "web/web_json.h"

namespace api {

struct ExportLap {
  uint16_t lap_number = 0;
  uint32_t timestamp_ms = 0;
  uint32_t lap_time_ms = 0;
  uint8_t peak_rssi = 0;
};

struct ExportView {
  const char* firmware = nullptr;
  uint32_t race_start_ms = 0;  // uptime ms at start; 0 = no race started yet
  uint8_t enter_rssi = 0;
  uint8_t exit_rssi = 0;
  uint16_t frequency_mhz = 0;
  bool racing = false;
  uint8_t seat_count = 1;
  uint8_t selected_seat = 0;
  const ExportLap* laps = nullptr;
  size_t lap_count = 0;
  const RssiRow* rssi = nullptr;
  size_t rssi_count = 0;   // samples included here
  uint32_t rssi_total = 0; // samples the device holds (may be more than included)
};

// Worst-case widths of the JSON rows, so the handler can size the sample cap
// against the buffer it actually has instead of assuming 1000 fits.
inline constexpr size_t kExportLapJsonBytes = 80;
inline constexpr size_t kExportSampleJsonBytes = 37;  // {"timestamp":4294967295,"rssi":255},

inline size_t maxExportSamples(size_t cap, size_t lap_count) {
  const size_t fixed = 512 + lap_count * kExportLapJsonBytes;
  if (cap <= fixed + kExportSampleJsonBytes) return 0;
  return (cap - fixed) / kExportSampleJsonBytes;
}

inline bool formatExportJson(const ExportView& v, Writer& w) {
  if (!w.raw("{\"metadata\":{")) return false;
  if (!w.kv("exportVersion", "1.0") || !w.ch(',')) return false;
  if (!w.kv("source", "StarForgeOS") || !w.ch(',')) return false;
  if (!w.kv("firmware", v.firmware ? v.firmware : "unknown") || !w.ch(',')) return false;
  if (!w.kv("clock", "uptime_ms") || !w.ch(',')) return false;
  if (!w.kvUInt("raceStartMs", v.race_start_ms) || !w.ch(',')) return false;
  if (!w.kvUInt("enterThreshold", v.enter_rssi) || !w.ch(',')) return false;
  if (!w.kvUInt("exitThreshold", v.exit_rssi) || !w.ch(',')) return false;
  if (!w.kvUInt("frequency", v.frequency_mhz) || !w.ch(',')) return false;
  if (!w.kvBool("racing", v.racing) || !w.ch(',')) return false;
  if (!w.kvUInt("seatCount", v.seat_count) || !w.ch(',')) return false;
  if (!w.kvUInt("selectedSeat", v.selected_seat) || !w.ch(',')) return false;
  if (!w.kvUInt("lapCount", v.lap_count) || !w.ch(',')) return false;
  if (!w.kvUInt("rssiSampleCount", v.rssi_count) || !w.ch(',')) return false;
  if (!w.kvUInt("rssiSampleTotal", v.rssi_total)) return false;
  if (!w.raw("},\"laps\":[")) return false;

  for (size_t i = 0; i < v.lap_count && v.laps; ++i) {
    const ExportLap& l = v.laps[i];
    if (i && !w.ch(',')) return false;
    if (!w.ch('{') || !w.kvUInt("lapNumber", l.lap_number)) return false;
    if (!w.ch(',') || !w.kvUInt("timestamp", l.timestamp_ms)) return false;
    if (!w.ch(',') || !w.kvUInt("lapTime", l.lap_time_ms)) return false;
    if (!w.ch(',') || !w.kvUInt("peakRSSI", l.peak_rssi)) return false;
    if (!w.ch('}')) return false;
  }

  if (!w.raw("],\"rssiHistory\":[")) return false;
  for (size_t i = 0; i < v.rssi_count && v.rssi; ++i) {
    if (i && !w.ch(',')) return false;
    if (!w.ch('{') || !w.kvUInt("timestamp", v.rssi[i].t)) return false;
    if (!w.ch(',') || !w.kvUInt("rssi", v.rssi[i].r)) return false;
    if (!w.ch('}')) return false;
  }
  return w.raw("]}") && w.ok();
}

inline bool formatExportCsv(const ExportView& v, Writer& w) {
  if (!w.raw("StarForgeOS Race Data Export\n")) return false;
  if (!w.raw("Firmware,") || !w.raw(v.firmware ? v.firmware : "unknown") || !w.ch('\n')) {
    return false;
  }
  if (!w.raw("Clock,uptime_ms\n")) return false;
  if (!w.raw("Race Start (ms),") || !w.fmt("%lu", static_cast<unsigned long>(v.race_start_ms)) ||
      !w.ch('\n')) {
    return false;
  }
  if (!w.raw("Enter Threshold,") || !w.fmt("%u", v.enter_rssi) || !w.ch('\n')) return false;
  if (!w.raw("Exit Threshold,") || !w.fmt("%u", v.exit_rssi) || !w.ch('\n')) return false;
  if (!w.raw("Frequency,") || !w.fmt("%u MHz\n", v.frequency_mhz)) return false;
  if (!w.raw("Seats,") || !w.fmt("%u", v.seat_count) || !w.ch('\n')) return false;
  if (!w.raw("Laps,") || !w.fmt("%lu", static_cast<unsigned long>(v.lap_count)) || !w.ch('\n')) {
    return false;
  }
  if (!w.raw("RSSI Samples,") || !w.fmt("%lu\n\n", static_cast<unsigned long>(v.rssi_count))) {
    return false;
  }

  if (!w.raw("LAP DATA\nLap Number,Timestamp (ms),Lap Time (ms),Peak RSSI\n")) return false;
  for (size_t i = 0; i < v.lap_count && v.laps; ++i) {
    const ExportLap& l = v.laps[i];
    if (!w.fmt("%u,%lu,%lu,%u\n", l.lap_number, static_cast<unsigned long>(l.timestamp_ms),
               static_cast<unsigned long>(l.lap_time_ms), l.peak_rssi)) {
      return false;
    }
  }

  if (!w.raw("\nRSSI HISTORY\nTimestamp,RSSI\n")) return false;
  for (size_t i = 0; i < v.rssi_count && v.rssi; ++i) {
    if (!w.fmt("%lu,%u\n", static_cast<unsigned long>(v.rssi[i].t), v.rssi[i].r)) return false;
  }
  return w.ok();
}

}  // namespace api
