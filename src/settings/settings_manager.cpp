#include "settings_manager.h"
#include <cstdio>
#include "config/config.h"
#include "config/settings_rules.h"
#include "platform/nvs_store.h"

SettingsManager::SettingsManager() {
    // Constructor - no initialization needed
}

bool SettingsManager::loadThresholds(uint8_t* enter, uint8_t* exit) {
    if (!enter || !exit) return false;

    NvsStore prefs;

    // Open preferences in read-only mode
    if (!prefs.open("sfos", true)) {
        log_line("Failed to open preferences for reading (NVS may not be initialized)");
        log_line("This is normal on first boot - settings will be saved after first change");
        return false;
    }

    // Check if settings exist (using a magic number to verify initialization)
    uint32_t magic = prefs.getUInt("magic", 0);
    if (magic != MAGIC_NUMBER) {
        log_line("No saved settings found (magic number mismatch or first boot), using defaults");
        log_fmt("Expected magic: 0x%08X, Found: 0x%08X\n", MAGIC_NUMBER, magic);
        prefs.close();
        return false;
    }

    // v2 pair, v1 single threshold, or the compiled defaults. The rule lives
    // in config/settings_rules.h so the host suite can pin the migration.
    const sf::StoredThresholds stored = sf::resolveThresholds(
        prefs.getUChar("enter_rssi", 0), prefs.getUChar("exit_rssi", 0),
        prefs.getUChar("threshold", ENTER_RSSI), ENTER_RSSI, EXIT_RSSI);
    prefs.close();

    *enter = stored.enter;
    *exit = stored.exit;

    log_line("\n=== Loaded Settings from Flash ===");
    log_fmt("Enter RSSI: %d, Exit RSSI: %d\n", stored.enter, stored.exit);
    log_line("===================================\n");
    return true;
}

bool SettingsManager::saveThresholds(uint8_t enter, uint8_t exit) {
    NvsStore prefs;

    // Try to open preferences in read-write mode with retry logic
    // Sometimes NVS needs a small delay if it was just accessed
    bool opened = false;
    for (int attempt = 0; attempt < 3; attempt++) {
        if (attempt > 0) {
            hal_delay_ms(10);  // Small delay between retries
        }
        opened = prefs.open("sfos", false);
        if (opened) break;
    }

    if (!opened) {
        log_line("ERROR: Failed to open preferences for writing after 3 attempts");
        log_line("This may indicate NVS partition issue or namespace conflict");
        log_fmt("NVS namespace: sfos, mode: read-write\n");
        return false;
    }

    // Save magic number to indicate settings are valid
    bool magicOk = prefs.putUInt("magic", MAGIC_NUMBER);
    if (!magicOk) {
        log_line("ERROR: Failed to write magic number");
        prefs.close();
        return false;
    }

    prefs.putUChar("enter_rssi", enter);
    prefs.putUChar("exit_rssi", exit);
    // Keep legacy threshold for backward compatibility
    prefs.putUChar("threshold", sf::legacyThresholdByte(enter));

    prefs.close();

    log_fmt("Settings saved to flash: Enter RSSI=%d, Exit RSSI=%d\n", enter, exit);
    return true;
}

// Per-pilot override keys: "se0".."se7" (enter) and "sx0".."sx7" (exit).
// Both inside the 15-char NVS key limit, and a missing key reads as 0 = "no
// override", so a board that has never used overrides needs no migration.
static void seatThresholdKey(char* out, size_t cap, char prefix, uint8_t seat) {
    snprintf(out, cap, "%c%c%u", 's', prefix, (unsigned)(seat & 7));
}

bool SettingsManager::loadSeatThresholds(uint8_t* enter, uint8_t* exit) {
    if (!enter || !exit) return false;
    for (uint8_t i = 0; i < 8; ++i) {
        enter[i] = 0;
        exit[i] = 0;
    }

    NvsStore prefs;
    if (!prefs.open("sfos", true)) return false;
    if (prefs.getUInt("magic", 0) != MAGIC_NUMBER) {
        prefs.close();
        return false;
    }
    for (uint8_t i = 0; i < 8; ++i) {
        char k[8];
        seatThresholdKey(k, sizeof(k), 'e', i);
        const uint8_t e = prefs.getUChar(k, 0);
        seatThresholdKey(k, sizeof(k), 'x', i);
        const uint8_t x = prefs.getUChar(k, 0);
        // Only a pair that could actually be used counts as an override.
        if (e != 0 && e > x) {
            enter[i] = e;
            exit[i] = x;
        }
    }
    prefs.close();

    uint8_t n = 0;
    for (uint8_t i = 0; i < 8; ++i)
        if (enter[i]) ++n;
    if (n) log_fmt("Loaded %u per-pilot threshold override(s) from flash\n", (unsigned)n);
    return true;
}

bool SettingsManager::saveSeatThreshold(uint8_t seat, uint8_t enter, uint8_t exit) {
    if (seat >= 8) return false;
    if (enter != 0 && enter <= exit) return false;

    NvsStore prefs;
    bool opened = false;
    for (int attempt = 0; attempt < 3; attempt++) {
        if (attempt > 0) hal_delay_ms(10);
        opened = prefs.open("sfos", false);
        if (opened) break;
    }
    if (!opened) {
        log_line("ERROR: Failed to open preferences for seat threshold write");
        return false;
    }
    if (prefs.getUInt("magic", 0) != MAGIC_NUMBER) prefs.putUInt("magic", MAGIC_NUMBER);

    char k[8];
    // 0 clears the override (the seat follows the global pair again).
    seatThresholdKey(k, sizeof(k), 'e', seat);
    prefs.putUChar(k, enter);
    seatThresholdKey(k, sizeof(k), 'x', seat);
    prefs.putUChar(k, enter ? exit : 0);
    prefs.close();

    if (enter == 0) log_fmt("Seat %u threshold override cleared\n", (unsigned)seat);
    else log_fmt("Seat %u threshold override saved: enter=%u exit=%u\n", (unsigned)seat, enter, exit);
    return true;
}
