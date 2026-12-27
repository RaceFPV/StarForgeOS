// Band and channel tables, in one place.
//
// The Raceband row used to be copied into five source files plus a hand-written
// JSON blob; a typo in any one copy silently mis-tunes a seat. Everything now
// comes from here. This header depends on nothing but <stdint.h>, so it can be
// unit-tested on the host (see test/test_native).
#pragma once

#include <stdint.h>

namespace sf {

// HD band note: DJI (O3/O4) and Walksnail / Caddx Avatar share one channel
// plan - the FCC 25 Mbps rows: 5660, 5695, 5735, 5770, 5805, 5878, 5914 and
// 5839 (channel 8, DJI's "public" channel). HDZero uses Raceband exactly
// (R1..R8), so it needs no row of its own. Values from the DJI/Avatar table of
// the 5.8 GHz FPV channel charts.
inline constexpr uint8_t kBandCount = 7;
inline constexpr uint8_t kChannelsPerBand = 8;

// Index order matches the OEM settings UI: A, B, E, F, R, L, then HD.
enum Band : uint8_t { kBandA = 0, kBandB, kBandE, kBandF, kBandR, kBandL, kBandHd };

inline constexpr uint16_t kBandTable[kBandCount][kChannelsPerBand] = {
    {5865, 5845, 5825, 5805, 5785, 5765, 5745, 5725},  // A
    {5733, 5752, 5771, 5790, 5809, 5828, 5847, 5866},  // B
    {5705, 5685, 5665, 5645, 5885, 5905, 5925, 5945},  // E
    {5740, 5760, 5780, 5800, 5820, 5840, 5860, 5880},  // F
    {5658, 5695, 5732, 5769, 5806, 5843, 5880, 5917},  // R (Raceband)
    {5362, 5399, 5436, 5473, 5510, 5547, 5584, 5621},  // L
    {5660, 5695, 5735, 5770, 5805, 5878, 5914, 5839},  // HD (DJI + Walksnail Avatar)
};

// "A", "B", "E", "F", "R", "L", "HD"; "?" for anything out of range.
// One-character strings, not pointers into a packed "ABEFRL": &kNames[2]
// yields "EFRL", which overflowed every button that drew it.
inline const char* bandName(uint8_t band) {
    static const char* const kNames[] = {"A", "B", "E", "F", "R", "L", "HD"};
    return band < kBandCount ? kNames[band] : "?";
}

// Out-of-range input returns the legacy fallback (A1).
inline uint16_t bandChannelToMhz(uint8_t band, uint8_t channel, uint16_t fallback = 5865) {
    if (band >= kBandCount || channel >= kChannelsPerBand) return fallback;
    return kBandTable[band][channel];
}

// Nearest match across every band, as the OEM firmware does: an arbitrary
// frequency still lands on a sensible channel.
inline void mhzToBandChannel(uint16_t mhz, uint8_t& band, uint8_t& channel) {
    // Exact hit first. The HD channels sit a few MHz off the analog grid, and a
    // DJI pilot on 5770 must read HD4, not "the nearest Raceband channel".
    for (uint8_t b = 0; b < kBandCount; ++b) {
        for (uint8_t c = 0; c < kChannelsPerBand; ++c) {
            if (kBandTable[b][c] == mhz) { band = b; channel = c; return; }
        }
    }
    uint16_t best = 0xFFFF;
    band = 0;
    channel = 0;
    for (uint8_t b = 0; b < kBandCount; ++b) {
        for (uint8_t c = 0; c < kChannelsPerBand; ++c) {
            const uint16_t f = kBandTable[b][c];
            const uint16_t diff = static_cast<uint16_t>(f > mhz ? f - mhz : mhz - f);
            if (diff < best) {
                best = diff;
                band = b;
                channel = c;
            }
        }
    }
}

inline int racebandIndex(uint16_t mhz) {
    for (uint8_t i = 0; i < kChannelsPerBand; ++i) {
        if (kBandTable[kBandR][i] == mhz) return i;
    }
    return -1;
}

inline bool isRaceband(uint16_t mhz) { return racebandIndex(mhz) >= 0; }

// Index of the closest Raceband channel, for a frequency that is not on it.
inline uint8_t nearestRacebandIndex(uint16_t mhz) {
    uint8_t best = 0;
    uint16_t bestDiff = 0xFFFF;
    for (uint8_t i = 0; i < kChannelsPerBand; ++i) {
        const uint16_t f = kBandTable[kBandR][i];
        const uint16_t diff = static_cast<uint16_t>(f > mhz ? f - mhz : mhz - f);
        if (diff < bestDiff) {
            bestDiff = diff;
            best = i;
        }
    }
    return best;
}

// Step within the Raceband, wrapping at either end. A frequency that is not on
// the Raceband steps from its nearest channel instead of jumping to R1.
inline uint16_t stepRaceband(uint16_t mhz, int dir) {
    if (dir == 0) dir = 1;
    int idx = racebandIndex(mhz);
    if (idx < 0) idx = static_cast<int>(nearestRacebandIndex(mhz));
    const int n = static_cast<int>(kChannelsPerBand);
    return kBandTable[kBandR][((idx + dir) % n + n) % n];
}

}  // namespace sf
