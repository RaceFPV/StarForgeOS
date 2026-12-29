#include "standalone_mode.h"

#include "config/limits.h"
#include "config/settings_rules.h"
#include "platform/hal.h"
#include "session/session.h"
#include "settings/settings.h"
#include "settings/wifi_manager.h"

#if ENABLE_LCD_UI
#include <new>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

void StandaloneMode::begin() {
#if ENABLE_BATTERY_MONITOR
    battery_.begin();
#endif

    // If the AP failed, say so - the web UI, mDNS and the LCD's AP-free pages
    // would otherwise look "just slow".
    if (!wifi_manager::startAccessPoint()) {
        log_line("ERROR: Wi-Fi AP did not come up - the web UI and mDNS will not answer");
    }

    // The RSSI trace is a heap block; take it now, before the web server and
    // the LCD fragment the heap.
    if (Session* sess = session_global::instance()) sess->beginHistory();

    web_.begin();

#if ENABLE_LCD_UI
    beginLcd();
#endif
    log_line("Setup complete!");
}

void StandaloneMode::process() {
#if ENABLE_LCD_UI
    updateLcd();
#endif
    updateBattery();
}

void StandaloneMode::updateBattery() {
#if ENABLE_BATTERY_MONITOR
    static uint32_t last = 0;
    const uint32_t now = hal_millis();
    if (now - last <= 5000) return;
    last = now;

    api::BatteryStatus b;
    b.voltage = battery_.readVoltage();
    b.percentage = battery_.calculatePercentage(b.voltage);
#if defined(USB_DETECT_PIN)
    b.charging = battery_.isUSBConnected();
#endif
    web_.updateBattery(b);
#if ENABLE_LCD_UI
    if (lcd_) {
        std::lock_guard<std::mutex> lock(lcd_->mutex());
        lcd_->updateBattery(b.voltage, b.percentage, b.charging);
    }
#endif
#endif
}

#if ENABLE_LCD_UI
void StandaloneMode::beginLcd() {
    hal_delay_ms(500);  // let the AP settle before the panel's current draw

    lcd_ = new (std::nothrow) LcdUI();
    if (!lcd_ || !lcd_->begin()) {
        log_line("Warning: LCD UI initialization failed");
        delete lcd_;
        lcd_ = nullptr;
        return;
    }

    // Buttons. These run on the UI task with the LCD mutex held; the panel
    // itself follows on the next updateLcd() pass.
    lcd_->setStartCallback([] {
        if (Session* s = session_global::instance()) s->startRace();
    });
    lcd_->setStopCallback([] {
        if (Session* s = session_global::instance()) s->stopRace();
    });
    lcd_->setClearCallback([] {
        if (Session* s = session_global::instance()) s->clearLaps();
    });
    // The threshold is one number: EXIT is derived a fixed gap below ENTER
    // (config/settings_rules.h), whatever gap the stored pair carried.
    lcd_->setThresholdCallback([](uint8_t enter) {
        const sf::StoredThresholds t = sf::thresholdsFromEnter(enter);
        if (Session* s = session_global::instance()) s->setThresholds(t.enter, t.exit);
    });
    // Tapping a pilot tile decides which seat the settings screens act on.
    lcd_->setSeatSelectCallback([](uint8_t seat) {
        if (Session* s = session_global::instance()) s->selectSeat(seat);
    });
    lcd_->setSeatApplyCallback([](uint8_t seat, uint16_t mhz) {
        if (Session* s = session_global::instance()) s->setSeatFrequency(seat, mhz);
    });
    lcd_->setSeatBumpCallback([](uint8_t seat, int dir) {
        if (Session* s = session_global::instance()) s->bumpSeatFrequency(seat, dir);
    });
    // That pilot's own ENTER/EXIT pair; (seat, 0, 0) clears it.
    lcd_->setSeatThresholdCallback([](uint8_t seat, uint8_t enter, uint8_t exit) {
        if (Session* s = session_global::instance()) s->setSeatThresholds(seat, enter, exit);
    });
    // The welcome screen and the settings stepper both report here; the
    // stepper passes dont_ask = false, the welcome screen its toggle.
    lcd_->setPilotCountCallback([](uint8_t count, bool dont_ask) {
        if (Session* s = session_global::instance()) s->setPilotCount(count);
        if (dont_ask) settings::setAskPilotsOnBoot(false);
    });
    lcd_->setAskPilotsCallback([](bool ask) { settings::setAskPilotsOnBoot(ask); });
    lcd_->setCountdownCallback([](uint8_t seconds) { settings::setCountdownSeconds(seconds); });

    const sf::StoredThresholds thr = settings::thresholds();
    lcd_->updateThreshold(thr.enter);
    lcd_->updateAskPilots(settings::askPilotsOnBoot());
    lcd_->updateCountdownSeconds(settings::countdownSeconds());

    // "How many pilots?" at every boot, with the stored count already
    // highlighted, until the user ticks "don't ask again". pilotsPending() is
    // the same boot-scoped flag the web page reads, so whichever UI answers
    // first resolves both; the web server is already up, so the prompt never
    // holds a request back.
    if (settings::pilotsPending()) {
        lcd_->showPilotWelcome(settings::pilotCount());
        welcome_rev_ = settings::pilotRevision();
    }

    // 8 KB stack for LVGL with full-screen rendering.
    if (xTaskCreatePinnedToCore(LcdUI::uiTask, "LcdUI", 8192, lcd_, LCD_PRIORITY, nullptr, 0) !=
        pdPASS) {
        log_line("ERROR: LCD UI task did not start");
    }
}

// Pilot grid + the selected seat's timer screen, 10 Hz.
void StandaloneMode::updateLcd() {
    static uint32_t last = 0;
    static uint8_t last_seat = 0xFF;
    Session* sess = session_global::instance();
    const uint32_t now = hal_millis();
    if (!lcd_ || !sess || now - last < 100) return;

    // Never wait for a frame that is being rendered: the main loop also services
    // the daughterboard. Try again on the next pass.
    std::unique_lock<std::mutex> lock(lcd_->mutex(), std::try_to_lock);
    if (!lock) return;
    last = now;

    const uint8_t sel = sess->selectedSeat();
    if (sel != last_seat) {
        last_seat = sel;
        lcd_->setSelectedSeat(sel);
    }

    constexpr uint8_t kSeats = cfg::kMaxSeats;
    const uint8_t n = sess->seatCount();
    uint8_t rssi[kSeats] = {0};
    uint16_t laps[kSeats] = {0};
    uint16_t mhz[kSeats] = {0};
    uint16_t last_ms[kSeats] = {0};
    uint16_t best_ms[kSeats] = {0};
    for (uint8_t i = 0; i < n; ++i) {
        const SeatSnapshot seat = sess->seat(i);
        rssi[i] = seat.rssi;
        laps[i] = seat.laps;
        mhz[i] = seat.mhz;
        last_ms[i] = seat.last_lap_ms;
        best_ms[i] = seat.best_lap_ms;
        // Each seat's effective pair (override, else global).
        bool own = false;
        const sf::StoredThresholds thr = sess->seatThresholds(i, &own);
        lcd_->updateSeatThresholds(i, thr.enter, thr.exit, own);
    }
    lcd_->updateSeats(rssi, laps, mhz, last_ms, best_ms, n);

    // The count was chosen somewhere else (the web page) while the welcome
    // prompt was up: leave it for the grid/timer.
    if (lcd_->pilotWelcomeActive() && settings::pilotRevision() != welcome_rev_) {
        lcd_->dismissPilotWelcome();
    }

    // The timer screen follows the selected pilot.
    lcd_->updateRSSI(rssi[sel]);
    lcd_->updateLapCount(laps[sel]);
    lcd_->updateRaceStatus(sess->raceActive());
    uint16_t times[LcdUI::LAP_ROWS] = {0};
    sf::LapTimer::Window window;
    const uint8_t count = sess->lapHistory(sel, times, LcdUI::LAP_ROWS, nullptr, &window);
    lcd_->updateLapTimes(times, count, window.first_lap);

    // The config page: the global threshold, P1's level for its graph, and the
    // two settings the web page can change behind its back.
    lcd_->updateThreshold(sess->thresholds().enter);
    lcd_->updateThresholdGraph(rssi[0]);
    lcd_->updateAskPilots(settings::askPilotsOnBoot());
    lcd_->updateCountdownSeconds(settings::countdownSeconds());
}
#endif
