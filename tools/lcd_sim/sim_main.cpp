// Host LCD simulator for src/ui/lcd_ui.cpp.
//
// Compiles the real LcdUI and the real LVGL for the host, with small stubs for
// the ESP-IDF pieces (hal, lcd_panel, CST820 touch, spiffs path), renders into
// the same 240x320 direct-mode framebuffer the ESP32-S3-Touch build uses and
// dumps it as a BMP. Touch comes from a small command script, so screens and
// swipes can be driven and inspected without the board.
//
// Build: tools/lcd_sim/build.sh
// Run:   tools/lcd_sim/build/lcdsim tools/lcd_sim/scripts/basic.txt
//        (exit code 1 when any expect/waitfor/golden/diff check failed)
//
// Script commands (one per line, '#' comments, full list in `help`):
//   wait MS                          advance time with the finger up
//   down X Y / move X Y / up         raw touch control
//   tap X Y [HOLD_MS]                press, hold, release
//   swipe X1 Y1 X2 Y2 [STEPS] [MS]   press, glide in STEPS moves MS apart, release
//   shot NAME                        write build/out/NAME.bmp (240x320)
//   probe X Y                        what a tap at X,Y would hit
//   tree / labels / clicks           widget dump / visible label texts / tap targets
//   grid on|off                      coordinate grid overlay on the next shots
//   pilots N / sel N / race on|off / welcome [N] / rssi S V / mhz S V /
//   laps S N [last best] / hist t1..t5 / thr N / bat PCT / cd N /
//   ask on|off / mhz / paint / racetick   fake session state (like the board's)
//   expect page NAME                 assert the visible screen (timer|grid|config|pilot|welcome)
//   expect text SUBSTR / notext STR  assert a visible label text contains / lacks SUBSTR
//   expect px X Y RRGGBB             assert a framebuffer pixel (RGB565 tolerance 8/chan)
//   expect countdown|finish on|off   assert the overlay state
//   waitfor MS page NAME | text SUBSTR | countdown|finish on|off
//                                    pump until true; fails the script on timeout
//   golden NAME [record]             compare the frame's hash with goldens/screens.txt
//                                    (missing golden -> record; LCDSIM_UPDATE_GOLDENS=1
//                                    re-records all); mismatch saves NAME.golden.bmp
//   diff NAME [MAXPX]                compare with build/out/NAME.bmp; writes NAME.diff.bmp
//   spiffs reset                     wipe the sim's persisted prefs (brightness)
//   help                             print the command list

#include "lvgl.h"
#include "lcd_ui.h"
#include "hardware/CST820.h"
#include "platform/hal.h"
#include "hardware/lcd_panel.h"
#include "platform/spiffs_vfs.h"
#include "config/config_globals.h"
#include "config/bands.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <dirent.h>
#include <sys/stat.h>

// ---- the clock: lv_conf.h LV_TICK_CUSTOM asks esp_timer_get_time() ----------
extern "C" {
int64_t sim_now_us = 0;
}

// ---- board globals (main.cpp defines these on the device) --------------------
int8_t g_lcd_i2c_sda = 48;
int8_t g_lcd_i2c_scl = 47;
int8_t g_lcd_backlight = 1;
#if ENABLE_POWER_BUTTON
uint8_t g_power_button_pin = 0;
#endif
#if ENABLE_BATTERY_MONITOR
uint8_t g_battery_adc_pin = 5;
#endif

// ---- scripted touch state ----------------------------------------------------
static bool sim_down = false;
static int sim_x = 0;
static int sim_y = 0;

// ---- fake session (the 10 Hz update loop standalone_mode runs on the board) --
static uint8_t sim_pilots = 3;
static uint8_t sim_seat = 0;
static bool sim_racing = false;
static bool sim_ask = true;          // user_prefs::askPilotsOnBoot()
static uint8_t sim_threshold = 86;
// Per-pilot threshold overrides (0 = the pilot follows the global pair);
// mirrors Session::seatEnterRssi()/seatExitRssi().
static uint8_t sim_thr_own_e[8] = {0};
static uint8_t sim_thr_own_x[8] = {0};
static uint8_t sim_battery_pct = 0;  // 0 = no battery (grey "0%" in the header)
static uint8_t sim_countdown = 5;    // user_prefs::countdownSeconds()
static uint8_t sim_rssi[8] = {132, 96, 64, 0, 0, 0, 0, 0};
static uint16_t sim_laps[8] = {5, 3, 0, 0, 0, 0, 0, 0};
static uint16_t sim_last_ms[8] = {6234, 6080, 0, 0, 0, 0, 0, 0};
static uint16_t sim_best_ms[8] = {6010, 5990, 0, 0, 0, 0, 0, 0};
static uint16_t sim_mhz[8];
static uint16_t sim_lap_hist[5] = {6010, 6120, 6234, 0, 0};
static uint8_t sim_lap_hist_n = 3;
static LcdUI* g_ui = nullptr;

// ---- self-check bookkeeping (expect / waitfor / golden / diff) ---------------
static int g_checks = 0;
static int g_failures = 0;
static bool g_grid_on = false;       // coordinate overlay on shots

static void check_pass() { g_checks++; }
static void check_fail(const char* what) {
    g_checks++;
    g_failures++;
    fprintf(stderr, "sim: FAIL t=%lldms  %s\n", (long long)(sim_now_us / 1000), what);
}

static void sim_reset_channel_table() {
    // Raceband R1, R4 and F2 as the default three pilots (like the bench board).
    memset(sim_mhz, 0, sizeof(sim_mhz));
    sim_mhz[0] = sf::kBandTable[sf::kBandR][0];  // 5658
    sim_mhz[1] = sf::kBandTable[sf::kBandR][3];  // 5769
    sim_mhz[2] = sf::kBandTable[sf::kBandF][1];  // 5760
}

// ---- hal / panel / spiffs stubs ----------------------------------------------
uint32_t hal_millis() { return (uint32_t)(sim_now_us / 1000); }
uint32_t hal_micros() { return (uint32_t)sim_now_us; }
void hal_delay_ms(uint32_t ms) { sim_now_us += (int64_t)ms * 1000; }
void hal_delay_us(uint32_t us) { sim_now_us += us; }
void hal_gpio_output(int) {}
void hal_gpio_input(int) {}
void hal_gpio_input_pullup(int) {}
void hal_gpio_write(int, int) {}
int hal_gpio_read(int) { return 0; }
int hal_adc_read(int) { return 0; }
void hal_pwm_write(int, uint8_t) {}
void hal_dac_write(int, uint8_t) {}
long hal_map(long x, long in_min, long in_max, long out_min, long out_max) {
    if (in_max == in_min) return out_min;
    return (x - in_min) * (out_max - out_min) / (in_max - in_min) + out_min;
}
void log_line(const char* message) { fprintf(stderr, "fw| %s\n", message ? message : ""); }
void log_raw(const char* message) { fprintf(stderr, "fw| %s", message ? message : ""); }
void log_fmt(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "fw| ");
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

bool lcd_panel_begin(const LcdPanelPins*) { return true; }
void lcd_panel_draw(int, int, int, int, const void*) {}
void lcd_panel_fill(uint16_t) {}

void spiffs_vfs_path(const char* web_path, char* out, size_t out_len) {
    snprintf(out, out_len, "/tmp/lcdsim_spiffs%s", web_path);
}

// ---- CST820 stub: returns the scripted point ---------------------------------
CST820::CST820(int8_t sda, int8_t scl, int8_t rst, int8_t in)
    : _sda(sda), _scl(scl), _rst(rst), _int(in) {}
void CST820::begin(void) {}
bool CST820::getTouch(uint16_t* x, uint16_t* y, uint8_t* gesture) {
    if (gesture) *gesture = 0;
    if (!sim_down) return false;
    *x = (uint16_t)sim_x;
    *y = (uint16_t)sim_y;
    return true;
}

// ---- the fake 10 Hz update loop (standalone_mode::process) --------------------
static int64_t g_next_tick_us = 0;
static void sim_tick() {
    if (!g_ui) return;
    uint8_t rssi[8] = {0};
    uint16_t laps[8] = {0}, mhz[8] = {0}, last[8] = {0}, best[8] = {0};
    for (uint8_t i = 0; i < sim_pilots && i < 8; ++i) {
        rssi[i] = sim_rssi[i];
        laps[i] = sim_laps[i];
        mhz[i] = sim_mhz[i];
        last[i] = sim_last_ms[i];
        best[i] = sim_best_ms[i];
    }
    g_ui->setSelectedSeat(sim_seat);
    g_ui->updateSeats(rssi, laps, mhz, last, best, sim_pilots);
    g_ui->updateRSSI(rssi[sim_seat < 8 ? sim_seat : 0]);
    g_ui->updateLapCount(laps[sim_seat < 8 ? sim_seat : 0]);
    g_ui->updateRaceStatus(sim_racing);
    g_ui->updateThreshold(sim_threshold);
    for (uint8_t i = 0; i < sim_pilots && i < 8; ++i) {
        const bool own = sim_thr_own_e[i] != 0;
        g_ui->updateSeatThresholds(i, own ? sim_thr_own_e[i] : sim_threshold,
                                   own ? sim_thr_own_x[i]
                                       : (uint8_t)(sim_threshold > 6 ? sim_threshold - 6 : 0),
                                   own);
    }
    g_ui->updateThresholdGraph(sim_rssi[0]);
    // Battery: only send on change. 0 = no battery -> voltage 0 -> grey "0%".
    static int sim_batt_sent = -1;
    if ((int)sim_battery_pct != sim_batt_sent) {
        sim_batt_sent = (int)sim_battery_pct;
        g_ui->updateBattery(sim_battery_pct ? (3.70f + 0.006f * sim_battery_pct) : 0.0f,
                            sim_battery_pct, false);
    }
    g_ui->updateAskPilots(sim_ask);
    g_ui->updateCountdownSeconds(sim_countdown);
    g_ui->updateLapTimes(sim_lap_hist, sim_seat == 0 ? sim_lap_hist_n : 0);
}

static void pump_ms(int ms) {
    for (int t = 0; t < ms; t += 5) {
        sim_now_us += 5000;
        if (sim_now_us >= g_next_tick_us) {
            g_next_tick_us = sim_now_us + 100000;
            sim_tick();
        }
        // One pass of the UI task (lv_timer_handler + countdown/finish +
        // pending full repaint + blit), the same body the board's uiTask runs.
        if (g_ui) g_ui->uiTick();
        else lv_timer_handler();
    }
}

// ---- framebuffer capture ------------------------------------------------------
static const uint16_t* sim_fb() {
    lv_disp_t* d = lv_disp_get_default();
    if (d && d->driver && d->driver->draw_buf) {
        const uint16_t* fb = (const uint16_t*)d->driver->draw_buf->buf_act;
        if (!fb) fb = (const uint16_t*)d->driver->draw_buf->buf1;
        return fb;
    }
    return nullptr;
}

// One framebuffer pixel as RGB888 (LV_COLOR_16_SWAP=1: bytes are big-endian RGB565).
static void fb_pixel(int x, int y, uint8_t rgb[3]) {
    const uint16_t* fb = sim_fb();
    uint16_t raw = (fb && x >= 0 && x < 240 && y >= 0 && y < 320) ? fb[y * 240 + x] : 0;
    uint16_t v = (uint16_t)((raw >> 8) | (raw << 8));
    unsigned r5 = (v >> 11) & 0x1F, g6 = (v >> 5) & 0x3F, b5 = v & 0x1F;
    rgb[0] = (uint8_t)((r5 << 3) | (r5 >> 2));
    rgb[1] = (uint8_t)((g6 << 2) | (g6 >> 4));
    rgb[2] = (uint8_t)((b5 << 3) | (b5 >> 2));
}

// RGB888 picture, bottom-up rows (the BMP layout): row 0 = screen row 319.
static void capture_rgb(std::vector<uint8_t>& img) {
    const int W = 240, H = 320;
    img.assign((size_t)W * H * 3, 0);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint8_t rgb[3];
            fb_pixel(x, y, rgb);
            uint8_t* p = &img[((size_t)(H - 1 - y) * W + x) * 3];
            p[0] = rgb[2];  // BMP order: B, G, R
            p[1] = rgb[1];
            p[2] = rgb[0];
        }
    }
}

// Coordinate grid for eyeballing tap targets: a line every 20 px, brighter
// every 100 px. Applied at shot time only (expect px still reads the frame).
static void apply_grid_overlay(std::vector<uint8_t>& img) {
    const int W = 240, H = 320;
    auto put = [&](int x, int y, uint8_t r, uint8_t g, uint8_t b) {
        uint8_t* p = &img[((size_t)(H - 1 - y) * W + x) * 3];
        p[0] = b; p[1] = g; p[2] = r;
    };
    for (int x = 0; x < W; x += 20) {
        const bool major = (x % 100) == 0;
        for (int y = 0; y < H; y++) major ? put(x, y, 0, 220, 60) : put(x, y, 90, 90, 120);
    }
    for (int y = 0; y < H; y += 20) {
        const bool major = (y % 100) == 0;
        for (int x = 0; x < W; x++) major ? put(x, y, 0, 220, 60) : put(x, y, 90, 90, 120);
    }
}

static void write_bmp_vec(const char* path, const std::vector<uint8_t>& img) {
    FILE* fp = fopen(path, "wb");
    if (!fp) { fprintf(stderr, "sim: cannot write %s\n", path); return; }
    const uint32_t data_size = (uint32_t)img.size();
    const uint32_t file_size = 54 + data_size;
    uint8_t hdr[54] = {0};
    hdr[0] = 'B'; hdr[1] = 'M';
    memcpy(&hdr[2], &file_size, 4);
    const uint32_t off = 54;
    memcpy(&hdr[10], &off, 4);
    const uint32_t bih = 40;
    memcpy(&hdr[14], &bih, 4);
    const int W = 240, H = 320;
    memcpy(&hdr[18], &W, 4);
    memcpy(&hdr[22], &H, 4);
    const uint16_t planes = 1, bpp = 24;
    memcpy(&hdr[26], &planes, 2);
    memcpy(&hdr[28], &bpp, 2);
    memcpy(&hdr[34], &data_size, 4);
    fwrite(hdr, 1, 54, fp);
    fwrite(img.data(), 1, img.size(), fp);
    fclose(fp);
}

static void write_bmp(const char* path) {
    std::vector<uint8_t> img;
    capture_rgb(img);
    if (g_grid_on) apply_grid_overlay(img);
    write_bmp_vec(path, img);
    printf("shot %s\n", path);
}

static bool bmp_read_rgb(const char* path, std::vector<uint8_t>& img) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    uint8_t hdr[54];
    if (fread(hdr, 1, 54, f) != 54) { fclose(f); return false; }
    img.resize((size_t)240 * 320 * 3);
    const size_t n = fread(img.data(), 1, img.size(), f);
    fclose(f);
    return n == img.size();
}

// ---- golden frames: a hash per named screen state -----------------------------
// tools/lcd_sim/goldens/screens.txt holds "NAME <fnv1a64 of the RGB frame>".
// `golden NAME` records a missing entry, passes when equal, and fails (saving
// NAME.golden.bmp for eyeballing) when the frame changed. LCDSIM_UPDATE_GOLDENS=1
// or `golden NAME record` rewrites the entry after a deliberate UI change.
static const char* kGoldenFile = "tools/lcd_sim/goldens/screens.txt";

static uint64_t fnv1a64(const std::vector<uint8_t>& d) {
    uint64_t h = 1469598103934665603ULL;
    for (uint8_t c : d) { h ^= c; h *= 1099511628211ULL; }
    return h;
}

static bool golden_lookup(const char* name, uint64_t* out) {
    FILE* f = fopen(kGoldenFile, "r");
    if (!f) return false;
    char line[256];
    bool found = false;
    while (fgets(line, sizeof(line), f)) {
        char n[128] = {0};
        unsigned long long h = 0;
        if (sscanf(line, "%127s %llx", n, &h) == 2 && !strcmp(n, name)) {
            *out = (uint64_t)h;
            found = true;
            break;
        }
    }
    fclose(f);
    return found;
}

static void golden_store(const char* name, uint64_t hash) {
    mkdir("tools/lcd_sim/goldens", 0755);
    std::vector<std::pair<std::string, uint64_t>> rows;
    FILE* f = fopen(kGoldenFile, "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            char n[128] = {0};
            unsigned long long h = 0;
            if (sscanf(line, "%127s %llx", n, &h) == 2) rows.push_back({n, (uint64_t)h});
        }
        fclose(f);
    }
    bool found = false;
    for (auto& r : rows) {
        if (r.first == name) { r.second = hash; found = true; }
    }
    if (!found) rows.push_back({name, hash});
    f = fopen(kGoldenFile, "w");
    if (!f) { fprintf(stderr, "sim: cannot write %s\n", kGoldenFile); return; }
    fprintf(f, "# LCD simulator golden frame hashes (fnv1a64 of RGB888, 240x320 frame).\n");
    fprintf(f, "# `golden NAME` checks; `golden NAME record` or LCDSIM_UPDATE_GOLDENS=1 rewrites.\n");
    for (auto& r : rows) fprintf(f, "%s %016llx\n", r.first.c_str(), (unsigned long long)r.second);
    fclose(f);
}

// ---- debugging helpers: hit-test mirror, tree / label / tap-target dumps ------
static bool pt_in(const lv_obj_t* o, lv_point_t p) {
    return p.x >= o->coords.x1 && p.x <= o->coords.x2 && p.y >= o->coords.y1 && p.y <= o->coords.y2;
}
static lv_obj_t* sim_find(lv_obj_t* o, lv_point_t p) {
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return nullptr;
    if (!pt_in(o, p)) return nullptr;
    for (int32_t i = (int32_t)lv_obj_get_child_cnt(o) - 1; i >= 0; --i) {
        lv_obj_t* f = sim_find(lv_obj_get_child(o, i), p);
        if (f) return f;
    }
    if (!lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) return nullptr;
    return o;
}
static void dump_tree(lv_obj_t* o, int depth) {
    printf("%*s%p x=%d..%d y=%d..%d kids=%u%s%s%s\n", depth * 2, "", (void*)o,
           (int)o->coords.x1, (int)o->coords.x2, (int)o->coords.y1, (int)o->coords.y2,
           (unsigned)lv_obj_get_child_cnt(o),
           lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) ? " click" : "",
           lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) ? " hidden" : "",
           lv_obj_has_flag(o, LV_OBJ_FLAG_EVENT_BUBBLE) ? " bubble" : "");
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i) dump_tree(lv_obj_get_child(o, i), depth + 1);
}

// Visible = the object and every ancestor lack LV_OBJ_FLAG_HIDDEN.
static bool sim_visible(lv_obj_t* o) {
    for (lv_obj_t* p = o; p; p = lv_obj_get_parent(p)) {
        if (lv_obj_has_flag(p, LV_OBJ_FLAG_HIDDEN)) return false;
    }
    return true;
}

// Walk the active screen's labels: either print them, or set *found when any
// visible label text contains *needle.
static void walk_labels(lv_obj_t* o, const std::string* needle, bool* found, bool print) {
    if (!sim_visible(o)) return;
    if (lv_obj_check_type(o, &lv_label_class)) {
        const char* t = lv_label_get_text(o);
        if (t && *t) {
            if (print) {
                printf("label x=%d..%d y=%d..%d \"%s\"\n", (int)o->coords.x1, (int)o->coords.x2,
                       (int)o->coords.y1, (int)o->coords.y2, t);
            }
            if (needle && found && strstr(t, needle->c_str())) *found = true;
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i) {
        walk_labels(lv_obj_get_child(o, i), needle, found, print);
    }
}

// Visible CLICKABLE objects with their centre: the tap targets of this screen.
static void walk_clicks(lv_obj_t* o) {
    if (!sim_visible(o)) return;
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) {
        printf("click x=%d..%d y=%d..%d center=%d,%d\n", (int)o->coords.x1, (int)o->coords.x2,
               (int)o->coords.y1, (int)o->coords.y2,
               (int)((o->coords.x1 + o->coords.x2) / 2), (int)((o->coords.y1 + o->coords.y2) / 2));
    }
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i) walk_clicks(lv_obj_get_child(o, i));
}

// Free-text argument: trim spaces and a trailing "  # comment".
static std::string strip_arg(const char* s) {
    while (*s == ' ' || *s == '\t') s++;
    std::string out(s);
    for (size_t i = 1; i < out.size(); ++i) {
        if (out[i] == '#' && (out[i - 1] == ' ' || out[i - 1] == '\t')) { out.resize(i); break; }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\t' || out.back() == '\r' ||
                            out.back() == '\n')) {
        out.pop_back();
    }
    return out;
}

static void print_help(void) {
    printf(
        "lcdsim commands:\n"
        "  wait MS | down X Y | move X Y | up | tap X Y [HOLD] | swipe X1 Y1 X2 Y2 [STEPS] [MS]\n"
        "  shot NAME | probe X Y | tree | labels | clicks | grid on|off | help\n"
        "  pilots N | sel N | race on|off | welcome [N] | rssi SEAT V | mhz SEAT V\n"
        "  laps SEAT N [LAST BEST] | hist T1..T5 | thr N | bat PCT | cd N | ask on|off\n"
        "  paint | racetick | spiffs reset\n"
        "  expect page NAME | expect text SUBSTR | expect notext SUBSTR\n"
        "  expect px X Y RRGGBB | expect countdown on|off | expect finish on|off\n"
        "  waitfor MS page NAME | text SUBSTR | countdown on|off | finish on|off\n"
        "  golden NAME [record] | diff NAME [MAXPX]\n");
}

// ---- script interpreter -------------------------------------------------------
static void do_tap(int x, int y, int hold) {
    sim_down = true; sim_x = x; sim_y = y;
    pump_ms(hold);
    sim_down = false;
    pump_ms(80);
}

static void do_swipe(int x1, int y1, int x2, int y2, int steps, int step_ms) {
    if (steps < 1) steps = 1;
    sim_down = true; sim_x = x1; sim_y = y1;
    pump_ms(30);
    for (int i = 1; i <= steps; ++i) {
        sim_x = x1 + (x2 - x1) * i / steps;
        sim_y = y1 + (y2 - y1) * i / steps;
        pump_ms(step_ms);
    }
    sim_down = false;
    pump_ms(120);
}

// Predicate shared by `expect` and `waitfor`.
static bool check_condition(const char* sub, const std::string& arg, std::string* got) {
    if (!strcmp(sub, "page")) {
        const char* cur = g_ui ? g_ui->screenName() : "none";
        if (got) *got = cur;
        return !strcmp(cur, arg.c_str());
    }
    if (!strcmp(sub, "text")) {
        bool found = false;
        walk_labels(lv_scr_act(), &arg, &found, false);
        return found;
    }
    if (!strcmp(sub, "countdown")) {
        const bool want = arg == "on";
        return g_ui && g_ui->countdownActive() == want;
    }
    if (!strcmp(sub, "finish")) {
        const bool want = arg == "on";
        return g_ui && g_ui->finishActive() == want;
    }
    return false;
}

static void do_expect(const char* rest) {
    char sub[32] = {0};
    if (sscanf(rest, "%31s", sub) != 1) { check_fail("expect: missing condition"); return; }
    // rest is everything after the word "expect": skip to the condition word
    // and take the argument after it.
    const char* subp = strstr(rest, sub);
    const char* after = subp ? subp + strlen(sub) : rest + strlen(rest);
    if (!strcmp(sub, "page") || !strcmp(sub, "text") || !strcmp(sub, "countdown") ||
        !strcmp(sub, "finish")) {
        const std::string arg = strip_arg(after);
        std::string got;
        if (check_condition(sub, arg, &got)) {
            check_pass();
        } else {
            char m[240];
            if (sub[0] == 'p')
                snprintf(m, sizeof m, "expect page %s (on %s)", arg.c_str(), got.c_str());
            else
                snprintf(m, sizeof m, "expect %s \"%s\" not met", sub, arg.c_str());
            check_fail(m);
        }
    } else if (!strcmp(sub, "notext")) {
        const std::string arg = strip_arg(after);
        bool found = false;
        walk_labels(lv_scr_act(), &arg, &found, false);
        if (!found) {
            check_pass();
        } else {
            char m[240];
            snprintf(m, sizeof m, "expect notext \"%s\": visible label contains it", arg.c_str());
            check_fail(m);
        }
    } else if (!strcmp(sub, "px")) {
        int x = -1, y = -1;
        char hex[16] = {0};
        if (sscanf(after, "%d %d %15s", &x, &y, hex) == 3) {
            const char* h = hex[0] == '#' ? hex + 1 : hex;
            const unsigned long want = strtoul(h, nullptr, 16);
            uint8_t rgb[3];
            fb_pixel(x, y, rgb);
            const int wr = (int)((want >> 16) & 0xFF), wg = (int)((want >> 8) & 0xFF),
                      wb = (int)(want & 0xFF);
            const int dr = abs((int)rgb[0] - wr), dg = abs((int)rgb[1] - wg),
                      db = abs((int)rgb[2] - wb);
            if (dr <= 8 && dg <= 8 && db <= 8) {   // RGB565 rounding tolerance
                check_pass();
            } else {
                char m[200];
                snprintf(m, sizeof m, "expect px %d,%d #%06lx: got #%02x%02x%02x", x, y,
                         want & 0xFFFFFFul, rgb[0], rgb[1], rgb[2]);
                check_fail(m);
            }
        } else {
            check_fail("expect px: bad arguments (need X Y RRGGBB)");
        }
    } else {
        char m[64];
        snprintf(m, sizeof m, "expect: unknown condition '%s'", sub);
        check_fail(m);
    }
}

static void do_waitfor(const char* p) {
    int ms = 0;
    char rest[256] = {0};
    if (sscanf(p, "%*s %d %255[^\n]", &ms, rest) != 2) {
        check_fail("waitfor: bad arguments");
        return;
    }
    char sub[32] = {0};
    sscanf(rest, "%31s", sub);
    const std::string arg = strip_arg(rest + strlen(sub));
    bool ok = false;
    int waited = 0;
    for (;;) {
        ok = check_condition(sub, arg, nullptr);
        if (ok || waited >= ms) break;
        pump_ms(50);
        waited += 50;
    }
    if (ok) {
        check_pass();
        printf("waitfor ok: %s %s (t=%lldms)\n", sub, arg.c_str(), (long long)(sim_now_us / 1000));
    } else {
        char m[240];
        snprintf(m, sizeof m, "waitfor %d %s %s timed out", ms, sub, arg.c_str());
        check_fail(m);
    }
}

static void do_golden(const char* p) {
    char name[128] = {0}, mode[16] = {0};
    const int got = sscanf(p, "%*s %127s %15s", name, mode);
    if (got < 1) { check_fail("golden: missing name"); return; }
    pump_ms(60);   // let a pending repaint land, like `shot`
    std::vector<uint8_t> img;
    capture_rgb(img);
    const uint64_t hash = fnv1a64(img);
    const char* env = getenv("LCDSIM_UPDATE_GOLDENS");
    const bool force = env && *env && strcmp(env, "0") != 0;
    uint64_t old = 0;
    const bool have = golden_lookup(name, &old);
    if (!have || force || (got >= 2 && !strcmp(mode, "record"))) {
        golden_store(name, hash);
        printf("golden %s: recorded %016llx%s\n", name, (unsigned long long)hash,
               have ? "" : " (new)");
        check_pass();
    } else if (old == hash) {
        printf("golden %s: ok\n", name);
        check_pass();
    } else {
        char out[256];
        snprintf(out, sizeof out, "tools/lcd_sim/build/out/%s.golden.bmp", name);
        std::vector<uint8_t> with_grid = img;
        if (g_grid_on) apply_grid_overlay(with_grid);
        write_bmp_vec(out, with_grid);
        char m[240];
        snprintf(m, sizeof m, "golden %s: expected %016llx, got %016llx (frame in %s)", name,
                 (unsigned long long)old, (unsigned long long)hash, out);
        check_fail(m);
    }
}

static void do_diff(const char* p) {
    char name[128] = {0};
    int maxpx = 0;
    if (sscanf(p, "%*s %127s %d", name, &maxpx) < 1) { check_fail("diff: missing name"); return; }
    char path[256];
    snprintf(path, sizeof path, "tools/lcd_sim/build/out/%s.bmp", name);
    pump_ms(60);
    std::vector<uint8_t> now;
    capture_rgb(now);
    std::vector<uint8_t> ref;
    if (!bmp_read_rgb(path, ref)) {
        char m[200];
        snprintf(m, sizeof m, "diff %s: cannot read %s (shot it first)", name, path);
        check_fail(m);
        return;
    }
    long diff = 0;
    std::vector<uint8_t> heat(now.size());
    for (size_t i = 0; i + 2 < now.size(); i += 3) {
        const bool d = now[i] != ref[i] || now[i + 1] != ref[i + 1] || now[i + 2] != ref[i + 2];
        if (d) {
            ++diff;
            heat[i] = 255; heat[i + 1] = 0; heat[i + 2] = 0;
        } else {
            heat[i] = (uint8_t)(now[i] / 4);
            heat[i + 1] = (uint8_t)(now[i + 1] / 4);
            heat[i + 2] = (uint8_t)(now[i + 2] / 4);
        }
    }
    printf("diff %s: %ld px differ (max %d)\n", name, diff, maxpx);
    if (diff > 0) {
        char dpath[256];
        snprintf(dpath, sizeof dpath, "tools/lcd_sim/build/out/%s.diff.bmp", name);
        write_bmp_vec(dpath, heat);
    }
    if (diff > maxpx) {
        char m[160];
        snprintf(m, sizeof m, "diff %s: %ld px > %d allowed", name, diff, maxpx);
        check_fail(m);
    } else {
        check_pass();
    }
}

static void do_spiffs_reset(void) {
    // Wipe the sim's persisted prefs (brightness.txt and anything else) so two
    // runs start from the same state.
    int removed = 0;
    DIR* d = opendir("/tmp/lcdsim_spiffs");
    if (d) {
        struct dirent* e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            char path[300];
            snprintf(path, sizeof path, "/tmp/lcdsim_spiffs/%s", e->d_name);
            if (remove(path) == 0) ++removed;
        }
        closedir(d);
    }
    printf("spiffs reset: %d file(s) removed\n", removed);
}

static bool run_script_file(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) { fprintf(stderr, "sim: cannot open script %s\n", path); return false; }
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char* p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\r' || *p == 0) continue;
        char cmd[32] = {0};
        if (sscanf(p, "%31s", cmd) != 1) continue;
        {
            char* nl = strchr(p, '\n'); if (nl) *nl = 0;
            fprintf(stderr, "sim> t=%lldms  %s\n", (long long)(sim_now_us / 1000), p);
        }
        if (!strcmp(cmd, "wait")) {
            int ms = 0; sscanf(p, "%*s %d", &ms);
            pump_ms(ms);
        } else if (!strcmp(cmd, "down")) {
            sscanf(p, "%*s %d %d", &sim_x, &sim_y);
            sim_down = true; pump_ms(30);
        } else if (!strcmp(cmd, "move")) {
            sscanf(p, "%*s %d %d", &sim_x, &sim_y);
            pump_ms(30);
        } else if (!strcmp(cmd, "up")) {
            sim_down = false; pump_ms(80);
        } else if (!strcmp(cmd, "tap")) {
            int x = 0, y = 0, hold = 60;
            sscanf(p, "%*s %d %d %d", &x, &y, &hold);
            do_tap(x, y, hold);
        } else if (!strcmp(cmd, "swipe")) {
            int x1, y1, x2, y2, steps = 6, ms = 30;
            if (sscanf(p, "%*s %d %d %d %d %d %d", &x1, &y1, &x2, &y2, &steps, &ms) >= 4)
                do_swipe(x1, y1, x2, y2, steps, ms);
        } else if (!strcmp(cmd, "probe")) {
            int x = 0, y = 0;
            sscanf(p, "%*s %d %d", &x, &y);
            lv_point_t pt = {(lv_coord_t)x, (lv_coord_t)y};
            lv_obj_t* hit = sim_find(lv_scr_act(), pt);
            if (hit) {
                printf("probe (%d,%d) -> %p x=%d..%d y=%d..%d kids=%u%s\n", x, y, (void*)hit,
                       (int)hit->coords.x1, (int)hit->coords.x2, (int)hit->coords.y1, (int)hit->coords.y2,
                       (unsigned)lv_obj_get_child_cnt(hit),
                       lv_obj_has_flag(hit, LV_OBJ_FLAG_CLICKABLE) ? " click" : "");
            } else {
                printf("probe (%d,%d) -> nothing\n", x, y);
            }
        } else if (!strcmp(cmd, "tree")) {
            dump_tree(lv_scr_act(), 0);
        } else if (!strcmp(cmd, "labels")) {
            walk_labels(lv_scr_act(), nullptr, nullptr, true);
        } else if (!strcmp(cmd, "clicks")) {
            walk_clicks(lv_scr_act());
        } else if (!strcmp(cmd, "grid")) {
            char v[8] = {0}; sscanf(p, "%*s %7s", v);
            g_grid_on = !strcmp(v, "on");
            printf("grid %s\n", g_grid_on ? "on" : "off");
        } else if (!strcmp(cmd, "expect")) {
            do_expect(p + strlen("expect"));
        } else if (!strcmp(cmd, "waitfor")) {
            do_waitfor(p);
        } else if (!strcmp(cmd, "golden")) {
            do_golden(p);
        } else if (!strcmp(cmd, "diff")) {
            do_diff(p);
        } else if (!strcmp(cmd, "help")) {
            print_help();
        } else if (!strcmp(cmd, "spiffs")) {
            char v[16] = {0}; sscanf(p, "%*s %15s", v);
            if (!strcmp(v, "reset")) do_spiffs_reset();
            else fprintf(stderr, "sim: unknown spiffs subcommand '%s'\n", v);
        } else if (!strcmp(cmd, "paint")) {
            // Fill the framebuffer behind LVGL's back with white: does the next
            // screen change repaint every pixel of it?
            uint16_t* fb = (uint16_t*)sim_fb();
            if (fb) for (int i = 0; i < 240 * 320; ++i) fb[i] = 0xFFFF;
            printf("paint ok\n");
        } else if (!strcmp(cmd, "racetick")) {
            // Mimic standalone_mode::process() loading the grid from the other
            // task while uiTask is mid-render: LVGL's _lv_inv_area() drops the
            // invalidation ("detected modifying dirty areas in render").
            lv_disp_t* d = lv_disp_get_default();
            if (d) d->rendering_in_progress = 1;
            if (g_ui) g_ui->showSeatsScreen();
            if (d) d->rendering_in_progress = 0;
            printf("racetick: grid loaded with invalidations dropped\n");
        } else if (!strcmp(cmd, "shot")) {
            char name[128] = "shot";
            sscanf(p, "%*s %127s", name);
            char out[256];
            snprintf(out, sizeof(out), "tools/lcd_sim/build/out/%s.bmp", name);
            pump_ms(60);
            write_bmp(out);
        } else if (!strcmp(cmd, "pilots")) {
            int n = sim_pilots; sscanf(p, "%*s %d", &n);
            if (n >= 1 && n <= 8) sim_pilots = (uint8_t)n;
            pump_ms(200);
        } else if (!strcmp(cmd, "sel")) {
            int n = sim_seat; sscanf(p, "%*s %d", &n);
            if (n >= 0 && n < 8) sim_seat = (uint8_t)n;
            pump_ms(200);
        } else if (!strcmp(cmd, "race")) {
            char v[16] = {0}; sscanf(p, "%*s %15s", v);
            sim_racing = !strcmp(v, "on");
            pump_ms(100);
        } else if (!strcmp(cmd, "rssi")) {
            // rssi <seat> <value>: move one pilot's level (config graph test).
            int n = -1, v = -1;
            if (sscanf(p, "%*s %d %d", &n, &v) == 2 && n >= 0 && n < 8 && v >= 0 && v <= 255) {
                sim_rssi[n] = (uint8_t)v;
            }
            pump_ms(100);
        } else if (!strcmp(cmd, "mhz")) {
            // mhz <seat> <frequency>: one pilot's channel (README screenshots).
            int n = -1, v = -1;
            if (sscanf(p, "%*s %d %d", &n, &v) == 2 && n >= 0 && n < 8 && v >= 5000 && v <= 6000) {
                sim_mhz[n] = (uint16_t)v;
            }
            pump_ms(100);
        } else if (!strcmp(cmd, "laps")) {
            // laps <seat> <laps> [last_ms best_ms]
            int n = -1, l = -1, last = -1, best = -1;
            const int got = sscanf(p, "%*s %d %d %d %d", &n, &l, &last, &best);
            if (got >= 2 && n >= 0 && n < 8 && l >= 0 && l <= 65535) {
                sim_laps[n] = (uint16_t)l;
                if (got >= 3 && last >= 0) sim_last_ms[n] = (uint16_t)last;
                if (got >= 4 && best >= 0) sim_best_ms[n] = (uint16_t)best;
            }
            pump_ms(100);
        } else if (!strcmp(cmd, "hist")) {
            // hist t1 .. t5: the selected pilot's lap-time list (ms).
            int vals[5] = {0, 0, 0, 0, 0};
            const int got = sscanf(p, "%*s %d %d %d %d %d", &vals[0], &vals[1], &vals[2], &vals[3], &vals[4]);
            if (got >= 1) {
                sim_lap_hist_n = 0;
                for (int i = 0; i < got && i < 5; ++i) {
                    if (vals[i] < 0 || vals[i] > 65535) break;
                    sim_lap_hist[i] = (uint16_t)vals[i];
                    ++sim_lap_hist_n;
                }
            }
            pump_ms(100);
        } else if (!strcmp(cmd, "thr")) {
            // thr <enter>: the sim's global threshold (exit = enter - 6).
            int v = -1;
            if (sscanf(p, "%*s %d", &v) == 1 && v >= 1 && v <= 255) sim_threshold = (uint8_t)v;
            pump_ms(100);
        } else if (!strcmp(cmd, "bat")) {
            // bat <percent>: feed a battery reading (0 = none, grey "0%").
            int v = -1;
            if (sscanf(p, "%*s %d", &v) == 1 && v >= 0 && v <= 100) sim_battery_pct = (uint8_t)v;
            pump_ms(100);
        } else if (!strcmp(cmd, "cd")) {
            // cd <5|10|15>: the sim's countdown pref behind the UI's back
            // (like the web select does on the board).
            int v = -1;
            if (sscanf(p, "%*s %d", &v) == 1 && (v == 5 || v == 10 || v == 15)) {
                sim_countdown = (uint8_t)v;
            }
            pump_ms(200);
        } else if (!strcmp(cmd, "ask")) {
            // Flip the pref behind the UI's back, like the web checkbox does.
            char v[16] = {0}; sscanf(p, "%*s %15s", v);
            sim_ask = !strcmp(v, "on");
            pump_ms(250);
        } else if (!strcmp(cmd, "welcome")) {
            int n = sim_pilots;
            sscanf(p, "%*s %d", &n);
            if (g_ui) g_ui->showPilotWelcome((uint8_t)n);
            pump_ms(100);
        } else {
            fprintf(stderr, "sim: unknown command '%s'\n", cmd);
            check_fail(cmd);
        }
    }
    fclose(f);
    return true;
}

int main(int argc, char** argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    sim_reset_channel_table();

    mkdir("tools/lcd_sim/build", 0755);
    mkdir("tools/lcd_sim/build/out", 0755);

    LcdUI ui;
    g_ui = &ui;
    if (!ui.begin()) {
        fprintf(stderr, "sim: LcdUI::begin() failed\n");
        return 1;
    }
    ui.setStartCallback([]() { sim_racing = true; });
    ui.setStopCallback([]() { sim_racing = false; });
    ui.setClearCallback([]() { sim_laps[sim_seat & 7] = 0; sim_last_ms[sim_seat & 7] = 0; });
    ui.setThresholdCallback([](uint8_t t) { sim_threshold = t; });
    ui.setSeatSelectCallback([](uint8_t seat) { sim_seat = seat & 7; });
    ui.setSeatApplyCallback([](uint8_t seat, uint16_t mhz) { if (seat < 8) sim_mhz[seat] = mhz; });
    ui.setSeatBumpCallback([](uint8_t, int) {});
    ui.setSeatThresholdCallback([](uint8_t seat, uint8_t enter, uint8_t exit) {
        if (seat < 8) {
            sim_thr_own_e[seat] = enter;   // (seat, 0, 0) clears the override
            sim_thr_own_x[seat] = exit;
        }
        fprintf(stderr, "sim: seat %u threshold -> %s enter=%u exit=%u\n", seat + 1,
                enter ? "own" : "global", enter, exit);
    });
    ui.setPilotCountCallback([](uint8_t n, bool) { if (n >= 1 && n <= 8) sim_pilots = n; });
    ui.setAskPilotsCallback([](bool a) {
        sim_ask = a;
        fprintf(stderr, "sim: ask at boot -> %s\n", a ? "ON" : "OFF");
    });
    ui.setCountdownCallback([](uint8_t s) {
        sim_countdown = s;
        fprintf(stderr, "sim: countdown -> %u s\n", (unsigned)s);
    });

    pump_ms(300);   // let the first updateSeats() pass pick the boot screen

    if (argc > 1) {
        for (int i = 1; i < argc; ++i) {
            if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { print_help(); return 0; }
            if (!run_script_file(argv[i])) return 1;
        }
    } else {
        fprintf(stderr, "usage: lcdsim script.txt [more.txt...]   (--help for the command list)\n");
        print_help();
        return 2;
    }
    if (g_checks) {
        printf("sim: %d check(s), %d failed\n", g_checks, g_failures);
    }
    return g_failures ? 1 : 0;
}
