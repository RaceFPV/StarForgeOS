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
//
// Script commands (one per line, '#' comments):
//   wait MS                          advance time with the finger up
//   down X Y / move X Y / up         raw touch control
//   tap X Y [HOLD_MS]                press, hold, release
//   swipe X1 Y1 X2 Y2 [STEPS] [MS]   press, glide in STEPS moves MS apart, release
//   shot NAME                        write build/out/NAME.bmp (240x320)
//   pilots N                         fake session: pilot count (1..8)
//   sel N                            fake session: selected pilot (0-based)
//   race on|off                      fake session: race armed
//   welcome                          show the "How many pilots?" screen
//   welcome n                        show it with pilot count n highlighted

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
#include <vector>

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

// ---- framebuffer capture -> BMP ----------------------------------------------
static void write_bmp(const char* path) {
    const int W = 240, H = 320;
    lv_disp_t* d = lv_disp_get_default();
    const uint16_t* fb = nullptr;
    if (d && d->driver && d->driver->draw_buf) {
        fb = (const uint16_t*)d->driver->draw_buf->buf_act;
        if (!fb) fb = (const uint16_t*)d->driver->draw_buf->buf1;
    }
    std::vector<uint8_t> img((size_t)W * H * 3, 0);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint16_t raw = fb ? fb[y * W + x] : 0;
            // LV_COLOR_16_SWAP=1: bytes are stored big-endian RGB565.
            uint16_t v = (uint16_t)((raw >> 8) | (raw << 8));
            unsigned r5 = (v >> 11) & 0x1F, g6 = (v >> 5) & 0x3F, b5 = v & 0x1F;
            uint8_t* p = &img[((size_t)(H - 1 - y) * W + x) * 3];
            p[0] = (uint8_t)((b5 << 3) | (b5 >> 2));
            p[1] = (uint8_t)((g6 << 2) | (g6 >> 4));
            p[2] = (uint8_t)((r5 << 3) | (r5 >> 2));
        }
    }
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
    memcpy(&hdr[18], &W, 4);
    memcpy(&hdr[22], &H, 4);
    const uint16_t planes = 1, bpp = 24;
    memcpy(&hdr[26], &planes, 2);
    memcpy(&hdr[28], &bpp, 2);
    memcpy(&hdr[34], &data_size, 4);
    fwrite(hdr, 1, 54, fp);
    fwrite(img.data(), 1, img.size(), fp);
    fclose(fp);
    printf("shot %s\n", path);
}

// ---- debugging helpers: hit-test mirror + object tree dump ---------------------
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
        } else if (!strcmp(cmd, "paint")) {
            // Fill the framebuffer behind LVGL's back with white: does the next
            // screen change repaint every pixel of it?
            lv_disp_t* d = lv_disp_get_default();
            if (d && d->driver && d->driver->draw_buf) {
                uint16_t* fb = (uint16_t*)d->driver->draw_buf->buf_act;
                if (!fb) fb = (uint16_t*)d->driver->draw_buf->buf1;
                if (fb) for (int i = 0; i < 240 * 320; ++i) fb[i] = 0xFFFF;
                printf("paint ok\n");
            }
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
            // bat <percent>: feed a battery reading (0 = none, shows "---").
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
            if (!run_script_file(argv[i])) return 1;
        }
    } else {
        fprintf(stderr, "usage: lcdsim script.txt [more.txt...]\n");
        return 2;
    }
    return 0;
}
