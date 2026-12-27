// Battery voltage and percentage arithmetic, without the ADC.
//
// BatteryMonitor reads a pin and maps the average; the mapping is where the
// numbers on the page and the LCD come from, and it had no test because it sat
// next to the pin. The rules are the OEM firmware's (PhobosLT): a 12-bit ADC
// scaled to 0..33*divider in tenths of a volt, plus a calibration offset, then
// a straight linear LiPo estimate.
#pragma once

#include <cstdint>

namespace battery {

// 12-bit ADC average -> tenths of a volt (42 = 4.2 V). Truncating integer
// maths, like hal_map() it replaces.
inline int adcToDeciVolts(uint16_t avg_adc, uint8_t divider, int8_t offset) {
  if (divider == 0) divider = 1;
  const long span = 33L * static_cast<long>(divider);
  long scaled = (static_cast<long>(avg_adc) * span) / 4095L;
  scaled += offset;
  if (scaled < 0) scaled = 0;
  if (scaled > 255) scaled = 255;
  return static_cast<int>(scaled);
}

// Linear estimate, clamped at both ends. A divider whose max is not above its
// min would divide by zero, so it answers 0 rather than inventing a number.
inline uint8_t percentage(float voltage, float min_v, float max_v) {
  if (max_v <= min_v) return 0;
  if (voltage >= max_v) return 100;
  if (voltage <= min_v) return 0;
  return static_cast<uint8_t>(((voltage - min_v) / (max_v - min_v)) * 100.0f);
}

}  // namespace battery
