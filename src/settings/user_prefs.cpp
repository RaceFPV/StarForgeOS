#include "settings/user_prefs.h"

#include <cstring>

#include "platform/nvs_store.h"

namespace {

constexpr char kNamespace[] = "sfos";
constexpr char kKeyAudio[] = "audio_en";
constexpr char kKeyView[] = "web_view";

bool g_audio = true;
bool g_view_pilots = true;
bool (*g_audio_hook)() = nullptr;

}  // namespace

namespace user_prefs {

void load() {
    NvsStore prefs;
    // Read-only: a namespace that does not exist yet is the normal first boot.
    if (!prefs.open(kNamespace, true)) return;
    g_audio = prefs.getUChar(kKeyAudio, 1) != 0;
    g_view_pilots = prefs.getUChar(kKeyView, 1) != 0;
    prefs.close();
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

void setAudioTestHook(bool (*hook)()) { g_audio_hook = hook; }

bool testAudio() {
    if (!g_audio_hook) return false;
    return g_audio_hook();
}

}  // namespace user_prefs
