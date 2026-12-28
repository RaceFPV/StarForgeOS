// User-facing device settings the control API owns: whether audio is on, which
// page view (pilots / timer) the browser should open with, and how many pilots
// this board tracks. All are persisted in the "sfos" NVS namespace so a reboot
// keeps them and a board with no saved value answers the same default.
#pragma once

#include <cstdint>

namespace user_prefs {

// Read the saved values once at boot. Safe to skip: the defaults below stand.
void load();

bool audioEnabled();
bool setAudioEnabled(bool on);

const char* webView();            // "pilots" | "timer"
bool setWebView(const char* view);

// How many pilots the board tracks, 1..8 (default 8, the whole board).
// `pilotCountChosen` is false until the user has picked one at least once.
// `askPilotsOnBoot` is the boot-time "How many pilots?" question
// (sfos/pilots_ask, default on): the touchscreen welcome and the web page's
// prompt both ask it. `pilotsPending` is true from boot until that question is
// answered this boot on either UI (any pilot write) - the web page shows its
// prompt while it is set, and the touchscreen welcome is up for it, so the two
// cannot ask twice or leave a stale prompt behind.
uint8_t pilotCount();
bool pilotCountChosen();
bool askPilotsOnBoot();
bool pilotsPending();
bool setPilotCount(uint8_t n);          // 1..8; persists, marks it chosen and answered
bool setAskPilotsOnBoot(bool ask);      // persists; also counts as answering this boot
// Bumped by every pilot write, so the LCD welcome can dismiss itself when the
// web page changes the count while it is on screen.
uint32_t pilotRevision();

// Start countdown, 5 | 10 | 15 seconds (default 5): how long the "5, 4, ... GO!"
// countdown runs before a race starts, on the touchscreen and the web page.
// One of the three lengths only; anything else is refused / falls back to 5.
uint8_t countdownSeconds();
bool setCountdownSeconds(uint8_t seconds);

// The device-side test tone. StandaloneMode registers the hook at begin() when
// the board has an audio output; boards without ENABLE_AUDIO leave it unset and
// testAudio() answers false (the page still speaks in the browser).
void setAudioTestHook(bool (*hook)());
bool testAudio();

}  // namespace user_prefs
