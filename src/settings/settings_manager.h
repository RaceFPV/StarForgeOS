#ifndef SETTINGS_MANAGER_H
#define SETTINGS_MANAGER_H

#include <cstdint>

#include "platform/hal.h"

// Threshold persistence in NVS ("sfos" namespace).
//
// v3.x saved these on the TimingCore; 4.x has no local RF front end, so the
// pair is just two bytes the host keeps and pushes to the node. The stored
// layout is unchanged (v1 `threshold`, v2 `enter_rssi`/`exit_rssi`), so a board
// that ran 3.2.0 boots 4.0 with the thresholds it had already calibrated.
class SettingsManager {
public:
    SettingsManager();

    // Fills the pair from NVS (migrating the v1 single threshold), or leaves
    // the compiled defaults. Returns true when saved settings were found.
    bool loadThresholds(uint8_t* enter, uint8_t* exit);

    // Saves the pair plus the legacy v1 byte.
    bool saveThresholds(uint8_t enter, uint8_t exit);

    // Per-pilot overrides: two bytes per seat (enter, exit) under keys "se<N>"
    // and "sx<N>". A seat with no override has enter == 0 (follow the global
    // pair). loadSeatThresholds fills two 8-byte arrays (zero = none) and
    // returns true when the sfos namespace was readable at all.
    bool loadSeatThresholds(uint8_t* enter, uint8_t* exit);
    // enter == 0 clears the seat's override.
    bool saveSeatThreshold(uint8_t seat, uint8_t enter, uint8_t exit);

private:
    static const uint32_t MAGIC_NUMBER = 0x53464F53;  // "SFOS" in hex
};

#endif // SETTINGS_MANAGER_H
