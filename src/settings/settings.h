// Everything the board remembers across a reboot, in one place.
//
// All of it lives in the "sfos" NVS namespace; the keys and their history are at
// the top of settings.cpp. A board with no saved value answers the defaults.
// Setters write through to flash and return whether the write stuck.
//
// Compile-time configuration (pins, features, Wi-Fi) is config/config.h.
#pragma once

#include <cstdint>

#include "config/limits.h"
#include "config/settings_rules.h"

namespace settings {

// Read the saved values. Call once, early: the getters below answer from RAM.
void load();

// --- pass thresholds --------------------------------------------------------
// The global ENTER/EXIT pair, and each pilot's own pair where one is set
// (enter == 0 means "no override, follow the global pair"). 3.x boards stored a
// single threshold; it is migrated on load and still written back.
sf::StoredThresholds thresholds();
bool setThresholds(uint8_t enter, uint8_t exit);
sf::StoredThresholds seatThresholds(uint8_t seat);
bool setSeatThresholds(uint8_t seat, uint8_t enter, uint8_t exit);  // enter 0 clears

// --- pilots -----------------------------------------------------------------
// How many pilots the board tracks, 1..8 (default 8, the whole board).
// `pilotCountChosen` is false until the user has picked one at least once.
// `askPilotsOnBoot` is the boot-time "How many pilots?" question (default on):
// the touchscreen welcome and the web page's prompt both ask it.
// `pilotsPending` is true from boot until that question is answered this boot on
// either UI (any pilot write), so the two cannot ask twice or leave a stale
// prompt behind.
uint8_t pilotCount();
bool pilotCountChosen();
bool askPilotsOnBoot();
bool pilotsPending();
bool setPilotCount(uint8_t n);          // 1..8; marks it chosen and answered
bool setAskPilotsOnBoot(bool ask);      // also counts as answering this boot
// Bumped by every pilot write, so the LCD welcome can dismiss itself when the
// web page changes the count while it is on screen.
uint32_t pilotRevision();

// --- race start -------------------------------------------------------------
// How long the "5, 4, ... GO!" countdown runs before a race starts, on the
// touchscreen and the web page: one of cfg::kCountdowns.
uint8_t countdownSeconds();
bool setCountdownSeconds(uint8_t seconds);

// --- web page ---------------------------------------------------------------
bool audioEnabled();                    // browser speech for laps
bool setAudioEnabled(bool on);
const char* webView();                  // "pilots" | "timer"
bool setWebView(const char* view);

// --- touchscreen ------------------------------------------------------------
uint8_t brightness();                   // 10..100 %, default 100
bool setBrightness(uint8_t percent);

}  // namespace settings
