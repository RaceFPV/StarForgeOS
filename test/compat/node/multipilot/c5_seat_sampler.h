#pragma once
// The radio side, which needs the chip: a sweep over the enabled seats that
// reads whatever level the test says is on the air. Only the FPVGate/C5MK
// protocol reads it; the binary one goes through SeatEngine.
#include <Arduino.h>
#include "config/config.h"
namespace mp {
struct HopRadioStub {
    uint8_t rxGain() const { return gain; }
    bool setRxGain(uint8_t g) { gain = g; return true; }
    uint8_t gain = 30;
};
class C5SeatSampler {
public:
    HopRadioStub* radio() { return &radio_; }
    const HopRadioStub* radio() const { return &radio_; }
    uint32_t sweepCount() const { return sweeps_; }
    uint8_t lastValidMask() const { return valid_; }
    const uint16_t* lastRssi10() const { return rssi_; }
    const uint32_t* lastSampleUs() const { return us_; }

    void set(unsigned seat, uint16_t rssi10, uint32_t us) {
        rssi_[seat] = rssi10;
        us_[seat] = us;
        next_ |= 1u << seat;
    }
    void endSweep() {
        valid_ = next_;
        next_ = 0;
        ++sweeps_;
    }

private:
    HopRadioStub radio_;
    uint16_t rssi_[8] = {};
    uint32_t us_[8] = {};
    uint32_t sweeps_ = 0;
    uint8_t valid_ = 0, next_ = 0;
};
}  // namespace mp
