#include "settings/user_prefs.h"

#include <cstring>

#include "platform/nvs_store.h"

namespace {

constexpr char kNamespace[] = "sfos";
constexpr char kKeyAudio[] = "audio_en";
constexpr char kKeyView[] = "web_view";
constexpr char kKeyPilots[] = "pilots";
constexpr char kKeyPilotsSet[] = "pilots_set";
constexpr char kKeyPilotsAsk[] = "pilots_ask";
constexpr char kKeyCountdown[] = "countdown";

constexpr uint8_t kMinPilots = 1;
constexpr uint8_t kMaxPilots = 8;
constexpr uint8_t kDefaultPilots = 8;
constexpr uint8_t kDefaultCountdown = 5;

bool g_audio = true;
bool g_view_pilots = true;
uint8_t g_pilots = kDefaultPilots;
bool g_pilots_chosen = false;
bool g_pilots_ask = true;
// True from boot while the "How many pilots?" question is unanswered this
// boot. Raised by the first load() only: StandaloneMode::begin() re-reads the
// prefs and must not undo an answer with it.
bool g_pilots_pending = false;
bool g_loaded = false;
uint32_t g_pilots_rev = 0;
uint8_t g_countdown = kDefaultCountdown;
bool (*g_audio_hook)() = nullptr;

// Only the three offered lengths are valid; a blank key or a value from some
// other build falls back to the 5 s default.
uint8_t clampCountdown(uint8_t s) {
    return (s == 5 || s == 10 || s == 15) ? s : kDefaultCountdown;
}

uint8_t clampPilots(uint8_t n) {
    // A value written by a build that knew more seats (or a blank key) must not
    // park the board at 0 pilots, which would hide every tile.
    if (n < kMinPilots) return kMinPilots;
    if (n > kMaxPilots) return kMaxPilots;
    return n;
}

}  // namespace

namespace user_prefs {

void load() {
    NvsStore prefs;
    // Read-only: a namespace that does not exist yet is the normal first boot
    // (the defaults below stand, and ask is on, so the question is pending).
    if (prefs.open(kNamespace, true)) {
        g_audio = prefs.getUChar(kKeyAudio, 1) != 0;
        g_view_pilots = prefs.getUChar(kKeyView, 1) != 0;
        g_pilots = clampPilots(prefs.getUChar(kKeyPilots, kDefaultPilots));
        g_pilots_chosen = prefs.getUChar(kKeyPilotsSet, 0) != 0;
        g_pilots_ask = prefs.getUChar(kKeyPilotsAsk, 1) != 0;
        g_countdown = clampCountdown(prefs.getUChar(kKeyCountdown, kDefaultCountdown));
        prefs.close();
    }
    if (!g_loaded) {
        g_pilots_pending = g_pilots_ask;
        g_loaded = true;
    }
}

bool audioEnabled() { return g_audio; }

bool setAudioEnabled(bool on) {
    g_audio = on;
    NvsStore prefs;
    if (!prefs.open(kNamespace, false)) return false;
    const bool ok = prefs.putUChar(kKeyAudio, on ? 1 : 0) != 0;
    prefs.close();
    return ok;
}

const char* webView() { return g_view_pilots ? "pilots" : "timer"; }

bool setWebView(const char* view) {
    if (!view) return false;
    const bool pilots = std::strcmp(view, "pilots") == 0;
    if (!pilots && std::strcmp(view, "timer") != 0) return false;
    g_view_pilots = pilots;
    NvsStore prefs;
    if (!prefs.open(kNamespace, false)) return false;
    const bool ok = prefs.putUChar(kKeyView, pilots ? 1 : 0) != 0;
    prefs.close();
    return ok;
}

uint8_t pilotCount() { return g_pilots; }
bool pilotCountChosen() { return g_pilots_chosen; }
bool askPilotsOnBoot() { return g_pilots_ask; }
bool pilotsPending() { return g_pilots_pending; }
uint32_t pilotRevision() { return g_pilots_rev; }

bool setPilotCount(uint8_t n) {
    if (n < kMinPilots || n > kMaxPilots) return false;
    g_pilots = n;
    g_pilots_chosen = true;
    g_pilots_pending = false;   // answered the boot question, on either UI
    ++g_pilots_rev;
    NvsStore prefs;
    if (!prefs.open(kNamespace, false)) return false;
    bool ok = prefs.putUChar(kKeyPilots, n) != 0;
    ok = prefs.putUChar(kKeyPilotsSet, 1) != 0 && ok;
    prefs.close();
    return ok;
}

bool setAskPilotsOnBoot(bool ask) {
    g_pilots_ask = ask;
    g_pilots_pending = false;   // any pilot-setting write resolves this boot's prompt
    ++g_pilots_rev;
    NvsStore prefs;
    if (!prefs.open(kNamespace, false)) return false;
    const bool ok = prefs.putUChar(kKeyPilotsAsk, ask ? 1 : 0) != 0;
    prefs.close();
    return ok;
}

uint8_t countdownSeconds() { return g_countdown; }

bool setCountdownSeconds(uint8_t seconds) {
    if (seconds != 5 && seconds != 10 && seconds != 15) return false;
    g_countdown = seconds;
    NvsStore prefs;
    if (!prefs.open(kNamespace, false)) return false;
    const bool ok = prefs.putUChar(kKeyCountdown, seconds) != 0;
    prefs.close();
    return ok;
}

void setAudioTestHook(bool (*hook)()) { g_audio_hook = hook; }

bool testAudio() {
    if (!g_audio_hook) return false;
    return g_audio_hook();
}

}  // namespace user_prefs
