#pragma once
// The radio side, which needs the chip. Only the FPVGate protocol reads it.
#include <Arduino.h>
#include "config/config.h"
namespace mp {
struct HopRadioStub {
    uint8_t rxGain() const { return 30; }
    bool setRxGain(uint8_t) { return true; }
};
class C5SeatSampler {
public:
    HopRadioStub* radio() { return &radio_; }
    const HopRadioStub* radio() const { return &radio_; }
    uint32_t sweepCount() const { return 0; }
    uint8_t lastValidMask() const { return 0; }
    const uint16_t* lastRssi10() const { return rssi_; }
    const uint32_t* lastSampleUs() const { return us_; }
private:
    mutable HopRadioStub radio_;
    uint16_t rssi_[8] = {};
    uint32_t us_[8] = {};
};
}  // namespace mp
