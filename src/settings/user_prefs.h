// Two small user-facing settings the control API owns: whether audio is on,
// and which page view (pilots / timer) the browser should open with. Both are
// persisted in the "sfos" NVS namespace so a reboot keeps them and a board with
// no saved value answers the same default.
#pragma once

#include <cstdint>

namespace user_prefs {

// Read the saved values once at boot. Safe to skip: the defaults below stand.
void load();

bool audioEnabled();
bool setAudioEnabled(bool on);

const char* webView();            // "pilots" | "timer"
bool setWebView(const char* view);

// The device-side test tone. StandaloneMode registers the hook at begin() when
// the board has an audio output; boards without ENABLE_AUDIO leave it unset and
// testAudio() answers false (the page still speaks in the browser).
void setAudioTestHook(bool (*hook)());
bool testAudio();

}  // namespace user_prefs
