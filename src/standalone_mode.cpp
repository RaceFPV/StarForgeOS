#include "standalone_mode.h"
#include "session/session.h"
#include "config/config_globals.h"
#include "config/settings_rules.h"
#include "settings/settings_manager.h"
#include "settings/user_prefs.h"
#include "settings/wifi_manager.h"
#include "web/web_server.h"

#if ENABLE_BATTERY_MONITOR && defined(BATTERY_ADC_PIN)
#include "hardware/battery_monitor.h"
#endif

#if ENABLE_LCD_UI
StandaloneMode* StandaloneMode::_lcdInstance = nullptr;
#endif

StandaloneMode::StandaloneMode() {
    // Create module managers
    _settingsManager = new SettingsManager();
    _wifiManager = new WiFiManager();
    _webServer = new WebServerManager();

#if ENABLE_BATTERY_MONITOR
    #if defined(BATTERY_ADC_PIN)
        _batteryMonitor = new BatteryMonitor();
    #else
        _batteryMonitor = nullptr;
    #endif
#endif

#if ENABLE_LCD_UI
    _lcdUI = nullptr;
    _lcdInstance = this;
#endif
}

void StandaloneMode::begin() {
    // Audio and page-view preferences live in NVS; read them before the web
    // server can answer for them.
    user_prefs::load();

#if ENABLE_BATTERY_MONITOR
    #if defined(BATTERY_ADC_PIN)
        _batteryMonitor->begin();
    #else
        log_line("Warning: ENABLE_BATTERY_MONITOR=1 but BATTERY_ADC_PIN not defined. Battery monitoring disabled.");
    #endif
#endif

    // Initialize the WiFi AP; setupAP() returns once WIFI_EVENT_AP_START has
    // fired (no blind sleep here any more). If it failed, say so - the web UI,
    // mDNS and the LCD's AP-free pages would otherwise look "just slow".
    if (!_wifiManager->setupAP() || !_wifiManager->isUp()) {
        log_line("ERROR: Wi-Fi AP did not come up - the web UI and mDNS will not answer");
    }

    // The RSSI trace is a heap block; take it now, before the web server and
    // the LCD fragment the heap.
    if (Session* sess = session_global::instance()) {
        sess->beginHistory();
    }

    // Initialize web server
    _webServer->begin(_settingsManager);
#if ENABLE_LCD_UI
    // The web can start/stop/clear a race; keep the touchscreen in step.
    _webServer->setRaceStateCallback(StandaloneMode::lcdRaceStateCallback);
#endif

    // Load the saved pass thresholds and hand them to the session (it pushes
    // them to the node on the next connect).
    uint8_t enter_rssi = ENTER_RSSI;
    uint8_t exit_rssi = EXIT_RSSI;
    _settingsManager->loadThresholds(&enter_rssi, &exit_rssi);
    if (Session* sess = session_global::instance()) {
        sess->setThresholds(enter_rssi, exit_rssi);
        // Per-pilot overrides (pilot screen / web): installed without a push,
        // the connect handler sends each seat's effective pair.
        uint8_t se[8] = {0}, sx[8] = {0};
        if (_settingsManager->loadSeatThresholds(se, sx)) sess->restoreSeatThresholds(se, sx);
    }

#if ENABLE_LCD_UI
    // Give WiFi more time to settle before the LCD (I2C shares the bus start).
    hal_delay_ms(500);

    log_line("\n====================================");
    log_line("Initializing LCD UI");
    log_line("====================================");

    _lcdUI = new LcdUI();
    if (_lcdUI && _lcdUI->begin()) {
        _lcdUI->setStartCallback(lcdStartCallback);
        _lcdUI->setStopCallback(lcdStopCallback);
        _lcdUI->setClearCallback(lcdClearCallback);
        _lcdUI->setThresholdCallback(lcdThresholdCallback);
        // Tapping a pilot tile decides which seat the settings screens act on.
        _lcdUI->setSeatSelectCallback([](uint8_t seat) {
            if (Session* sess = session_global::instance()) sess->selectSeat(seat);
        });
        _lcdUI->setSeatApplyCallback([](uint8_t seat, uint16_t mhz) {
            if (Session* sess = session_global::instance()) sess->setSeatFrequency(seat, mhz);
        });
        _lcdUI->setSeatBumpCallback([](uint8_t seat, int dir) {
            if (Session* sess = session_global::instance()) sess->bumpSeatFrequency(seat, dir);
        });
        // Pilot screen threshold +/-: that pilot's own ENTER/EXIT override;
        // (seat, 0, 0) clears it and the pilot follows the global pair again.
        _lcdUI->setSeatThresholdCallback([](uint8_t seat, uint8_t enter, uint8_t exit) {
            Session* sess = session_global::instance();
            if (!sess || !sess->setSeatThresholds(seat, enter, exit)) return;
            if (_lcdInstance && _lcdInstance->_settingsManager) {
                _lcdInstance->_settingsManager->saveSeatThreshold(seat, enter, exit);
            }
            log_fmt("[LCD] P%u threshold: %s enter=%u exit=%u\n", (unsigned)(seat + 1),
                    enter ? "own" : "global", (unsigned)enter, (unsigned)exit);
        });
        // The welcome screen and the settings stepper both report here; the
        // stepper passes dont_ask = false, the welcome screen its toggle.
        _lcdUI->setPilotCountCallback([](uint8_t count, bool dont_ask) {
            if (Session* sess = session_global::instance()) sess->setPilotCount(count);
            if (dont_ask) user_prefs::setAskPilotsOnBoot(false);
        });
        // The config page's "Ask at boot" toggle flips the same flag as the web
        // page's "Ask how many pilots?" checkbox.
        _lcdUI->setAskPilotsCallback([](bool ask) { user_prefs::setAskPilotsOnBoot(ask); });
        // Config page Countdown buttons: the same sfos/countdown the web page's
        // select writes; the 100 ms pass feeds the value back to both UIs.
        _lcdUI->setCountdownCallback([](uint8_t seconds) { user_prefs::setCountdownSeconds(seconds); });

        _lcdUI->updateThreshold(enter_rssi);
        _lcdUI->updateAskPilots(user_prefs::askPilotsOnBoot());
        _lcdUI->updateCountdownSeconds(user_prefs::countdownSeconds());

        // "How many pilots?" at every boot, with the stored count already
        // highlighted, until the user ticks "don't ask again". pilotsPending()
        // is the same boot-scoped flag the web page reads (pilots_pending in
        // /api/status): whichever UI answers first resolves both, and the
        // web server was already started above, so the prompt never holds a
        // request up.
        if (user_prefs::pilotsPending()) {
            Session* sess = session_global::instance();
            _lcdUI->showPilotWelcome(sess ? sess->seatCount() : user_prefs::pilotCount());
            _welcomeRev = user_prefs::pilotRevision();
        }

        // ESP32-S3: pin the UI task to Core 0 with the web server; 8 KB stack
        // for LVGL with full-screen rendering.
        xTaskCreatePinnedToCore(LcdUI::uiTask, "LcdUI", 8192, _lcdUI, LCD_PRIORITY, &_lcdTaskHandle, 0);
        log_line("LCD UI task created on Core 0");
    } else {
        log_line("Warning: LCD UI initialization failed");
        if (_lcdUI) {
            delete _lcdUI;
            _lcdUI = nullptr;
        }
    }
#endif

    log_line("Setup complete!");
}

void StandaloneMode::process() {
#if ENABLE_LCD_UI
    // Pilot grid + the selected seat's timer screen, 10 Hz. The grid is fed
    // with plain arrays; the UI never takes a link lock.
    if (_lcdUI) {
        static uint32_t last_lcd_update = 0;
        static uint8_t last_seat = 0xFF;
        const uint32_t now = hal_millis();
        if (now - last_lcd_update >= 100) {
            last_lcd_update = now;
            Session* sess = session_global::instance();
            if (sess) {
                const uint8_t sel = sess->selectedSeat();
                if (sel != last_seat) {
                    last_seat = sel;
                    _lcdUI->setSelectedSeat(sel);
                }

                const uint8_t n = sess->seatCount();
                uint8_t rssi[8] = {0};
                uint16_t laps[8] = {0};
                uint16_t mhz[8] = {0};
                uint16_t lap_times[8] = {0};
                uint16_t best_times[8] = {0};
                for (uint8_t i = 0; i < n && i < 8; ++i) {
                    const SeatSnapshot seat = sess->seat(i);
                    rssi[i] = seat.rssi;
                    laps[i] = seat.laps;
                    mhz[i] = seat.mhz;
                    lap_times[i] = seat.last_lap_ms;
                    best_times[i] = seat.best_lap_ms;
                }
                _lcdUI->updateSeats(rssi, laps, mhz, lap_times, best_times, n);

                // The count was chosen somewhere else (the web page) while
                // the welcome prompt was up: leave it for the grid/timer.
                if (_lcdUI->pilotWelcomeActive() &&
                    user_prefs::pilotRevision() != _welcomeRev) {
                    _lcdUI->dismissPilotWelcome();
                }

                // The timer screen follows the selected pilot.
                const SeatSnapshot active = sess->seat(sel);
                _lcdUI->updateRSSI(active.rssi);
                _lcdUI->updateLapCount(active.laps);
                _lcdUI->updateRaceStatus(sess->raceActive());
                _lcdUI->updateThreshold(sess->enterRssi());
                // Per-pilot thresholds: each seat's effective pair (override,
                // else global) for the pilot screen, and P1's RSSI for the
                // config page graph.
                for (uint8_t i = 0; i < n; ++i) {
                    _lcdUI->updateSeatThresholds(i, sess->seatEnterRssi(i), sess->seatExitRssi(i),
                                                 sess->seatThresholdOverride(i));
                }
                _lcdUI->updateThresholdGraph(sess->seat(0).rssi);
                // Keep the config toggle and the countdown pick in step with
                // the web page / welcome (both live in sfos NVS).
                _lcdUI->updateAskPilots(user_prefs::askPilotsOnBoot());
                _lcdUI->updateCountdownSeconds(user_prefs::countdownSeconds());

                uint16_t times[8] = {0};
                const uint8_t count = sess->lapHistory(sel, times, 8);
                _lcdUI->updateLapTimes(times, count);
            }
        }
    }
#endif

#if ENABLE_BATTERY_MONITOR
    // Battery monitoring polling: update every 5 seconds, share with the web
    // cache and the LCD.
    if (_batteryMonitor != nullptr) {
        static unsigned long last_battery_update = 0;
        if (hal_millis() - last_battery_update > 5000) {
            float voltage = _batteryMonitor->readVoltage();
            uint8_t percentage = _batteryMonitor->calculatePercentage(voltage);

#if defined(USB_DETECT_PIN)
            bool isCharging = _batteryMonitor->isUSBConnected();
#else
            bool isCharging = false;
#endif

            _webServer->updateBatteryStatus(voltage, percentage, isCharging);

#if ENABLE_LCD_UI
            if (_lcdUI) {
                _lcdUI->updateBattery(voltage, percentage, isCharging);
            }
#endif

            last_battery_update = hal_millis();
        }
    }
#endif
}

#if ENABLE_LCD_UI
// LCD button callbacks (static, called from the LCD UI task). In 3.x these
// only moved the local race flags; a C5 race is armed by Session, so these go
// there now.
void StandaloneMode::lcdStartCallback() {
    if (Session* sess = session_global::instance()) sess->startRace();
    if (_lcdInstance && _lcdInstance->_lcdUI) {
        _lcdInstance->_lcdUI->updateRaceStatus(true);
        _lcdInstance->_lcdUI->updateLapCount(0);
        _lcdInstance->_lcdUI->updateLapTimes(nullptr, 0);
    }
    log_line("[LCD] Race started!");
}

void StandaloneMode::lcdStopCallback() {
    if (Session* sess = session_global::instance()) sess->stopRace();
    if (_lcdInstance && _lcdInstance->_lcdUI) {
        _lcdInstance->_lcdUI->updateRaceStatus(false);
    }
    log_line("[LCD] Race stopped!");
}

void StandaloneMode::lcdClearCallback() {
    if (Session* sess = session_global::instance()) sess->clearLaps();
    if (_lcdInstance && _lcdInstance->_lcdUI) {
        _lcdInstance->_lcdUI->updateLapCount(0);
        _lcdInstance->_lcdUI->updateLapTimes(nullptr, 0);
    }
    log_line("[LCD] Laps cleared!");
}

// Threshold +/- on the timer screen: move ENTER, keep the ENTER-EXIT gap the
// calibration left, push, and persist.
void StandaloneMode::lcdThresholdCallback(uint8_t enter) {
    Session* sess = session_global::instance();
    if (!sess) return;
    // The threshold is one number: EXIT is derived a fixed gap below ENTER
    // (config/settings_rules.h) instead of preserving whatever gap the stored
    // pair happened to carry.
    const sf::StoredThresholds t = sf::thresholdsFromEnter(enter);
    sess->setThresholds(t.enter, t.exit);
    if (_lcdInstance && _lcdInstance->_settingsManager) {
        _lcdInstance->_settingsManager->saveThresholds(t.enter, t.exit);
    }
    log_fmt("[LCD] Thresholds set: enter=%u exit=%u\n", t.enter, t.exit);
}

// The web can start, stop and clear a race as well as the touchscreen can.
// Before this callback existed a race started from the page left the LCD on
// its "ready" screen and its lap counter untouched.
void StandaloneMode::lcdRaceStateCallback(WebRaceEvent ev) {
    if (!_lcdInstance || !_lcdInstance->_lcdUI) return;
    if (ev == WebRaceEvent::Started) {
        _lcdInstance->_lcdUI->updateRaceStatus(true);
        _lcdInstance->_lcdUI->updateLapCount(0);
        _lcdInstance->_lcdUI->updateLapTimes(nullptr, 0);
    } else if (ev == WebRaceEvent::Stopped) {
        _lcdInstance->_lcdUI->updateRaceStatus(false);
    } else {  // Cleared
        _lcdInstance->_lcdUI->updateLapCount(0);
        _lcdInstance->_lcdUI->updateLapTimes(nullptr, 0);
    }
}
#endif
