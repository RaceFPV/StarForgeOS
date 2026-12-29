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

using ExportLap = LapRow;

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
  RssiSource rssi;
  size_t rssi_count = 0;   // samples included here
  uint32_t rssi_total = 0; // samples the device holds (may be more than included)
};

inline bool formatExportJson(const ExportView& v, Writer& w) {
  w.obj();
  w.obj("metadata");
  w.kv("exportVersion", "1.0");
  w.kv("source", "StarForgeOS");
  w.kv("firmware", v.firmware ? v.firmware : "unknown");
  w.kv("clock", "uptime_ms");
  w.kvUInt("raceStartMs", v.race_start_ms);
  w.kvUInt("enterThreshold", v.enter_rssi);
  w.kvUInt("exitThreshold", v.exit_rssi);
  w.kvUInt("frequency", v.frequency_mhz);
  w.kvBool("racing", v.racing);
  w.kvUInt("seatCount", v.seat_count);
  w.kvUInt("selectedSeat", v.selected_seat);
  w.kvUInt("lapCount", v.lap_count);
  w.kvUInt("rssiSampleCount", v.rssi_count);
  w.kvUInt("rssiSampleTotal", v.rssi_total);
  w.ch('}');

  w.arr("laps");
  for (size_t i = 0; i < v.lap_count && v.laps; ++i) {
    const ExportLap& l = v.laps[i];
    w.obj();
    w.kvUInt("lapNumber", l.lap_number);
    w.kvUInt("timestamp", l.timestamp_ms);
    w.kvUInt("lapTime", l.lap_time_ms);
    w.kvUInt("peakRSSI", l.peak_rssi);
    w.ch('}');
  }
  w.ch(']');

  w.arr("rssiHistory");
  RssiRow r;
  for (size_t i = 0; i < v.rssi_count && w.ok(); ++i) {
    if (!v.rssi.at || !v.rssi.at(v.rssi.ctx, i, r)) return false;
    w.obj();
    w.kvUInt("timestamp", r.t);
    w.kvUInt("rssi", r.r);
    w.ch('}');
  }
  w.raw("]}");
  return w.ok();
}

inline bool formatExportCsv(const ExportView& v, Writer& w) {
  const auto row = [&w](const char* name, unsigned long value) {
    w.raw(name);
    w.ch(',');
    w.uinteger(value);
    w.ch('\n');
  };
  w.raw("StarForgeOS Race Data Export\nFirmware,");
  w.raw(v.firmware ? v.firmware : "unknown");
  w.raw("\nClock,uptime_ms\n");
  row("Race Start (ms)", v.race_start_ms);
  row("Enter Threshold", v.enter_rssi);
  row("Exit Threshold", v.exit_rssi);
  w.fmt("Frequency,%u MHz\n", v.frequency_mhz);
  row("Seats", v.seat_count);
  row("Laps", v.lap_count);
  row("RSSI Samples", v.rssi_count);

  w.raw("\nLAP DATA\nLap Number,Timestamp (ms),Lap Time (ms),Peak RSSI\n");
  for (size_t i = 0; i < v.lap_count && v.laps; ++i) {
    const ExportLap& l = v.laps[i];
    w.fmt("%u,%lu,%lu,%u\n", l.lap_number, static_cast<unsigned long>(l.timestamp_ms),
          static_cast<unsigned long>(l.lap_time_ms), l.peak_rssi);
  }

  w.raw("\nRSSI HISTORY\nTimestamp,RSSI\n");
  RssiRow r;
  for (size_t i = 0; i < v.rssi_count && w.ok(); ++i) {
    if (!v.rssi.at || !v.rssi.at(v.rssi.ctx, i, r)) return false;
    w.uinteger(r.t);
    w.ch(',');
    w.uinteger(r.r);
    w.ch('\n');
  }
  return w.ok();
}

}  // namespace api
