#include "settings_manager.h"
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
