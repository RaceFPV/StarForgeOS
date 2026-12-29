#include "settings/settings.h"

#include <cstdio>
#include <cstring>
#include <mutex>

#include "config/config.h"
#include "platform/hal.h"
#include "platform/nvs_store.h"
#include "platform/spiffs_vfs.h"

namespace {

// The stored layout. These names are on every board in the field: add keys,
// never rename or reuse one.
constexpr char kNamespace[] = "sfos";
constexpr char kKeyMagic[] = "magic";            // kMagic once thresholds were saved
constexpr char kKeyEnter[] = "enter_rssi";       // v2 pair
constexpr char kKeyExit[] = "exit_rssi";
constexpr char kKeyThresholdV1[] = "threshold";  // v1 single value, still written
constexpr char kKeyAudio[] = "audio_en";
constexpr char kKeyView[] = "web_view";
constexpr char kKeyPilots[] = "pilots";
constexpr char kKeyPilotsSet[] = "pilots_set";
constexpr char kKeyPilotsAsk[] = "pilots_ask";
constexpr char kKeyCountdown[] = "countdown";
constexpr char kKeyBrightness[] = "lcd_bright";
// Per-pilot pairs: "se0".."se7" (enter) and "sx0".."sx7" (exit).

constexpr uint32_t kMagic = 0x53464F53;  // "SFOS"
constexpr uint8_t kSeats = cfg::kMaxSeats;

// The HTTP and LCD tasks both write, everyone reads. Held across the NVS write
// too, so the value in memory and the one in flash cannot end up different.
// Nothing here calls out to anything that takes another lock.
std::mutex g_mu;
using Lock = std::lock_guard<std::mutex>;

sf::StoredThresholds g_thr{ENTER_RSSI, EXIT_RSSI};
sf::StoredThresholds g_seat_thr[kSeats];
bool g_audio = true;
bool g_view_pilots = true;
uint8_t g_pilots = kSeats;
bool g_pilots_chosen = false;
bool g_pilots_ask = true;
bool g_pilots_pending = true;
uint32_t g_pilots_rev = 0;
uint8_t g_countdown = cfg::kCountdowns[0];
uint8_t g_brightness = 0;  // 0 = not in NVS

struct SeatKey {
    char name[4];
    SeatKey(char kind, uint8_t seat) : name{'s', kind, (char)('0' + seat), '\0'} {}
};

bool save(const char* key, uint8_t value) {
    NvsStore nvs(kNamespace, false);
    nvs.putUChar(key, value);
    return nvs.close();
}

bool usablePair(uint8_t enter, uint8_t exit) { return enter != 0 && enter > exit; }

bool usableBrightness(int percent) { return percent >= 10 && percent <= 100; }

void loadThresholds(const NvsStore& nvs) {
    // Without the magic the pair was never saved by this firmware family.
    if (nvs.getUInt(kKeyMagic, 0) != kMagic) {
        log_line("No saved thresholds, using defaults");
        return;
    }
    g_thr = sf::resolveThresholds(nvs.getUChar(kKeyEnter, 0), nvs.getUChar(kKeyExit, 0),
                                  nvs.getUChar(kKeyThresholdV1, ENTER_RSSI), ENTER_RSSI, EXIT_RSSI);
    uint8_t own = 0;
    for (uint8_t i = 0; i < kSeats; ++i) {
        const uint8_t e = nvs.getUChar(SeatKey('e', i).name, 0);
        const uint8_t x = nvs.getUChar(SeatKey('x', i).name, 0);
        // Only a pair that could actually be used counts as an override.
        if (!usablePair(e, x)) continue;
        g_seat_thr[i] = {e, x};
        ++own;
    }
    log_fmt("Thresholds: enter=%u exit=%u (+%u per-pilot)\n", g_thr.enter, g_thr.exit, (unsigned)own);
}

}  // namespace

namespace settings {

void load() {
    Lock lock(g_mu);
    // Read-only: a namespace that does not exist yet is the normal first boot.
    NvsStore nvs(kNamespace, true);
    if (nvs.isOpen()) {
        loadThresholds(nvs);
        g_audio = nvs.getUChar(kKeyAudio, 1) != 0;
        g_view_pilots = nvs.getUChar(kKeyView, 1) != 0;
        // A value written by a build that knew more seats (or a blank key) must
        // not park the board at 0 pilots, which would hide every tile.
        const uint8_t n = nvs.getUChar(kKeyPilots, kSeats);
        g_pilots = n < 1 ? 1 : (n > kSeats ? kSeats : n);
        g_pilots_chosen = nvs.getUChar(kKeyPilotsSet, 0) != 0;
        g_pilots_ask = nvs.getUChar(kKeyPilotsAsk, 1) != 0;
        const uint8_t cd = nvs.getUChar(kKeyCountdown, cfg::kCountdowns[0]);
        g_countdown = cfg::isCountdown(cd) ? cd : cfg::kCountdowns[0];
        g_brightness = nvs.getUChar(kKeyBrightness, 0);
    }
    g_pilots_pending = g_pilots_ask;
}

sf::StoredThresholds thresholds() {
    Lock lock(g_mu);
    return g_thr;
}

bool setThresholds(uint8_t enter, uint8_t exit) {
    Lock lock(g_mu);
    g_thr = {enter, exit};
    NvsStore nvs(kNamespace, false);
    nvs.putUInt(kKeyMagic, kMagic);
    nvs.putUChar(kKeyEnter, enter);
    nvs.putUChar(kKeyExit, exit);
    nvs.putUChar(kKeyThresholdV1, sf::legacyThresholdByte(enter));
    return nvs.close();
}

sf::StoredThresholds seatThresholds(uint8_t seat) {
    Lock lock(g_mu);
    return seat < kSeats ? g_seat_thr[seat] : sf::StoredThresholds{};
}

bool setSeatThresholds(uint8_t seat, uint8_t enter, uint8_t exit) {
    if (seat >= kSeats || (enter != 0 && !usablePair(enter, exit))) return false;
    if (enter == 0) exit = 0;
    Lock lock(g_mu);
    g_seat_thr[seat] = {enter, exit};
    NvsStore nvs(kNamespace, false);
    // The magic also gates the global pair. Written alone it would make the
    // next boot resolve that pair from missing keys, so store both.
    if (nvs.getUInt(kKeyMagic, 0) != kMagic) {
        nvs.putUInt(kKeyMagic, kMagic);
        nvs.putUChar(kKeyEnter, g_thr.enter);
        nvs.putUChar(kKeyExit, g_thr.exit);
    }
    nvs.putUChar(SeatKey('e', seat).name, enter);
    nvs.putUChar(SeatKey('x', seat).name, exit);
    return nvs.close();
}

uint8_t pilotCount() {
    Lock lock(g_mu);
    return g_pilots;
}

bool pilotCountChosen() {
    Lock lock(g_mu);
    return g_pilots_chosen;
}

bool askPilotsOnBoot() {
    Lock lock(g_mu);
    return g_pilots_ask;
}

bool pilotsPending() {
    Lock lock(g_mu);
    return g_pilots_pending;
}

uint32_t pilotRevision() {
    Lock lock(g_mu);
    return g_pilots_rev;
}

bool setPilotCount(uint8_t n) {
    if (n < 1 || n > kSeats) return false;
    Lock lock(g_mu);
    g_pilots = n;
    g_pilots_chosen = true;
    g_pilots_pending = false;   // answered the boot question, on either UI
    ++g_pilots_rev;
    NvsStore nvs(kNamespace, false);
    nvs.putUChar(kKeyPilots, n);
    nvs.putUChar(kKeyPilotsSet, 1);
    return nvs.close();
}

bool setAskPilotsOnBoot(bool ask) {
    Lock lock(g_mu);
    g_pilots_ask = ask;
    g_pilots_pending = false;   // any pilot-setting write resolves this boot's prompt
    ++g_pilots_rev;
    return save(kKeyPilotsAsk, ask ? 1 : 0);
}

uint8_t countdownSeconds() {
    Lock lock(g_mu);
    return g_countdown;
}

bool setCountdownSeconds(uint8_t seconds) {
    if (!cfg::isCountdown(seconds)) return false;
    Lock lock(g_mu);
    g_countdown = seconds;
    return save(kKeyCountdown, seconds);
}

bool audioEnabled() {
    Lock lock(g_mu);
    return g_audio;
}

bool setAudioEnabled(bool on) {
    Lock lock(g_mu);
    g_audio = on;
    return save(kKeyAudio, on ? 1 : 0);
}

const char* webView() {
    Lock lock(g_mu);
    return g_view_pilots ? "pilots" : "timer";
}

bool setWebView(const char* view) {
    if (!view) return false;
    const bool pilots = std::strcmp(view, "pilots") == 0;
    if (!pilots && std::strcmp(view, "timer") != 0) return false;
    Lock lock(g_mu);
    g_view_pilots = pilots;
    return save(kKeyView, pilots ? 1 : 0);
}

uint8_t brightness() {
    Lock lock(g_mu);
    if (usableBrightness(g_brightness)) return g_brightness;
    // Up to 4.0.0-alpha.6 this was a text file next to the web page, which every
    // filesystem flash erased. Honour one that is still there.
    int value = 0;
    char path[64];
    spiffs_vfs_path("/brightness.txt", path, sizeof(path));
    if (FILE* file = fopen(path, "r")) {
        if (fscanf(file, "%d", &value) != 1) value = 0;
        fclose(file);
    }
    g_brightness = usableBrightness(value) ? (uint8_t)value : 100;
    return g_brightness;
}

bool setBrightness(uint8_t percent) {
    if (!usableBrightness(percent)) return false;
    Lock lock(g_mu);
    g_brightness = percent;
    return save(kKeyBrightness, percent);
}

}  // namespace settings
