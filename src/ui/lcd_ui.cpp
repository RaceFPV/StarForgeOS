#include "lcd_ui.h"
#include "config/bands.h"
#include "config/settings_rules.h"
#include <cstdio>
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if ENABLE_LCD_UI

#include "../config/config_globals.h"
#include "../hardware/CST820.h"
#include "../hardware/lcd_panel.h"
#include "platform/spiffs_vfs.h"
#if ENABLE_AUDIO
#include "../hardware/audio_output.h"
#endif

// Static member initialization
LcdUI* LcdUI::_instance = nullptr;
lv_disp_draw_buf_t LcdUI::draw_buf;
lv_disp_drv_t LcdUI::disp_drv;
lv_indev_drv_t LcdUI::indev_drv;

#if defined(BOARD_ESP32_S3_TOUCH)
    // ESP32-S3: Dynamically allocated buffer (initialized in begin())
    lv_color_t* LcdUI::buf = nullptr;
#else
    // Other boards: Static buffer (60 lines for smooth scrolling)
    lv_color_t LcdUI::buf[240 * 60];
#endif

LcdUI::LcdUI() : touch(nullptr),
                 rssi_label(nullptr), rssi_chart(nullptr), rssi_series(nullptr),
                 lap_count_label(nullptr), status_label(nullptr),
                 start_btn(nullptr), stop_btn(nullptr), clear_btn(nullptr),
                 threshold_label(nullptr),
                 brightness_slider(nullptr), brightness_label(nullptr),
                 lap_times_box(nullptr), lap_times_labels{nullptr, nullptr, nullptr, nullptr, nullptr},
                 countdown_overlay(nullptr), countdown_label(nullptr),
                 _countdownActive(false), _countdownValue(5), _countdownStartTime(0), _lastBeepValue(-1),
                 finish_overlay(nullptr), finish_label(nullptr),
                 _finishActive(false), _finishStartTime(0),
                 _startCallback(nullptr), _stopCallback(nullptr), _clearCallback(nullptr),
                 _thresholdCallback(nullptr), _threshold_value(ENTER_RSSI),
                 _lastGraphUpdate(0), _lastScrollTime(0), _lastTouchTime(0), _screenDimmed(false), _userBrightness(100) {
    _instance = this;
}

LcdUI::~LcdUI() {
    if (touch) delete touch;
    _instance = nullptr;
}

bool LcdUI::begin() {
    log_line("\n====================================");
    log_line("LCD UI: Initializing");
    log_line("====================================\n");
    
    // Initialize backlight
    hal_gpio_output(g_lcd_backlight);
    hal_gpio_write(g_lcd_backlight, 0);  // Turn off first
    log_line("LCD: Backlight OFF (initializing)");
    
    // Initialize display (board-specific)
    log_line("LCD: Initializing display...");
    
    // Panel pins come from the board's LCD block in config.h.
    LcdPanelPins pins = {LCD_PANEL_MOSI, LCD_PANEL_MISO, LCD_PANEL_SCLK, LCD_PANEL_CS,
                         LCD_PANEL_DC, LCD_PANEL_RST, LCD_PANEL_HZ, LCD_PANEL_INVERT != 0};
    log_fmt("LCD: ST7789 SPI %u Hz%s\n", (unsigned)LCD_PANEL_HZ,
            LCD_PANEL_INVERT ? " inverted" : "");
    if (!lcd_panel_begin(&pins)) {
        log_line("ERROR: display init failed");
        return false;
    }
    
    // Turn on backlight AFTER display init (use PWM for brightness control)
    hal_gpio_output(g_lcd_backlight);
    
    // Load user brightness preference from SPIFFS
    loadBrightnessFromSPIFFS();
    
    // Convert percentage (10-100%) to PWM value (25-255)
    uint8_t pwm_value = hal_map(_userBrightness, 10, 100, 25, 255);
    hal_pwm_write(g_lcd_backlight, pwm_value);
    log_fmt("LCD: Backlight ON (%d%% brightness)\n", _userBrightness);
    _lastTouchTime = hal_millis();  // Initialize touch timer
    _screenDimmed = false;
    
    // Initialize LVGL
    log_line("LCD: Initializing LVGL...");
    lv_init();
    
#if defined(BOARD_ESP32_S3_TOUCH)
    // ESP32-S3: Allocate full screen buffer (240x320 = 76,800 pixels = 153,600 bytes)
    // Match Waveshare demo allocation strategy
    uint32_t bufSize = 240 * 320;
    uint32_t bufBytes = bufSize * sizeof(lv_color_t);  // 153,600 bytes
    
    // Try PSRAM first (preferred for ESP32-S3 with PSRAM)
    buf = (lv_color_t*)heap_caps_malloc(bufBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        // Fallback to internal RAM
        buf = (lv_color_t*)heap_caps_malloc(bufBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if (!buf) {
        // Last resort: try default heap
        buf = (lv_color_t*)heap_caps_malloc(bufBytes, MALLOC_CAP_8BIT);
    }
    
    if (!buf) {
        log_fmt("ERROR: Failed to allocate LVGL display buffer (%d KB)!\n", bufBytes / 1024);
        return false;
    }
    
    // Initialize LVGL display buffer (full screen for smooth performance)
    lv_disp_draw_buf_init(&draw_buf, buf, NULL, bufSize);
#else
    // Other boards: Use buffer (60 lines for smooth scrolling)
    lv_disp_draw_buf_init(&draw_buf, buf, NULL, 240 * 60);
#endif
    
    // Initialize display driver
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res = 240;
    disp_drv.ver_res = 320;
    disp_drv.flush_cb = my_disp_flush;
    disp_drv.draw_buf = &draw_buf;
#if defined(BOARD_ESP32_S3_TOUCH)
    // Enable direct mode for full-screen buffer (LVGL renders directly, we copy once)
    disp_drv.direct_mode = true;
#endif
    lv_disp_drv_register(&disp_drv);
    
    log_line("LCD: LVGL display registered");
    
    // Initialize touch
    log_line("LCD: Initializing CST820 touch...");
    touch = new CST820(g_lcd_i2c_sda, g_lcd_i2c_scl, LCD_TOUCH_RST, LCD_TOUCH_INT);
    touch->begin();
    
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = my_touchpad_read;
    lv_indev_drv_register(&indev_drv);
    
    log_line("LCD: Touch initialized");
    
    // Create UI
    log_line("LCD: Creating UI...");
    createUI();
    
#if defined(BOARD_ESP32_S3_TOUCH)
    // Force initial screen refresh for ESP32-S3-Touch
    // This ensures LVGL renders the UI immediately
    lv_obj_invalidate(lv_scr_act());
#endif
    
    log_line("\n====================================");
    log_line("LCD UI: Setup complete!");
    log_line("====================================\n");
    
    return true;
}

// Header strip at the very top of every screen: "StarForgeOS" on the left, the
// firmware version right-aligned, and the battery percentage alone ("NN%", no
// icon) in the far right corner - grey "0%" until a reading arrives or when no
// battery is attached. A black bar behind it plus LV_OBJ_FLAG_FLOATING keeps
// the strip pinned when a scrollable page (timer, config) scrolls under it -
// the strip is built LAST on each screen, before attachPageSwipe(), so it is
// topmost in z-order and still bubbles presses to the page swipe tracker.
// Label-only widgets: taps and swipes reach the screen underneath. The battery
// labels are recorded so updateBattery() can paint every screen's copy.
void LcdUI::addHeader(lv_obj_t* scr) {
    if (!scr) return;

    lv_obj_t* bar = lv_obj_create(scr);
    lv_obj_set_size(bar, 240, 17);
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_radius(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_set_style_shadow_width(bar, 0, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_FLOATING);

    lv_obj_t* brand = lv_label_create(scr);
    lv_label_set_text(brand, "StarForgeOS");
    lv_obj_set_style_text_font(brand, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(brand, lv_color_hex(0x6b7280), 0);
    lv_obj_align(brand, LV_ALIGN_TOP_LEFT, 4, 1);
    lv_obj_add_flag(brand, LV_OBJ_FLAG_FLOATING);

    lv_obj_t* ver = lv_label_create(scr);
    lv_label_set_text(ver, SF_FW_VERSION);
    lv_obj_set_style_text_font(ver, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(ver, lv_color_hex(0x6b7280), 0);
    lv_obj_align(ver, LV_ALIGN_TOP_RIGHT, -50, 1);   // just left of "NN%" (40 + gap 6)
    lv_obj_add_flag(ver, LV_OBJ_FLAG_FLOATING);

    // Battery percentage only, in the far right corner: "NN%" (grey "0%" with
    // no reading / no battery). Shown on every board, monitor or not.
    if (hdr_batt_count_ < kHeaderMax) {
        lv_obj_t* lab = lv_label_create(scr);
        lv_label_set_text(lab, "0%");
        lv_obj_set_style_text_font(lab, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_color(lab, lv_color_hex(0x888888), 0);
        lv_obj_set_style_bg_opa(lab, LV_OPA_TRANSP, 0);
        lv_obj_set_width(lab, 40);   // fixed: the version label never moves
        lv_obj_set_style_text_align(lab, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(lab, LV_ALIGN_TOP_RIGHT, -4, 1);
        lv_obj_add_flag(lab, LV_OBJ_FLAG_FLOATING);
        hdr_batt_label_[hdr_batt_count_] = lab;
        hdr_batt_count_++;
    }
}

void LcdUI::createUI() {
    // Create a scrollable screen with dark background
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_scr_load(scr);
    main_screen_ = scr;
    _page = PAGE_TIMER;   // the timer is the default page
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_set_scroll_dir(scr, LV_DIR_VER);  // Enable vertical scrolling
    lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_size(scr, 240, 320);  // Physical screen size
    lv_obj_set_content_height(scr, 440);  // timer + the lap-times box below CLEAR
    
    // Disable elastic/bounce effect at top and bottom of scroll
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLL_ELASTIC);

    // === RSSI DISPLAY (Big box at top) ===
    lv_obj_t *rssi_box = lv_obj_create(scr);
    lv_obj_set_size(rssi_box, 220, 80);
    lv_obj_set_pos(rssi_box, 10, 20);
    lv_obj_set_style_bg_color(rssi_box, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_border_color(rssi_box, lv_color_hex(0x00ff00), 0);
    lv_obj_set_style_border_width(rssi_box, 2, 0);
    lv_obj_set_style_pad_all(rssi_box, 0, 0);
    lv_obj_clear_flag(rssi_box, LV_OBJ_FLAG_SCROLLABLE);
    
    lv_obj_t *rssi_title = lv_label_create(rssi_box);
    lv_label_set_text(rssi_title, "RSSI");
    lv_obj_set_style_text_color(rssi_title, lv_color_hex(0x888888), 0);
    lv_obj_set_style_text_font(rssi_title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_bg_opa(rssi_title, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(rssi_title, 0, 0);
    lv_obj_set_pos(rssi_title, 10, 8);
    
    rssi_label = lv_label_create(rssi_box);
    lv_label_set_text(rssi_label, "0");
    lv_obj_set_style_text_font(rssi_label, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(rssi_label, lv_color_hex(0x00ff00), 0);
    lv_obj_set_style_bg_opa(rssi_label, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(rssi_label, 0, 0);
    lv_obj_set_pos(rssi_label, 10, 30);  // Left side
    
    // RSSI Graph (right side)
    rssi_chart = lv_chart_create(rssi_box);
    lv_obj_set_size(rssi_chart, 140, 50);
    lv_obj_set_pos(rssi_chart, 75, 15);
    lv_chart_set_type(rssi_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_range(rssi_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 255);
    lv_chart_set_point_count(rssi_chart, 30);  // 30 points of history
    lv_chart_set_div_line_count(rssi_chart, 0, 0);  // No grid lines
    lv_obj_set_style_size(rssi_chart, 0, LV_PART_INDICATOR);  // No points
    lv_obj_set_style_bg_color(rssi_chart, lv_color_hex(0x0a0a0a), 0);
    lv_obj_set_style_border_width(rssi_chart, 1, 0);
    lv_obj_set_style_border_color(rssi_chart, lv_color_hex(0x333333), 0);
    lv_obj_set_style_pad_all(rssi_chart, 2, 0);
    
    // Add RSSI data series
    rssi_series = lv_chart_add_series(rssi_chart, lv_color_hex(0x00ff00), LV_CHART_AXIS_PRIMARY_Y);
    lv_obj_set_style_line_width(rssi_chart, 2, LV_PART_ITEMS);
    
    // Initialize with zeros
    for (int i = 0; i < 30; i++) {
        rssi_series->y_points[i] = 0;
    }
    lv_chart_refresh(rssi_chart);
    
    // (battery moved into the per-screen header: see addHeader)

    // === LAP COUNT (Below RSSI) ===
    lv_obj_t *lap_box = lv_obj_create(scr);
    lv_obj_set_size(lap_box, 220, 70);
    lv_obj_set_pos(lap_box, 10, 110);
    lv_obj_set_style_bg_color(lap_box, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_border_width(lap_box, 1, 0);
    lv_obj_set_style_border_color(lap_box, lv_color_hex(0x333333), 0);
    lv_obj_set_style_pad_all(lap_box, 0, 0);
    lv_obj_clear_flag(lap_box, LV_OBJ_FLAG_SCROLLABLE);
    
    lv_obj_t *lap_title = lv_label_create(lap_box);
    lv_label_set_text(lap_title, "Laps");
    lv_obj_set_style_text_color(lap_title, lv_color_hex(0x888888), 0);
    lv_obj_set_style_text_font(lap_title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_bg_opa(lap_title, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(lap_title, 0, 0);
    lv_obj_set_pos(lap_title, 10, 8);
    
    lap_count_label = lv_label_create(lap_box);
    lv_label_set_text(lap_count_label, "0");
    lv_obj_set_style_text_font(lap_count_label, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(lap_count_label, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_bg_opa(lap_count_label, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(lap_count_label, 0, 0);
    lv_obj_set_pos(lap_count_label, 100, 30);
    
    // Status label (right side of lap box)
    status_label = lv_label_create(lap_box);
    lv_label_set_text(status_label, "READY");
    lv_obj_set_style_text_font(status_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(status_label, lv_color_hex(0x00ff00), 0);
    lv_obj_set_style_bg_opa(status_label, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(status_label, 0, 0);
    lv_obj_set_pos(status_label, 150, 8);
    
    // === BUTTONS (3 buttons stacked) ===
    // Start button
    start_btn = lv_btn_create(scr);
    lv_obj_set_size(start_btn, 220, 40);
    lv_obj_set_pos(start_btn, 10, 192);
    lv_obj_set_style_bg_color(start_btn, lv_color_hex(0x00aa00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(start_btn, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);  // Make background opaque
    lv_obj_set_style_pad_all(start_btn, 0, 0);
    lv_obj_add_event_cb(start_btn, start_btn_event, LV_EVENT_CLICKED, this);
    
    lv_obj_t *start_label = lv_label_create(start_btn);
    lv_label_set_text(start_label, "START");
    lv_obj_set_style_text_font(start_label, &lv_font_montserrat_16, 0);
    lv_obj_set_style_bg_opa(start_label, LV_OPA_TRANSP, 0);
    lv_obj_center(start_label);
    
    // Stop button
    stop_btn = lv_btn_create(scr);
    lv_obj_set_size(stop_btn, 220, 40);
    lv_obj_set_pos(stop_btn, 10, 239);
    lv_obj_set_style_bg_color(stop_btn, lv_color_hex(0xaa0000), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(stop_btn, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);  // Make background opaque
    lv_obj_set_style_pad_all(stop_btn, 0, 0);
    lv_obj_add_event_cb(stop_btn, stop_btn_event, LV_EVENT_CLICKED, this);
    
    lv_obj_t *stop_label = lv_label_create(stop_btn);
    lv_label_set_text(stop_label, "STOP");
    lv_obj_set_style_text_font(stop_label, &lv_font_montserrat_16, 0);
    lv_obj_set_style_bg_opa(stop_label, LV_OPA_TRANSP, 0);
    lv_obj_center(stop_label);
    
    // Clear button
    clear_btn = lv_btn_create(scr);
    lv_obj_set_size(clear_btn, 220, 40);
    lv_obj_set_pos(clear_btn, 10, 286);
    lv_obj_set_style_bg_color(clear_btn, lv_color_hex(0x555555), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(clear_btn, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);  // Make background opaque
    lv_obj_set_style_pad_all(clear_btn, 0, 0);
    lv_obj_add_event_cb(clear_btn, clear_btn_event, LV_EVENT_CLICKED, this);
    
    lv_obj_t *clear_label = lv_label_create(clear_btn);
    lv_label_set_text(clear_label, "CLEAR");
    lv_obj_set_style_text_font(clear_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_bg_opa(clear_label, LV_OPA_TRANSP, 0);
    lv_obj_center(clear_label);
    
    // Lap times display: below CLEAR, one short scroll down from the timer.
    lap_times_box = lv_obj_create(scr);
    lv_obj_set_size(lap_times_box, 220, 95);  // Height for 5 lap time entries
    lv_obj_set_pos(lap_times_box, 10, 334);
    lv_obj_set_style_bg_color(lap_times_box, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_border_width(lap_times_box, 1, 0);
    lv_obj_set_style_border_color(lap_times_box, lv_color_hex(0x333333), 0);
    lv_obj_set_style_pad_all(lap_times_box, 5, 0);
    lv_obj_clear_flag(lap_times_box, LV_OBJ_FLAG_SCROLLABLE);
    
    lv_obj_t* lap_times_title = lv_label_create(lap_times_box);
    lv_label_set_text(lap_times_title, "Lap Times");
    lv_obj_set_style_text_color(lap_times_title, lv_color_hex(0x888888), 0);
    lv_obj_set_style_text_font(lap_times_title, &lv_font_montserrat_12, 0);
    lv_obj_set_pos(lap_times_title, 5, 2);
    
    // Create 5 labels for lap times (each 16px high with 1px spacing)
    for (int i = 0; i < 5; i++) {
        lap_times_labels[i] = lv_label_create(lap_times_box);
        lv_label_set_text(lap_times_labels[i], "");
        lv_obj_set_style_text_font(lap_times_labels[i], &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_color(lap_times_labels[i], lv_color_hex(0xcccccc), 0);
        lv_obj_set_style_text_align(lap_times_labels[i], LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_style_bg_opa(lap_times_labels[i], LV_OPA_TRANSP, 0);
        lv_obj_set_style_pad_all(lap_times_labels[i], 0, 0);
        lv_obj_set_pos(lap_times_labels[i], 5, 18 + (i * 14));  // Start at 18px, 14px spacing
    }
    
    // "P<n>" badge next to the RSSI title, shown when more than one pilot is
    // tracked. Created before the header so the pinned strip covers it when
    // the page scrolls up under the strip.
    lbl_edit_ = lv_label_create(scr);
    lv_obj_set_style_text_font(lbl_edit_, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(lbl_edit_, lv_color_hex(0x3fa9f5), 0);
    lv_obj_align(lbl_edit_, LV_ALIGN_TOP_LEFT, 58, 27);
    lv_obj_add_flag(lbl_edit_, LV_OBJ_FLAG_HIDDEN);

    // Header last (it sits above everything and stays put when the page scrolls).
    addHeader(scr);

    // timer -> grid -> config swipes (the settings live on the config page).
    attachPageSwipe(scr);

    log_line("LCD: UI created successfully");
}

// Global configuration page: threshold, brightness, Pilots count and the
// "Ask at boot" toggle. Band and channel are per-pilot now and live on the
// pilot screen (tap a tile on the grid), so they are not repeated here; the
// page still scrolls a little (384 px of boxes on a 320 px panel).
void LcdUI::createConfigScreen() {
    if (config_screen_) return;
    config_screen_ = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(config_screen_, lv_color_hex(0x000000), 0);
    lv_obj_set_style_pad_all(config_screen_, 0, 0);
    lv_obj_set_size(config_screen_, 240, 320);
    lv_obj_set_scroll_dir(config_screen_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(config_screen_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_content_height(config_screen_, 536);
    lv_obj_clear_flag(config_screen_, LV_OBJ_FLAG_SCROLL_ELASTIC);

    // Global configuration: the last page of the chain (timer -> grid ->
    // config; swipe right to walk back).
    lv_obj_t *settings_header = lv_label_create(config_screen_);
    lv_label_set_text(settings_header, "CONFIG");
    lv_obj_set_style_text_color(settings_header, lv_color_hex(0x888888), 0);
    lv_obj_set_style_text_font(settings_header, &lv_font_montserrat_12, 0);
    lv_obj_set_style_bg_opa(settings_header, LV_OPA_TRANSP, 0);
    lv_obj_set_pos(settings_header, 10, 17);   // under the header strip
    // Threshold adjustment: the stepper edits the GLOBAL threshold (ENTER; EXIT
    // is derived 6 below). Below it, P1's RSSI trace (green) with P1's
    // effective ENTER threshold as a flat red
    // line, and an RSSI bar: set the level against a real signal instead of a
    // bare number. Per-pilot overrides are edited on the pilot screen.
    lv_obj_t *threshold_box = lv_obj_create(config_screen_);
    lv_obj_set_size(threshold_box, 220, 146);
    lv_obj_set_pos(threshold_box, 10, 34);
    lv_obj_set_style_bg_color(threshold_box, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_border_width(threshold_box, 1, 0);
    lv_obj_set_style_border_color(threshold_box, lv_color_hex(0x333333), 0);
    lv_obj_set_style_pad_all(threshold_box, 8, 0);
    lv_obj_clear_flag(threshold_box, LV_OBJ_FLAG_SCROLLABLE);
    
    lv_obj_t *threshold_title = lv_label_create(threshold_box);
    lv_label_set_text(threshold_title, "Threshold");
    lv_obj_set_style_text_color(threshold_title, lv_color_hex(0x888888), 0);
    lv_obj_set_style_text_font(threshold_title, &lv_font_montserrat_14, 0);
    lv_obj_set_pos(threshold_title, 5, 5);

    // P1's threshold, right of the title: "P1 128 [own|global]" (a caption; one number).
    thr_caption_ = lv_label_create(threshold_box);
    lv_label_set_text(thr_caption_, "P1 --");
    lv_obj_set_style_text_font(thr_caption_, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(thr_caption_, lv_color_hex(0xc8ccd4), 0);
    lv_obj_align(thr_caption_, LV_ALIGN_TOP_RIGHT, -5, 5);
    
    lv_obj_t *threshold_dec = lv_btn_create(threshold_box);
    lv_obj_set_size(threshold_dec, 40, 35);
    lv_obj_set_pos(threshold_dec, 10, 28);
    lv_obj_set_style_bg_color(threshold_dec, lv_color_hex(0x444444), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_event_cb(threshold_dec, threshold_dec_event, LV_EVENT_CLICKED, this);
    lv_obj_t *threshold_dec_lbl = lv_label_create(threshold_dec);
    lv_label_set_text(threshold_dec_lbl, "-");
    lv_obj_center(threshold_dec_lbl);
    
    threshold_label = lv_label_create(threshold_box);
    lv_label_set_text(threshold_label, "96");
    lv_obj_set_style_text_font(threshold_label, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(threshold_label, lv_color_hex(0xff00ff), 0);
    lv_obj_set_pos(threshold_label, 80, 25);
    
    lv_obj_t *threshold_inc = lv_btn_create(threshold_box);
    lv_obj_set_size(threshold_inc, 40, 35);
    lv_obj_set_pos(threshold_inc, 160, 28);
    lv_obj_set_style_bg_color(threshold_inc, lv_color_hex(0x444444), (lv_style_selector_t)(LV_PART_MAIN | LV_STATE_DEFAULT));
    lv_obj_add_event_cb(threshold_inc, threshold_inc_event, LV_EVENT_CLICKED, this);
    lv_obj_t *threshold_inc_lbl = lv_label_create(threshold_inc);
    lv_label_set_text(threshold_inc_lbl, "+");
    lv_obj_center(threshold_inc_lbl);

    // P1's RSSI graph: 30 points (~6 s at the 200 ms sample rate), 0..255, no
    // grid lines (same look as the timer's chart), red ENTER line under green
    // trace. Not clickable: the drag belongs to the page swipe.
    thr_chart_ = lv_chart_create(threshold_box);
    lv_obj_set_size(thr_chart_, 190, 48);
    lv_obj_set_pos(thr_chart_, 10, 66);
    lv_chart_set_type(thr_chart_, LV_CHART_TYPE_LINE);
    lv_chart_set_range(thr_chart_, LV_CHART_AXIS_PRIMARY_Y, 0, 255);
    lv_chart_set_point_count(thr_chart_, 30);
    lv_chart_set_div_line_count(thr_chart_, 0, 0);
    lv_obj_set_style_size(thr_chart_, 0, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(thr_chart_, lv_color_hex(0x0a0a0a), 0);
    lv_obj_set_style_border_width(thr_chart_, 1, 0);
    lv_obj_set_style_border_color(thr_chart_, lv_color_hex(0x333333), 0);
    lv_obj_set_style_pad_all(thr_chart_, 2, 0);
    lv_obj_clear_flag(thr_chart_, LV_OBJ_FLAG_CLICKABLE);
    thr_series_line_ = lv_chart_add_series(thr_chart_, lv_color_hex(0xff5555), LV_CHART_AXIS_PRIMARY_Y);
    thr_series_rssi_ = lv_chart_add_series(thr_chart_, lv_color_hex(0x00ff00), LV_CHART_AXIS_PRIMARY_Y);
    lv_obj_set_style_line_width(thr_chart_, 2, LV_PART_ITEMS);
    for (int i = 0; i < 30; ++i) {
        thr_series_line_->y_points[i] = LV_CHART_POINT_NONE;
        thr_series_rssi_->y_points[i] = LV_CHART_POINT_NONE;
    }
    lv_chart_refresh(thr_chart_);

    // Live P1 RSSI bar; green while P1 is at/above its ENTER threshold.
    thr_bar_ = lv_bar_create(threshold_box);
    lv_obj_set_size(thr_bar_, 190, 8);
    lv_obj_set_pos(thr_bar_, 10, 116);
    lv_bar_set_range(thr_bar_, 0, 255);
    lv_bar_set_value(thr_bar_, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(thr_bar_, lv_color_hex(0x333333), LV_PART_MAIN);
    lv_obj_set_style_bg_color(thr_bar_, lv_color_hex(0x6a6a6a), LV_PART_INDICATOR);
    lv_obj_clear_flag(thr_bar_, LV_OBJ_FLAG_CLICKABLE);

    // The 100 ms feed ran before this page existed (caption/line only exist
    // now): draw them from the cached P1 values right away.
    thr_line_shown_ = -1;
    refreshThresholdCaption();
    
    // Brightness slider (at bottom of settings)
    lv_obj_t* brightness_box = lv_obj_create(config_screen_);
    lv_obj_set_size(brightness_box, 220, 90);  // Increased height for better spacing
    lv_obj_set_pos(brightness_box, 10, 186);
    lv_obj_set_style_bg_color(brightness_box, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_border_width(brightness_box, 0, 0);
    lv_obj_set_style_radius(brightness_box, 8, 0);
    lv_obj_set_style_pad_all(brightness_box, 8, 0);  // Added padding for consistency
    lv_obj_clear_flag(brightness_box, LV_OBJ_FLAG_SCROLLABLE);  // Disable scrollbars on container
    
    lv_obj_t* brightness_title = lv_label_create(brightness_box);
    lv_label_set_text(brightness_title, "BRIGHTNESS");
    lv_obj_set_style_text_color(brightness_title, lv_color_hex(0xaaaaaa), 0);
    lv_obj_set_pos(brightness_title, 10, 5);
    
    brightness_label = lv_label_create(brightness_box);
    char brightness_buf[8];
    snprintf(brightness_buf, sizeof(brightness_buf), "%d%%", _userBrightness);
    lv_label_set_text(brightness_label, brightness_buf);
    lv_obj_set_style_text_font(brightness_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(brightness_label, lv_color_hex(0xffaa00), 0);
    lv_obj_set_pos(brightness_label, 175, 48);
    
    brightness_slider = lv_slider_create(brightness_box);
    lv_obj_set_size(brightness_slider, 155, 10);
    lv_obj_set_pos(brightness_slider, 10, 50);
    lv_slider_set_range(brightness_slider, 10, 100);  // 10-100%
    lv_slider_set_value(brightness_slider, _userBrightness, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(brightness_slider, lv_color_hex(0x333333), LV_PART_MAIN);
    lv_obj_set_style_bg_color(brightness_slider, lv_color_hex(0xffaa00), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(brightness_slider, lv_color_hex(0xffcc00), LV_PART_KNOB);
    lv_obj_add_flag(brightness_slider, LV_OBJ_FLAG_SCROLL_ON_FOCUS);  // Disable horizontal scrolling
    lv_obj_clear_flag(brightness_slider, LV_OBJ_FLAG_SCROLLABLE);     // Not scrollable
    lv_obj_add_event_cb(brightness_slider, brightness_slider_event, LV_EVENT_VALUE_CHANGED, this);
    
    // Pilot count: how many tiles the grid and the web show, and how many
    // seats the daughterboard is told to scan. Same shape as the Threshold box
    // so it sits in the row where a thumb already looks for steppers.
    lv_obj_t* pilots_box = lv_obj_create(config_screen_);
    lv_obj_set_size(pilots_box, 220, 78);
    lv_obj_set_pos(pilots_box, 10, 282);
    lv_obj_set_style_bg_color(pilots_box, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_border_width(pilots_box, 1, 0);
    lv_obj_set_style_border_color(pilots_box, lv_color_hex(0x333333), 0);
    lv_obj_set_style_pad_all(pilots_box, 8, 0);
    lv_obj_clear_flag(pilots_box, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* pilots_title = lv_label_create(pilots_box);
    lv_label_set_text(pilots_title, "Pilots");
    lv_obj_set_style_text_color(pilots_title, lv_color_hex(0x888888), 0);
    lv_obj_set_style_text_font(pilots_title, &lv_font_montserrat_14, 0);
    lv_obj_set_pos(pilots_title, 5, 5);

    lv_obj_t* pilot_dec = lv_btn_create(pilots_box);
    lv_obj_set_size(pilot_dec, 40, 35);
    lv_obj_set_pos(pilot_dec, 10, 28);
    lv_obj_set_style_bg_color(pilot_dec, lv_color_hex(0x444444), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_event_cb(pilot_dec, pilot_dec_event, LV_EVENT_CLICKED, this);
    lv_obj_t* pilot_dec_lbl = lv_label_create(pilot_dec);
    lv_label_set_text(pilot_dec_lbl, "-");
    lv_obj_center(pilot_dec_lbl);

    pilot_count_label_ = lv_label_create(pilots_box);
    lv_label_set_text(pilot_count_label_, "8");
    lv_obj_set_style_text_font(pilot_count_label_, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(pilot_count_label_, lv_color_hex(0x00aaff), 0);
    lv_obj_set_pos(pilot_count_label_, 80, 25);

    lv_obj_t* pilot_inc = lv_btn_create(pilots_box);
    lv_obj_set_size(pilot_inc, 40, 35);
    lv_obj_set_pos(pilot_inc, 160, 28);
    lv_obj_set_style_bg_color(pilot_inc, lv_color_hex(0x444444),
                              (lv_style_selector_t)(LV_PART_MAIN | LV_STATE_DEFAULT));
    lv_obj_add_event_cb(pilot_inc, pilot_inc_event, LV_EVENT_CLICKED, this);
    lv_obj_t* pilot_inc_lbl = lv_label_create(pilot_inc);
    lv_label_set_text(pilot_inc_lbl, "+");
    lv_obj_center(pilot_inc_lbl);

    // "Ask at boot": the LCD half of the web page's "Ask how many pilots?"
    // checkbox. OFF = the boot welcome's "don't ask again" is remembered (no
    // prompt next boot); ON = "How many pilots?" comes back at every boot.
    lv_obj_t* ask_box = lv_obj_create(config_screen_);
    lv_obj_set_size(ask_box, 220, 78);
    lv_obj_set_pos(ask_box, 10, 366);
    lv_obj_set_style_bg_color(ask_box, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_border_width(ask_box, 1, 0);
    lv_obj_set_style_border_color(ask_box, lv_color_hex(0x333333), 0);
    lv_obj_set_style_pad_all(ask_box, 8, 0);
    lv_obj_clear_flag(ask_box, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* ask_title = lv_label_create(ask_box);
    lv_label_set_text(ask_title, "Ask at boot");
    lv_obj_set_style_text_color(ask_title, lv_color_hex(0x888888), 0);
    lv_obj_set_style_text_font(ask_title, &lv_font_montserrat_14, 0);
    lv_obj_set_pos(ask_title, 5, 5);

    ask_pilots_btn_ = lv_btn_create(ask_box);
    lv_obj_set_size(ask_pilots_btn_, 120, 35);
    lv_obj_set_pos(ask_pilots_btn_, 42, 28);
    lv_obj_set_style_bg_color(ask_pilots_btn_, lv_color_hex(0x23232c),
                              (lv_style_selector_t)(LV_PART_MAIN | LV_STATE_DEFAULT));
    lv_obj_add_event_cb(ask_pilots_btn_, ask_pilots_event, LV_EVENT_CLICKED, this);
    ask_pilots_label_ = lv_label_create(ask_pilots_btn_);
    lv_label_set_text(ask_pilots_label_, _ask_pilots_ ? "ON" : "OFF");
    lv_obj_set_style_text_font(ask_pilots_label_, &lv_font_montserrat_16, 0);
    lv_obj_center(ask_pilots_label_);
    _ask_pilots_shown_ = -1;
    updateAskPilots(_ask_pilots_);

    // Start countdown: 5 / 10 / 15 s before a race starts, the same number the
    // web page's select shows. Segmented buttons, the active one lit.
    lv_obj_t* cd_box = lv_obj_create(config_screen_);
    lv_obj_set_size(cd_box, 220, 78);
    lv_obj_set_pos(cd_box, 10, 450);
    lv_obj_set_style_bg_color(cd_box, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_border_width(cd_box, 1, 0);
    lv_obj_set_style_border_color(cd_box, lv_color_hex(0x333333), 0);
    lv_obj_set_style_pad_all(cd_box, 8, 0);
    lv_obj_clear_flag(cd_box, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* cd_title = lv_label_create(cd_box);
    lv_label_set_text(cd_title, "Countdown");
    lv_obj_set_style_text_color(cd_title, lv_color_hex(0x888888), 0);
    lv_obj_set_style_text_font(cd_title, &lv_font_montserrat_14, 0);
    lv_obj_set_pos(cd_title, 5, 5);

    static const uint8_t kCdSecs[3] = {5, 10, 15};
    static const char* const kCdNames[3] = {"5 s", "10 s", "15 s"};
    for (int i = 0; i < 3; ++i) {
        lv_obj_t* b = lv_btn_create(cd_box);
        lv_obj_set_size(b, 56, 35);
        lv_obj_set_pos(b, 10 + i * 66, 28);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x23232c),
                                  (lv_style_selector_t)(LV_PART_MAIN | LV_STATE_DEFAULT));
        lv_obj_add_event_cb(b, countdown_btn_event, LV_EVENT_CLICKED, this);
        lv_obj_set_user_data(b, (void*)(uintptr_t)kCdSecs[i]);
        lv_obj_t* l = lv_label_create(b);
        lv_label_set_text(l, kCdNames[i]);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
        lv_obj_center(l);
        countdown_btn_[i] = b;
    }
    _countdown_shown_ = 0;
    updateCountdownSeconds(_countdownSeconds);

    addHeader(config_screen_);
    attachPageSwipe(config_screen_);
}

// Update functions (called from standalone mode)
void LcdUI::updateRSSI(uint8_t rssi) {
    // Throttle RSSI updates to prevent overwhelming LVGL during scrolling
    // Update at same rate as graph (every 150ms) to prevent race conditions
    unsigned long now = hal_millis();
    if (now - _lastGraphUpdate < GRAPH_UPDATE_INTERVAL) {
        return;  // Too soon, skip update
    }
    _lastGraphUpdate = now;
    
    // Update the numeric label
    if (rssi_label) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%d", rssi);
        lv_label_set_text(rssi_label, buf);
    }
    
    // Update graph
    if (rssi_chart && rssi_series) {
        lv_chart_set_next_value(rssi_chart, rssi_series, rssi);
        lv_chart_refresh(rssi_chart);
    }
}

void LcdUI::updateLapCount(uint16_t laps) {
    if (lap_count_label) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%d", laps);
        lv_label_set_text(lap_count_label, buf);
    }
}

void LcdUI::updateRaceStatus(bool racing) {
    if (status_label) {
        if (racing) {
            lv_label_set_text(status_label, "RACING");
            lv_obj_set_style_text_color(status_label, lv_color_hex(0xff0000), 0);  // Red when racing
        } else {
            lv_label_set_text(status_label, "READY");
            lv_obj_set_style_text_color(status_label, lv_color_hex(0x00ff00), 0);  // Green when ready
        }
    }
}

void LcdUI::updateLapTimes(const uint16_t* times, uint8_t count) {
    if (!lap_times_box || !lap_times_labels[0]) return;
    if (!times) count = 0;

    // Show last 5 lap times (or fewer if less than 5 laps)
    const uint8_t numLapsToShow = count > 5 ? 5 : count;

    for (int i = 0; i < 5; i++) {
        if (lap_times_labels[i]) {
            if (i < numLapsToShow) {
                // Which lap to show (most recent last, the box reads top-down)
                const uint8_t lapIndex = (uint8_t)(count - numLapsToShow + i);
                const uint32_t lapTimeMs = times[lapIndex];
                const uint32_t minutes = lapTimeMs / 60000;
                const uint32_t seconds = (lapTimeMs % 60000) / 1000;
                const uint32_t milliseconds = lapTimeMs % 1000;

                char buf[24];
                if (minutes > 0) {
                    snprintf(buf, sizeof(buf), "Lap %u: %lu:%02lu.%03lu",
                             (unsigned)(lapIndex + 1), minutes, seconds, milliseconds);
                } else {
                    snprintf(buf, sizeof(buf), "Lap %u: %lu.%03lu s",
                             (unsigned)(lapIndex + 1), seconds, milliseconds);
                }

                lv_label_set_text(lap_times_labels[i], buf);
                lv_obj_set_style_text_color(lap_times_labels[i], lv_color_hex(0xcccccc), 0);
            } else {
                lv_label_set_text(lap_times_labels[i], "");
            }
        }
    }
}

// Callback setters
void LcdUI::setStartCallback(void (*callback)()) {
    _startCallback = callback;
}

void LcdUI::setStopCallback(void (*callback)()) {
    _stopCallback = callback;
}

void LcdUI::setClearCallback(void (*callback)()) {
    _clearCallback = callback;
}

void LcdUI::setThresholdCallback(void (*callback)(uint8_t)) {
    _thresholdCallback = callback;
}

void LcdUI::setAskPilotsCallback(void (*callback)(bool)) {
    _askPilotsCallback = callback;
}

// Called from the 100 ms update loop (and once when the config page is built):
// mirrors user_prefs::askPilotsOnBoot(), so the web page's checkbox and the
// boot welcome's "don't ask again" keep the button right. Repaints only when
// the value actually changes.
void LcdUI::updateAskPilots(bool ask) {
    _ask_pilots_ = ask;
    const int8_t want = ask ? 1 : 0;
    if (_ask_pilots_shown_ == want) return;
    _ask_pilots_shown_ = want;
    if (ask_pilots_label_) lv_label_set_text(ask_pilots_label_, ask ? "ON" : "OFF");
    if (ask_pilots_btn_) {
        lv_obj_set_style_bg_color(ask_pilots_btn_, lv_color_hex(ask ? 0x3fa9f5 : 0x23232c), 0);
    }
}

void LcdUI::ask_pilots_event(lv_event_t* e) {
    LcdUI* ui = static_cast<LcdUI*>(lv_event_get_user_data(e));
    // A swipe that ended on the button is not a tap on it.
    if (!ui || ui->_swipe_done_) return;
    const bool ask = !ui->_ask_pilots_;
    ui->updateAskPilots(ask);   // optimistic; the 100 ms pass re-syncs
    if (ui->_askPilotsCallback) ui->_askPilotsCallback(ask);
    log_fmt("LCD: ask pilots at boot %s\n", ask ? "ON" : "OFF");
}

void LcdUI::setCountdownCallback(void (*cb)(uint8_t)) { _countdownCallback = cb; }

// Called from the 100 ms pass (and once when the config page is built) with
// user_prefs::countdownSeconds(); repaints the buttons only when the value
// actually changes.
void LcdUI::updateCountdownSeconds(uint8_t seconds) {
    if (seconds != 5 && seconds != 10 && seconds != 15) return;
    _countdownSeconds = seconds;
    if (_countdown_shown_ == seconds) return;
    _countdown_shown_ = seconds;
    static const uint8_t kSecs[3] = {5, 10, 15};
    for (int i = 0; i < 3; ++i) {
        if (!countdown_btn_[i]) continue;
        lv_obj_set_style_bg_color(countdown_btn_[i],
            lv_color_hex(kSecs[i] == seconds ? 0x3fa9f5 : 0x23232c), 0);
    }
}

void LcdUI::countdown_btn_event(lv_event_t* e) {
    LcdUI* ui = static_cast<LcdUI*>(lv_event_get_user_data(e));
    // A swipe that ended on the button is not a tap on it.
    if (!ui || ui->_swipe_done_) return;
    ui->applyCountdownSeconds((uint8_t)(uintptr_t)lv_obj_get_user_data(lv_event_get_target(e)));
}

void LcdUI::applyCountdownSeconds(uint8_t seconds) {
    if (seconds != 5 && seconds != 10 && seconds != 15) return;
    if (_countdownCallback) _countdownCallback(seconds);
    log_fmt("LCD: countdown %u s\n", (unsigned)seconds);
    updateCountdownSeconds(seconds);   // optimistic; the 100 ms pass re-syncs
}

void LcdUI::updateThreshold(uint8_t threshold) {
    _threshold_value = threshold;
    if (threshold_label) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%d", threshold);
        lv_label_set_text(threshold_label, buf);
    }
}

void LcdUI::setSeatThresholdCallback(void (*cb)(uint8_t, uint8_t, uint8_t)) {
    _seatThresholdCallback = cb;
}

// Called from the 100 ms pass with what each seat actually uses: its own
// override, or the global threshold when it has none. Only repaints on a
// change (the pass runs 10x a second and a label rebuild allocates).
void LcdUI::updateSeatThresholds(uint8_t seat, uint8_t enter, uint8_t exit, bool own) {
    if (seat >= 8) return;
    if (seat_thr_enter_[seat] == enter && seat_thr_exit_[seat] == exit &&
        seat_thr_own_[seat] == own) {
        return;
    }
    seat_thr_enter_[seat] = enter;
    seat_thr_exit_[seat] = exit;
    seat_thr_own_[seat] = own;
    if (seat == 0) refreshThresholdCaption();          // the config graph watches P1
    if (pilot_screen_ && pilot_seat_ == seat) refreshPilotScreen();
}

// Caption and red threshold line of the config page graph (P1's threshold).
void LcdUI::refreshThresholdCaption() {
    const uint8_t e = seat_thr_enter_[0];
    if (thr_caption_) {
        char buf[32];
        if (!e) snprintf(buf, sizeof(buf), "P1 --");
        else if (seat_thr_own_[0])
            snprintf(buf, sizeof(buf), "P1 %u own", (unsigned)e);
        else
            snprintf(buf, sizeof(buf), "P1 %u global", (unsigned)e);
        lv_label_set_text(thr_caption_, buf);
    }
    if (thr_chart_ && thr_series_line_ && e && thr_line_shown_ != (int16_t)e) {
        thr_line_shown_ = (int16_t)e;
        for (int i = 0; i < 30; ++i) thr_series_line_->y_points[i] = (lv_coord_t)e;
        lv_chart_refresh(thr_chart_);
    }
}

// P1's RSSI for the config page graph and bar. Sampled every THR_GRAPH_MS so
// the 30 point trace covers ~6 s; the bar itself follows every call.
void LcdUI::updateThresholdGraph(uint8_t rssi) {
    const unsigned long now = hal_millis();
    if (thr_chart_ && thr_series_rssi_ && now - _lastThrGraphUpdate >= THR_GRAPH_MS) {
        _lastThrGraphUpdate = now;
        lv_chart_set_next_value(thr_chart_, thr_series_rssi_, rssi);
        lv_chart_refresh(thr_chart_);
    }
    if (thr_bar_) {
        lv_bar_set_value(thr_bar_, rssi, LV_ANIM_OFF);
        const uint8_t e = seat_thr_enter_[0];
        const int8_t pass = (e && rssi >= e) ? 1 : 0;
        if (pass != thr_bar_pass_) {
            thr_bar_pass_ = pass;
            lv_obj_set_style_bg_color(thr_bar_, lv_color_hex(pass ? 0x00ff00 : 0x6a6a6a),
                                      LV_PART_INDICATOR);
        }
    }
}

// Pilot screen threshold row. One tap moves the pilot's threshold (ENTER) by
// THR_STEP; EXIT follows kExitGap below it. Starting from "no override" the
// value in effect is the global one, so the first tap turns it into this
// pilot's own override.
void LcdUI::pilotThrDecCb(lv_event_t* e) {
    LcdUI* ui = static_cast<LcdUI*>(lv_event_get_user_data(e));
    if (ui) ui->applyPilotThresholdDelta(-1);
}

void LcdUI::pilotThrIncCb(lv_event_t* e) {
    LcdUI* ui = static_cast<LcdUI*>(lv_event_get_user_data(e));
    if (ui) ui->applyPilotThresholdDelta(+1);
}

void LcdUI::pilotThrResetCb(lv_event_t* e) {
    LcdUI* ui = static_cast<LcdUI*>(lv_event_get_user_data(e));
    if (ui) ui->clearPilotThreshold();
}

void LcdUI::applyPilotThresholdDelta(int dir) {
    if (pilot_seat_ >= 8) return;
    const uint8_t s = pilot_seat_;
    if (!seat_thr_enter_[s]) return;   // nothing fed yet
    // One number: the pilot's ENTER, with EXIT derived a fixed gap below it
    // (the same gap calibration gives) instead of keeping the stored gap.
    int ne = (int)seat_thr_enter_[s] + dir * THR_STEP;
    if (ne < (int)sf::kMinThreshold) ne = (int)sf::kMinThreshold;
    if (ne > 255) ne = 255;
    const sf::StoredThresholds p = sf::thresholdsFromEnter((uint8_t)ne);
    seat_thr_enter_[s] = p.enter;
    seat_thr_exit_[s] = p.exit;
    seat_thr_own_[s] = true;
    if (_seatThresholdCallback) _seatThresholdCallback(s, p.enter, p.exit);
    log_fmt("LCD: P%u threshold %s %u/%u (own)\n", s + 1, dir > 0 ? "+" : "-",
            (unsigned)p.enter, (unsigned)p.exit);
    refreshPilotScreen();
    if (s == 0) refreshThresholdCaption();
}

void LcdUI::clearPilotThreshold() {
    if (pilot_seat_ >= 8) return;
    const uint8_t s = pilot_seat_;
    if (!seat_thr_own_[s]) return;
    seat_thr_own_[s] = false;
    if (_seatThresholdCallback) _seatThresholdCallback(s, 0, 0);
    log_fmt("LCD: P%u threshold back to global\n", s + 1);
    refreshPilotScreen();
    if (s == 0) refreshThresholdCaption();
}

void LcdUI::updateBattery(float voltage, uint8_t percentage, bool isCharging) {
    // The header shows the percentage only. A voltage at the floor means no
    // battery is attached (USB only): grey "0%", not a red empty-battery alarm.
    const bool present = voltage >= 1.0f;
    char buf[12];
    if (!present) {
        snprintf(buf, sizeof(buf), "0%%");
    } else if (isCharging) {
        snprintf(buf, sizeof(buf), "%u%%+", (unsigned)percentage);  // + for charging
    } else {
        snprintf(buf, sizeof(buf), "%u%%", (unsigned)percentage);
    }
    uint32_t color;
    if (!present) {
        color = 0x888888;  // Grey: no battery
    } else if (isCharging) {
        color = 0x00ffff;  // Cyan (charging)
    } else if (percentage > 60) {
        color = 0x00ff00;  // Green (good)
    } else if (percentage > 20) {
        color = 0xffaa00;  // Orange (warning)
    } else {
        color = 0xff0000;  // Red (critical)
    }
    // Every screen has its own copy in the header (addHeader); paint them all.
    for (uint8_t i = 0; i < hdr_batt_count_; ++i) {
        if (hdr_batt_label_[i]) {
            lv_label_set_text(hdr_batt_label_[i], buf);
            lv_obj_set_style_text_color(hdr_batt_label_[i], lv_color_hex(color), 0);
        }
    }
}



// Button event handlers (LVGL callbacks)
// Button clicks are suppressed when the press they belong to was a page swipe:
// LVGL still sends CLICKED on release even though the drag already moved the
// finger far past the swipe distance (and may have changed page).
void LcdUI::start_btn_event(lv_event_t* e) {
    LcdUI* ui = (LcdUI*)e->user_data;
    if (ui && ui->_swipe_done_) return;
    if (ui && ui->_startCallback && !ui->_countdownActive) {
        log_line("LCD: START button pressed - beginning countdown");
        // Disable start button during countdown
        if (ui->start_btn) {
            lv_obj_add_state(ui->start_btn, LV_STATE_DISABLED);
        }
        ui->startCountdown();
    }
}

void LcdUI::stop_btn_event(lv_event_t* e) {
    LcdUI* ui = (LcdUI*)e->user_data;
    if (ui && ui->_swipe_done_) return;
    // Cancel countdown if active
    if (ui && ui->_countdownActive) {
        log_line("LCD: STOP button pressed - cancelling countdown");
        ui->stopCountdown();
        if (ui->start_btn) {
            lv_obj_clear_state(ui->start_btn, LV_STATE_DISABLED);
        }
        return;
    }
    // Otherwise, stop the race and show finish flash
    if (ui && ui->_stopCallback) {
        log_line("LCD: STOP button pressed");
        ui->showFinish();  // Show "Finish" flash
        ui->_stopCallback();
    }
}

void LcdUI::clear_btn_event(lv_event_t* e) {
    LcdUI* ui = (LcdUI*)e->user_data;
    if (ui && ui->_swipe_done_) return;
    if (ui && ui->_clearCallback) {
        log_line("LCD: CLEAR button pressed");
        ui->_clearCallback();
    }
}


void LcdUI::setSeatApplyCallback(void (*cb)(uint8_t, uint16_t)) { _seatApplyCallback = cb; }

// Threshold +/- moves the ENTER threshold in steps of 5; the host derives EXIT
// (kExitGap below) and persists the one number.
void LcdUI::threshold_dec_event(lv_event_t* e) {
    LcdUI* ui = (LcdUI*)e->user_data;
    if (!ui || ui->_swipe_done_) return;
    uint8_t threshold = ui->_threshold_value;
    if (threshold > 15) threshold -= 5;
    ui->updateThreshold(threshold);
    if (ui->_thresholdCallback) ui->_thresholdCallback(threshold);
}

void LcdUI::threshold_inc_event(lv_event_t* e) {
    LcdUI* ui = (LcdUI*)e->user_data;
    if (!ui || ui->_swipe_done_) return;
    uint8_t threshold = ui->_threshold_value;
    if (threshold < 245) threshold += 5;
    ui->updateThreshold(threshold);
    if (ui->_thresholdCallback) ui->_thresholdCallback(threshold);
}


// ---- Pilot count: welcome screen + settings stepper -------------------------

void LcdUI::setPilotCountCallback(void (*cb)(uint8_t, bool)) { _pilotCountCallback = cb; }

void LcdUI::applyPilotCount(uint8_t n, bool dont_ask) {
    if (n < 1 || n > 8) return;
    // Optimistic: the stepper and the welcome highlight move now; the 100 ms
    // updateSeats() pass re-syncs them from the session either way.
    _seat_count = n;
    if (pilot_count_label_ && pilot_label_shown_ != n) {
        pilot_label_shown_ = n;
        lv_label_set_text_fmt(pilot_count_label_, "%u", (unsigned)n);
    }
    if (_pilotCountCallback) _pilotCountCallback(n, dont_ask);
}

void LcdUI::pilot_dec_event(lv_event_t* e) {
    LcdUI* ui = (LcdUI*)e->user_data;
    if (!ui || ui->_swipe_done_ || ui->_seat_count <= 1) return;
    ui->applyPilotCount(ui->_seat_count - 1, false);
}

void LcdUI::pilot_inc_event(lv_event_t* e) {
    LcdUI* ui = (LcdUI*)e->user_data;
    if (!ui || ui->_swipe_done_ || ui->_seat_count >= 8) return;
    ui->applyPilotCount(ui->_seat_count + 1, false);
}

void LcdUI::createPilotWelcome() {
    welcome_screen_ = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(welcome_screen_, lv_color_hex(0x000000), 0);
    lv_obj_set_style_pad_all(welcome_screen_, 0, 0);
    lv_obj_clear_flag(welcome_screen_, LV_OBJ_FLAG_SCROLLABLE);
    addHeader(welcome_screen_);

    lv_obj_t* title = lv_label_create(welcome_screen_);
    lv_label_set_text(title, "How many pilots?");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xffffff), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 18);   // below the header strip

    for (int i = 0; i < 8; ++i) {
        const int col = i % 4;
        const int row = i / 4;
        lv_obj_t* btn = lv_btn_create(welcome_screen_);
        lv_obj_set_size(btn, 53, 54);
        lv_obj_set_pos(btn, 8 + col * 57, 52 + row * 62);
        lv_obj_set_style_bg_color(btn, lv_color_hex(0x1f2a33), 0);
        lv_obj_set_style_border_width(btn, 1, 0);
        lv_obj_set_style_border_color(btn, lv_color_hex(0x35424d), 0);
        lv_obj_set_style_radius(btn, 6, 0);
        lv_obj_add_event_cb(btn, welcome_count_event, LV_EVENT_CLICKED, this);
        lv_obj_t* lbl = lv_label_create(btn);
        lv_label_set_text_fmt(lbl, "%d", i + 1);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_24, 0);
        lv_obj_center(lbl);
        welcome_btn_[i] = btn;
    }

    // "Don't ask again" is a toggle button, not a checkbox: the label reads
    // clearly as either state and needs no tick glyph from the font.
    welcome_remember_btn_ = lv_btn_create(welcome_screen_);
    lv_obj_set_size(welcome_remember_btn_, 216, 42);
    lv_obj_set_pos(welcome_remember_btn_, 12, 196);
    lv_obj_set_style_bg_color(welcome_remember_btn_, lv_color_hex(0x16161c), 0);
    lv_obj_set_style_border_width(welcome_remember_btn_, 1, 0);
    lv_obj_set_style_border_color(welcome_remember_btn_, lv_color_hex(0x35424d), 0);
    lv_obj_set_style_radius(welcome_remember_btn_, 6, 0);
    lv_obj_add_event_cb(welcome_remember_btn_, welcome_remember_event, LV_EVENT_CLICKED, this);
    welcome_remember_label_ = lv_label_create(welcome_remember_btn_);
    lv_label_set_text(welcome_remember_label_, "DON'T ASK AGAIN: OFF");
    lv_obj_set_style_text_font(welcome_remember_label_, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(welcome_remember_label_, lv_color_hex(0xcccccc), 0);
    lv_obj_center(welcome_remember_label_);

    lv_obj_t* hint = lv_label_create(welcome_screen_);
    lv_label_set_text(hint, "Tap a number to start");
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x7f8691), 0);
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 256);
    addHeader(welcome_screen_);
}

void LcdUI::updatePilotWelcomeButtons() {
    for (uint8_t i = 0; i < 8; ++i) {
        if (!welcome_btn_[i]) continue;
        const bool cur = (i + 1 == welcome_current_);
        lv_obj_set_style_border_color(welcome_btn_[i], lv_color_hex(cur ? 0x3fa9f5 : 0x35424d), 0);
        lv_obj_set_style_border_width(welcome_btn_[i], cur ? 2 : 1, 0);
    }
}

void LcdUI::showPilotWelcome(uint8_t current_count) {
    if (!welcome_screen_) createPilotWelcome();
    if (!welcome_screen_) return;
    welcome_current_ = current_count > 8 ? 8 : current_count;
    welcome_dont_ask_ = false;
    if (welcome_remember_label_) {
        lv_label_set_text(welcome_remember_label_, "DON'T ASK AGAIN: OFF");
    }
    updatePilotWelcomeButtons();
    _page = PAGE_OTHER;
    _repaint_pending_ = true;
    lv_scr_load(welcome_screen_);
    lv_obj_invalidate(welcome_screen_);
    log_fmt("LCD: pilot welcome (current %u)\n", (unsigned)current_count);
}

bool LcdUI::pilotWelcomeActive() const {
    return welcome_screen_ && lv_scr_act() == welcome_screen_;
}

void LcdUI::dismissPilotWelcome() {
    if (!pilotWelcomeActive()) return;
    // The timer is the default page: leave the welcome for it whatever the
    // count (the grid is one swipe left from there when there are 2+ pilots).
    showMainScreen();
}

void LcdUI::welcome_count_event(lv_event_t* e) {
    LcdUI* ui = static_cast<LcdUI*>(lv_event_get_user_data(e));
    if (!ui) return;
    lv_obj_t* target = lv_event_get_target(e);
    uint8_t n = 0;
    for (uint8_t i = 0; i < 8; ++i) {
        if (ui->welcome_btn_[i] == target) { n = i + 1; break; }
    }
    if (n == 0) return;
    ui->welcome_current_ = n;
    ui->applyPilotCount(n, ui->welcome_dont_ask_);
    ui->dismissPilotWelcome();
}

void LcdUI::welcome_remember_event(lv_event_t* e) {
    LcdUI* ui = static_cast<LcdUI*>(lv_event_get_user_data(e));
    if (!ui) return;
    ui->welcome_dont_ask_ = !ui->welcome_dont_ask_;
    if (ui->welcome_remember_label_) {
        lv_label_set_text(ui->welcome_remember_label_,
                          ui->welcome_dont_ask_ ? "DON'T ASK AGAIN: ON" : "DON'T ASK AGAIN: OFF");
    }
    if (ui->welcome_remember_btn_) {
        lv_obj_set_style_border_color(ui->welcome_remember_btn_,
                                      lv_color_hex(ui->welcome_dont_ask_ ? 0x3fa9f5 : 0x35424d), 0);
    }
}

// N tiles, two columns: fewer pilots get taller tiles so the grid fills the
// panel instead of leaving empty slots, and the unused tiles are hidden.
void LcdUI::layoutSeatTiles(uint8_t count) {
    if (!tiles_[0] || !tiles_[1]) return;
    if (count < 1) count = 1;
    if (count > 8) count = 8;
    tile_layout_count_ = count;
    const uint8_t rows = (count + 1) / 2;  // 1..4
    // Reserve the header strip at the top (addHeader): the grid fills the rest.
    const int top = 18;
    const int area = 320 - 2 - top;
    uint16_t h = (uint16_t)((area - (rows - 1) * 4) / rows);
    if (h > 150) h = 150;
    const int y0 = top + (int)((area - (rows * h + (rows - 1) * 4)) / 2);
    for (uint8_t i = 0; i < 8; ++i) {
        if (!tiles_[i]) continue;
        seat_paint_valid_[i] = false;
        seat_last_laps_[i] = 0;
        if (i >= count) {
            lv_obj_add_flag(tiles_[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(tiles_[i], LV_OBJ_FLAG_HIDDEN);
        const uint8_t col = i % 2;
        const uint8_t row = i / 2;
        lv_obj_set_pos(tiles_[i], 4 + col * 116, y0 + row * ((int)h + 4));
        lv_obj_set_size(tiles_[i], 112, (int)h);
    }
}


// LVGL display flush callback (works with both TFT_eSPI and Arduino_GFX)
void LcdUI::my_disp_flush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p) {
#if !defined(BOARD_ESP32_S3_TOUCH)
    uint32_t w = (area->x2 - area->x1 + 1);
    uint32_t h = (area->y2 - area->y1 + 1);
    lcd_panel_draw(area->x1, area->y1, w, h, color_p);
#else
    (void)area;
    (void)color_p;
#endif
    lv_disp_flush_ready(disp);
}

// LVGL touchpad read callback
void LcdUI::my_touchpad_read(lv_indev_drv_t *indev_driver, lv_indev_data_t *data) {
    if (!_instance || !_instance->touch) {
        data->state = LV_INDEV_STATE_REL;
        return;
    }
    
    // Throttle touch reads to prevent overwhelming LVGL during fast scrolling
    // This prevents use-after-free crashes when scrolling rapidly
    static unsigned long last_touch_read = 0;
    static lv_indev_data_t last_data = {0};  // Cache last state
    unsigned long now = hal_millis();
    
    if (now - last_touch_read < 10) {  // Minimum 10ms between reads (~100Hz, more responsive)
        // Too soon, return cached state to avoid flooding LVGL
        *data = last_data;
        return;
    }
    last_touch_read = now;
    
    uint16_t touchX, touchY;
    uint8_t gesture;
    
    bool touched = _instance->touch->getTouch(&touchX, &touchY, &gesture);
    
    if (touched) {
        data->state = LV_INDEV_STATE_PR;
        data->point.x = touchX;
        data->point.y = touchY;
        
        // Track scroll time to pause RSSI updates during scrolling
        _instance->_lastScrollTime = now;
        
        // Wake screen on touch
        _instance->wakeScreen();
    } else {
        data->state = LV_INDEV_STATE_REL;
    }
    
    // Cache state for throttled calls
    last_data = *data;
}

const char* LcdUI::screenName() const {
    if (pilotWelcomeActive()) return "welcome";
    lv_obj_t* act = lv_scr_act();
    if (!act) return "none";
    if (act == main_screen_) return "timer";
    if (act == seats_screen_) return "grid";
    if (act == config_screen_) return "config";
    if (act == pilot_screen_) return "pilot";
    return "none";
}

// Countdown methods
void LcdUI::startCountdown() {
    if (_countdownActive) return;  // Already counting down
    
    log_fmt("LCD: Starting %u-second countdown\n", (unsigned)_countdownSeconds);
    _countdownActive = true;
    _countdownValue = (int8_t)_countdownSeconds;
    _lastBeepValue = -1;
    _countdownStartTime = hal_millis();
    
    // Create countdown overlay (full screen semi-transparent black)
    lv_obj_t* scr = lv_scr_act();
    countdown_overlay = lv_obj_create(scr);
    lv_obj_set_size(countdown_overlay, 240, 320);
    lv_obj_set_pos(countdown_overlay, 0, 0);
    lv_obj_set_style_bg_color(countdown_overlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(countdown_overlay, LV_OPA_80, 0);  // 80% opacity
    lv_obj_set_style_border_width(countdown_overlay, 0, 0);
    lv_obj_set_style_pad_all(countdown_overlay, 0, 0);
    lv_obj_clear_flag(countdown_overlay, LV_OBJ_FLAG_SCROLLABLE);
    // Let taps through: a clickable full-screen overlay hid the STOP button, so
    // the countdown could not be cancelled.
    lv_obj_clear_flag(countdown_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_foreground(countdown_overlay);  // Bring to front
    
    // Create countdown label (large centered text)
    countdown_label = lv_label_create(countdown_overlay);
    char cd_buf[6];
    snprintf(cd_buf, sizeof(cd_buf), "%u", (unsigned)_countdownSeconds);
    lv_label_set_text(countdown_label, cd_buf);
    lv_obj_set_style_text_font(countdown_label, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(countdown_label, lv_color_hex(0xff7b00), 0);  // Orange like web version
    lv_obj_set_style_text_align(countdown_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_opa(countdown_label, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(countdown_label, 0, 0);
    // Center the label on screen: (240/2 - width/2, 320/2 - height/2)
    // Label auto-sizes to content, so position it at center
    lv_obj_align(countdown_label, LV_ALIGN_CENTER, 0, 0);
    
    // Play first beep
#if ENABLE_AUDIO
    playCountdownBeep(800, 150);
#endif
}

void LcdUI::updateCountdown() {
    if (!_countdownActive) return;
    
    unsigned long now = hal_millis();
    unsigned long elapsed = now - _countdownStartTime;
    
    // Countdown length is user_prefs::countdownSeconds() (5, 10 or 15): the
    // numbers count down one per second from that, then GO! for 600 ms.
    const unsigned long total = (unsigned long)_countdownSeconds * 1000UL;
    int expectedValue;
    if (elapsed < total) {
        expectedValue = (int)_countdownSeconds - (int)(elapsed / 1000);
    } else if (elapsed < total + 600) {
        expectedValue = 0;  // GO!
    } else {
        // Countdown complete, start race
        stopCountdown();
        if (_startCallback) {
            log_line("LCD: Countdown complete - starting race");
            _startCallback();
        }
        // Re-enable start button (will be disabled again when race starts)
        if (start_btn) {
            lv_obj_clear_state(start_btn, LV_STATE_DISABLED);
        }
        return;
    }
    
    // Update display if value changed
    if (expectedValue != _countdownValue) {
        _countdownValue = expectedValue;
        
        if (expectedValue == 0) {
            // Show "GO!"
            lv_label_set_text(countdown_label, "GO!");
            lv_obj_set_style_text_color(countdown_label, lv_color_hex(0x00ff88), 0);  // Green
            lv_obj_align(countdown_label, LV_ALIGN_CENTER, 0, 0);
#if ENABLE_AUDIO
            if (_lastBeepValue != 0) {  // Only beep once for GO!
                playCountdownBeep(1200, 600);  // Longer, higher-pitched beep for GO!
                _lastBeepValue = 0;
            }
#endif
        } else {
            // Show number
            char buf[6];
            snprintf(buf, sizeof(buf), "%d", expectedValue);
            lv_label_set_text(countdown_label, buf);
            lv_obj_set_style_text_color(countdown_label, lv_color_hex(0xff7b00), 0);  // Orange
            lv_obj_align(countdown_label, LV_ALIGN_CENTER, 0, 0);
            
            // Play beep for this number (only once per number)
            if (_lastBeepValue != expectedValue) {
#if ENABLE_AUDIO
                playCountdownBeep(800, 150);
                _lastBeepValue = expectedValue;
#endif
            }
        }
    }
}

void LcdUI::stopCountdown() {
    if (!_countdownActive) return;
    
    _countdownActive = false;
    
    // Remove overlay and label
    if (countdown_label) {
        lv_obj_del(countdown_label);
        countdown_label = nullptr;
    }
    if (countdown_overlay) {
        lv_obj_del(countdown_overlay);
        countdown_overlay = nullptr;
    }
}

#if ENABLE_AUDIO
void LcdUI::playCountdownBeep(int frequency, int durationMs) {
    // Use simple blocking beep (similar to playLapBeep but with custom frequency/duration)
    const int samples = (frequency * durationMs) / 1000;
    const float period = 1000000.0 / frequency;  // Period in microseconds
    
    if (samples <= 0 || durationMs <= 0) return;
    
    hal_gpio_output(AUDIO_DAC_PIN);
    unsigned long start = hal_micros();
    for (int i = 0; i < samples; i++) {
        // Generate square wave
        int phase = (int)((hal_micros() - start) / (period / 2)) % 2;
        hal_dac_write(AUDIO_DAC_PIN, phase ? 200 : 55);  // DAC range 0-255
        hal_delay_us(period / 2);
    }
    hal_dac_write(AUDIO_DAC_PIN, 0);  // Silence
}
#endif

// Finish methods
void LcdUI::showFinish() {
    if (_finishActive) return;  // Already showing
    
    log_line("LCD: Showing Finish flash");
    _finishActive = true;
    _finishStartTime = hal_millis();
    
    // Create finish overlay (full screen semi-transparent black)
    lv_obj_t* scr = lv_scr_act();
    finish_overlay = lv_obj_create(scr);
    lv_obj_set_size(finish_overlay, 240, 320);
    lv_obj_set_pos(finish_overlay, 0, 0);
    lv_obj_set_style_bg_color(finish_overlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(finish_overlay, LV_OPA_80, 0);  // 80% opacity
    lv_obj_set_style_border_width(finish_overlay, 0, 0);
    lv_obj_set_style_pad_all(finish_overlay, 0, 0);
    lv_obj_clear_flag(finish_overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_move_foreground(finish_overlay);  // Bring to front
    
    // Create finish label (large centered text)
    finish_label = lv_label_create(finish_overlay);
    lv_label_set_text(finish_label, "FINISH");
    lv_obj_set_style_text_font(finish_label, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(finish_label, lv_color_hex(0x00ff88), 0);  // Green like GO!
    lv_obj_set_style_text_align(finish_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_opa(finish_label, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(finish_label, 0, 0);
    // Center the label on screen
    lv_obj_align(finish_label, LV_ALIGN_CENTER, 0, 0);
}

void LcdUI::updateFinish() {
    if (!_finishActive) return;
    
    unsigned long now = hal_millis();
    unsigned long elapsed = now - _finishStartTime;
    
    // Hide finish after duration
    if (elapsed >= FINISH_DISPLAY_DURATION) {
        stopFinish();
    }
}

void LcdUI::stopFinish() {
    if (!_finishActive) return;
    
    _finishActive = false;
    
    // Remove overlay and label
    if (finish_label) {
        lv_obj_del(finish_label);
        finish_label = nullptr;
    }
    if (finish_overlay) {
        lv_obj_del(finish_overlay);
        finish_overlay = nullptr;
    }
}

// UI task (runs in separate FreeRTOS task)
// One pass of the UI task. The simulator drives this too, so everything the
// board does per 5 ms tick is exercised on the host.
void LcdUI::uiTick() {
    lv_timer_handler();  // LVGL task handler (must be called regularly)

    // Update countdown if active
    if (_countdownActive) {
        updateCountdown();
    }

    // Update finish flash if active
    if (_finishActive) {
        updateFinish();
    }

    // Screen loads come from both tasks: swipes / button callbacks run inside
    // this one (via lv_timer_handler), but standalone_mode::process() loads
    // the grid at boot and the welcome dismissal from the other task. LVGL's
    // _lv_inv_area() silently drops an invalidation that lands while a render
    // is in progress, so the new screen's full-screen invalidate could be lost
    // and the old screen's pixels left in the gaps (the timer buttons showing
    // through the empty quadrant of a 3-pilot grid). Re-invalidating the active
    // screen here, between LVGL passes, guarantees the whole frame is repainted.
    if (_repaint_pending_) {
        _repaint_pending_ = false;
        if (lv_scr_act()) lv_obj_invalidate(lv_scr_act());
    }

#if defined(BOARD_ESP32_S3_TOUCH)
    // For ESP32-S3-Touch with direct_mode: draw entire buffer to display
    // This matches the Waveshare demo approach - use the buffer directly
    // In direct_mode, LVGL renders directly to our allocated buffer
    if (LcdUI::buf) {
        // Blitting the whole frame on every 5 ms tick asked the bus for four
        // frames' worth of traffic per frame time: transactions timed out
        // mid-frame and only the first chunk (80 rows, a third of the panel)
        // ever reached the glass. Blit at a rate the bus can sustain, in
        // bands sized to max_transfer_sz, and skip rather than queue.
        static uint32_t last_blit = 0;
        const uint32_t now_ms = hal_millis();
        const bool touched = (now_ms - _lastTouchTime) < 1500;
        const uint32_t period = touched ? 33u : 50u;   // 30 fps, 20 fps idle
        if (now_ms - last_blit >= period) {
            last_blit = now_ms;
            for (int by = 0; by < 320; by += 80) {
                lcd_panel_draw(0, by, 240, 80, LcdUI::buf + (by * 240));
            }
        }
    }
#endif

    // Update screen brightness (dim after timeout)
    updateScreenBrightness();
}

// UI task (runs in separate FreeRTOS task)
void LcdUI::uiTask(void* parameter) {
    LcdUI* ui = (LcdUI*)parameter;
    while (true) {
        ui->uiTick();
        // 5ms delay to prevent race conditions in LVGL (not thread-safe)
        // Longer delay = more stable during rapid scrolling, still 200Hz update rate
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// Update screen brightness based on activity timeout
void LcdUI::updateScreenBrightness() {
    unsigned long now = hal_millis();
    unsigned long timeSinceTouch = now - _lastTouchTime;
    
    // Check if we should dim the screen
    if (!_screenDimmed && timeSinceTouch >= SCREEN_DIM_TIMEOUT) {
        // Time to dim
        hal_pwm_write(g_lcd_backlight, SCREEN_DIM_BRIGHTNESS);
        _screenDimmed = true;
        log_line("LCD: Screen dimmed (power save)");
    }
}

// Wake screen to full brightness
void LcdUI::wakeScreen() {
    _lastTouchTime = hal_millis();
    
    // Only update if screen was dimmed (avoid unnecessary PWM writes)
    if (_screenDimmed) {
        setBrightness(_userBrightness);  // Restore user's brightness
        _screenDimmed = false;
        log_line("LCD: Screen woke up (touch detected)");
    }
}

// Set brightness (10-100%)
void LcdUI::setBrightness(uint8_t percent) {
    // Clamp to valid range
    if (percent < 10) percent = 10;
    if (percent > 100) percent = 100;
    
    _userBrightness = percent;
    
    // Convert percentage (10-100%) to PWM value (25-255)
    uint8_t pwm_value = hal_map(percent, 10, 100, 25, 255);
    hal_pwm_write(g_lcd_backlight, pwm_value);
}

// Load brightness from SPIFFS
void LcdUI::loadBrightnessFromSPIFFS() {
    char path[64];
    spiffs_vfs_path("/brightness.txt", path, sizeof(path));
    FILE* file = fopen(path, "r");
    if (file) {
        int value = 100;
        if (fscanf(file, "%d", &value) == 1) {
            _userBrightness = (uint8_t)value;
        }
        if (_userBrightness < 10 || _userBrightness > 100) {
            _userBrightness = 100;
        }
        fclose(file);
        log_fmt("LCD: Loaded brightness from SPIFFS: %d%%\n", _userBrightness);
    } else {
        _userBrightness = 100;
        log_line("LCD: No saved brightness, using default 100%");
    }
}

void LcdUI::saveBrightnessToSPIFFS() {
    char path[64];
    spiffs_vfs_path("/brightness.txt", path, sizeof(path));
    FILE* file = fopen(path, "w");
    if (file) {
        fprintf(file, "%u\n", _userBrightness);
        fclose(file);
        log_fmt("LCD: Saved brightness to SPIFFS: %d%%\n", _userBrightness);
    } else {
        log_line("LCD: Failed to save brightness to SPIFFS");
    }
}

// Brightness slider event
void LcdUI::brightness_slider_event(lv_event_t* e) {
    if (!_instance) return;
    
    lv_obj_t* slider = lv_event_get_target(e);
    int32_t value = lv_slider_get_value(slider);
    
    // Update label
    if (_instance->brightness_label) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%ld%%", value);
        lv_label_set_text(_instance->brightness_label, buf);
    }
    
    // Apply brightness immediately
    _instance->setBrightness((uint8_t)value);
    
    // Save to SPIFFS
    _instance->saveBrightnessToSPIFFS();
    
    // Reset dim timer (keep screen on while adjusting)
    _instance->_lastTouchTime = hal_millis();
    _instance->_screenDimmed = false;
}


void LcdUI::showMainScreen() {
    if (main_screen_) {
        _page = PAGE_TIMER;
        _repaint_pending_ = true;
        lv_scr_load(main_screen_);
    }
}

void LcdUI::showSeatsScreen() {
    if (!main_screen_) return;
    if (!seats_screen_) createSeatsScreen();
    if (seats_screen_) {
        _lastSeatsUpdate = 0;
        _page = PAGE_GRID;
        _repaint_pending_ = true;
        lv_scr_load(seats_screen_);
        lv_obj_invalidate(seats_screen_);
        log_line("LCD: seats grid shown\n");
    }
}

void LcdUI::showConfigScreen() {
    if (!main_screen_) return;
    if (!config_screen_) createConfigScreen();
    if (!config_screen_) return;
    _page = PAGE_CONFIG;
    _repaint_pending_ = true;
    lv_scr_load(config_screen_);
    lv_obj_invalidate(config_screen_);
    log_line("LCD: config screen shown\n");
}

void LcdUI::setSeatSelectCallback(void (*cb)(uint8_t)) { _seatSelectCallback = cb; }

void LcdUI::setSelectedSeat(uint8_t seat) {
    seat_selected_ = seat < 8 ? seat : 0;
    if (lbl_edit_) lv_label_set_text_fmt(lbl_edit_, "P%u", (unsigned)(seat_selected_ + 1));
    if (!tiles_[0]) return;
    for (uint8_t i = 0; i < 8; ++i) {
        if (!tiles_[i]) continue;
        const bool sel = (i == seat_selected_);
        lv_obj_set_style_border_color(tiles_[i], lv_color_hex(sel ? 0x3fa9f5 : 0x2c2c36), 0);
        lv_obj_set_style_border_width(tiles_[i], sel ? 2 : 1, 0);
    }
}

void LcdUI::setSeatBumpCallback(void (*cb)(uint8_t, int)) { _seatBumpCallback = cb; }

void LcdUI::tileEventCb(lv_event_t* e) {
    LcdUI* ui = static_cast<LcdUI*>(lv_event_get_user_data(e));
    if (!ui) return;
    lv_obj_t* target = lv_event_get_target(e);

    uint8_t seat = 0xFF;
    for (uint8_t i = 0; i < 8; ++i) {
        if (ui->tiles_[i] == target) { seat = i; break; }
    }
    if (seat == 0xFF) return;

    const lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_PRESSED) {
        ui->_tile_press_ms = hal_millis();
        ui->_tile_press_seat = seat;
        ui->_swipe_done_ = false;
        return;
    }

    if (code != LV_EVENT_RELEASED) return;

    // A release that belongs to a different tile than the press is a drag, not
    // a gesture on either tile.
    if (ui->_tile_press_seat != seat) {
        ui->_tile_press_seat = 0xFF;
        return;
    }
    ui->_tile_press_seat = 0xFF;

    // A drag that became a page swipe also ends with a RELEASED on the tile it
    // started on: that is the swipe, not a tap.
    if (ui->_swipe_done_) return;

    // A flick fast enough to skip every PRESSING sample still lands here far
    // from where it started: same swipe, same page change. And a drag that is
    // neither a page swipe nor a tap (e.g. a mostly-vertical scrub on the
    // non-scrollable grid) must not open the pilot screen on release.
    if (lv_indev_t* indev = lv_indev_get_act()) {
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        if (ui->pageSwipeCheck(p)) return;
        const int dx = (int)p.x - (int)ui->_swipe_start_x;
        const int dy = (int)p.y - (int)ui->_swipe_start_y;
        if (LV_ABS(dx) >= TAP_SLOP_PX || LV_ABS(dy) >= TAP_SLOP_PX) return;
    }

    // A tap opens the pilot. There is no hold gesture: nothing on this panel
    // hints at one, and the retune buttons on the pilot screen are visible.
    const uint32_t held = hal_millis() - ui->_tile_press_ms;
    log_fmt("LCD: P%u tap %ums\n", seat + 1, (unsigned)held);
    ui->setSelectedSeat(seat);
    if (ui->_seatSelectCallback) ui->_seatSelectCallback(seat);
    ui->showPilotScreen(seat);
}

// Pages run left to right in the order the day is used: timer (the default,
// 0) -> grid (1) -> config (2). A finger moving left is "next page", a finger
// moving right is "previous page", and both stop at the ends - there is no
// wrap. With one pilot the grid page is skipped (timer <-> config). A swipe
// that has nowhere to go still marks the press as a swipe, so its release is
// not taken for a tap on a tile or a click on a button it happens to end over.
//
// Deliberately not LVGL's LV_EVENT_GESTURE: that compares the per-read vector
// against gesture_min_velocity (3 px) and zeroes its running sum when a read
// moves less, so a finger that pauses, or a touch controller that repeats a
// sample, resets it and the swipe never reaches gesture_limit. Total travel
// from the press point has no such reset.
bool LcdUI::pageSwipeCheck(const lv_point_t& p) {
    if (!_swipe_active_ || _swipe_done_) return false;
    const int dx = (int)p.x - (int)_swipe_start_x;
    const int dy = (int)p.y - (int)_swipe_start_y;
    // SWIPE_PX of horizontal travel and at least 1.5:1 against the vertical
    // drift (2|dx| < 3|dy| rejects): a lazy diagonal thumb swipe still counts,
    // a vertical scroll drag never does.
    if (LV_ABS(dx) < SWIPE_PX || LV_ABS(dx) * 2 < LV_ABS(dy) * 3) return false;
    _swipe_done_ = true;

    static const char* const kNames[] = {"timer", "grid", "config"};
    const char* before = _page < 3 ? kNames[_page] : "other";
    if (dx < 0) {                                   // finger left: next page
        if (_page == PAGE_TIMER) {
            if (_seat_count > 1) showSeatsScreen();
            else showConfigScreen();                // single pilot: no grid page
        } else if (_page == PAGE_GRID) {
            showConfigScreen();
        }
    } else {                                        // finger right: back
        if (_page == PAGE_CONFIG) {
            if (_seat_count > 1) showSeatsScreen();
            else showMainScreen();
        } else if (_page == PAGE_GRID) {
            showMainScreen();
        }
    }
    const char* after = _page < 3 ? kNames[_page] : "other";
    log_fmt("LCD: swipe %s (%s -> %s)\n", dx < 0 ? "left" : "right", before, after);
    return true;
}

// Every descendant of the page bubbles its press events up to the screen, so a
// drag that starts on any box, label or button reaches the tracker. The
// brightness slider is the exception: a horizontal drag on it is the slider
// itself, not a page swipe.
void LcdUI::bubblePressEvents(lv_obj_t* root) {
    if (!root) return;
    const uint32_t n = lv_obj_get_child_cnt(root);
    for (uint32_t i = 0; i < n; ++i) {
        lv_obj_t* ch = lv_obj_get_child(root, i);
        if (ch == brightness_slider) continue;
        lv_obj_add_flag(ch, LV_OBJ_FLAG_EVENT_BUBBLE);
        bubblePressEvents(ch);
    }
}

void LcdUI::attachPageSwipe(lv_obj_t* scr) {
    if (!scr) return;
    lv_obj_add_event_cb(scr, pageSwipeCb, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(scr, pageSwipeCb, LV_EVENT_PRESSING, this);
    lv_obj_add_event_cb(scr, pageSwipeCb, LV_EVENT_RELEASED, this);
    bubblePressEvents(scr);
}

void LcdUI::pageSwipeCb(lv_event_t* e) {
    LcdUI* ui = static_cast<LcdUI*>(lv_event_get_user_data(e));
    if (!ui) return;
    lv_indev_t* indev = lv_indev_get_act();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        // A press that started on the screen itself re-enters here when the
        // drag crosses onto a child: keep the original start point.
        if (!ui->_swipe_active_) {
            ui->_swipe_active_ = true;
            ui->_swipe_done_ = false;
            ui->_swipe_start_x = p.x;
            ui->_swipe_start_y = p.y;
        }
    } else if (code == LV_EVENT_PRESSING) {
        ui->pageSwipeCheck(p);
    } else if (code == LV_EVENT_RELEASED) {
        // The finger can lift right after crossing the distance, before the
        // next PRESSING sample: check the release point too.
        ui->pageSwipeCheck(p);
        ui->_swipe_active_ = false;
    }
}

static void fmtLapMs(char* out, size_t n, uint16_t ms) {
    if (!ms) snprintf(out, n, "--");
    else snprintf(out, n, "%u.%02u", ms / 1000, (ms % 1000) / 10);
}

static lv_obj_t* pilotButton(lv_obj_t* parent, const char* text, int x, int y, int w, int h,
                             lv_event_cb_t cb, void* user) {
    lv_obj_t* b = lv_obj_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x23232c), 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0x3a3a46), 0);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
    lv_obj_t* l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xffffff), 0);
    lv_obj_center(l);
    return b;
}

void LcdUI::showPilotScreen(uint8_t seat) {
    if (seat >= 8) return;
    pilot_seat_ = seat;
    if (!pilot_screen_) {
        pilot_screen_ = lv_obj_create(NULL);
        lv_obj_set_style_bg_color(pilot_screen_, lv_color_hex(0x000000), 0);
        lv_obj_set_style_pad_all(pilot_screen_, 0, 0);
        lv_obj_clear_flag(pilot_screen_, LV_OBJ_FLAG_SCROLLABLE);
        addHeader(pilot_screen_);

        pilot_title_ = lv_label_create(pilot_screen_);
        lv_obj_set_style_text_font(pilot_title_, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(pilot_title_, lv_color_hex(0xffffff), 0);
        lv_obj_set_pos(pilot_title_, 12, 20);   // below the header strip

        pilot_stats_ = lv_label_create(pilot_screen_);
        lv_obj_set_style_text_font(pilot_stats_, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(pilot_stats_, lv_color_hex(0xc8ccd4), 0);
        lv_obj_set_pos(pilot_stats_, 12, 48);
        lv_label_set_text(pilot_stats_, "laps   0\nbest   --\nlast   --");

        // Band row (A B E F R L) and channel row (1-8). Tap the band you
        // want and the channel number is kept, or tap a channel and keep the
        // band - the same two choices the timer panel offers.
        for (uint8_t b = 0; b < sf::kBandCount; ++b) {
            // 7 bands now: 32 px buttons, 34 px pitch, 2..238 on the 240 px panel.
            lv_obj_t* btn = pilotButton(pilot_screen_, sf::bandName(b),
                                        2 + b * 34, 112, 32, 34, pilotBandCb, this);
            lv_obj_set_user_data(btn, (void*)(uintptr_t)b);
            pilot_band_btn_[b] = btn;
        }
        for (uint8_t ch = 0; ch < sf::kChannelsPerBand; ++ch) {
            char lbl[4];
            snprintf(lbl, sizeof lbl, "%u", (unsigned)(ch + 1));
            lv_obj_t* btn = pilotButton(pilot_screen_, lbl,
                                        5 + ch * 29, 152, 27, 34, pilotChannelCb, this);
            lv_obj_set_user_data(btn, (void*)(uintptr_t)ch);
            pilot_ch_btn_[ch] = btn;
        }
        // Threshold row: this pilot's own threshold (ENTER; EXIT derived).
        // "USE GLOBAL" (only visible while overridden) drops the override.
        pilotButton(pilot_screen_, "-", 12, 190, 38, 30, pilotThrDecCb, this);
        pilot_thr_label_ = lv_label_create(pilot_screen_);
        lv_label_set_text(pilot_thr_label_, "THR --");
        lv_obj_set_style_text_font(pilot_thr_label_, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(pilot_thr_label_, lv_color_hex(0xffffff), 0);
        lv_obj_set_pos(pilot_thr_label_, 56, 196);
        pilotButton(pilot_screen_, "+", 190, 190, 38, 30, pilotThrIncCb, this);
        pilot_thr_reset_ = pilotButton(pilot_screen_, "USE GLOBAL", 56, 220, 128, 22,
                                       pilotThrResetCb, this);
        lv_obj_set_style_text_font(lv_obj_get_child(pilot_thr_reset_, 0),
                                   &lv_font_montserrat_12, 0);
        lv_obj_add_flag(pilot_thr_reset_, LV_OBJ_FLAG_HIDDEN);
        pilotButton(pilot_screen_, "GRID", 12, 246, 100, 50, pilotGridCb, this);
        pilotButton(pilot_screen_, "TIMER", 128, 246, 100, 50, pilotTimerCb, this);
        addHeader(pilot_screen_);
    }
    refreshPilotScreen();
    lv_obj_invalidate(pilot_screen_);
    _page = PAGE_OTHER;   // not part of the swipe chain; GRID / TIMER leave it
    _repaint_pending_ = true;
    lv_scr_load(pilot_screen_);
    log_fmt("LCD: pilot screen P%u\n", seat + 1);
}

void LcdUI::refreshPilotScreen() {
    if (!pilot_screen_ || pilot_seat_ >= 8) return;
    const uint8_t s = pilot_seat_;
    char t[64];

    // Which band/channel this pilot is actually on: the picker highlights
    // it, and the title names it so the grid letter has context.
    uint8_t band = 0, ch = 0;
    const bool tuned = seat_mhz_val_[s] != 0;
    if (tuned) sf::mhzToBandChannel(seat_mhz_val_[s], band, ch);
    if (tuned) {
        snprintf(t, sizeof t, "P%u   %s%u   %u MHz", s + 1,
                 sf::bandName(band), (unsigned)(ch + 1), seat_mhz_val_[s]);
    } else {
        snprintf(t, sizeof t, "P%u   -- MHz", s + 1);
    }
    lv_label_set_text(pilot_title_, t);

    for (uint8_t b = 0; b < sf::kBandCount; ++b) {
        if (!pilot_band_btn_[b]) continue;
        lv_obj_set_style_bg_color(pilot_band_btn_[b],
            lv_color_hex(tuned && b == band ? 0x3fa9f5 : 0x23232c), 0);
    }
    for (uint8_t i = 0; i < sf::kChannelsPerBand; ++i) {
        if (!pilot_ch_btn_[i]) continue;
        lv_obj_set_style_bg_color(pilot_ch_btn_[i],
            lv_color_hex(tuned && i == ch ? 0x3fa9f5 : 0x23232c), 0);
    }

    char best[16], last[16];
    fmtLapMs(best, sizeof best, seat_best_val_[s]);
    fmtLapMs(last, sizeof last, seat_last_val_[s]);
    snprintf(t, sizeof t, "laps   %u\nbest   %s\nlast   %s",
             (unsigned)seat_laps_val_[s], best, last);
    lv_label_set_text(pilot_stats_, t);

    // Threshold row: the threshold in effect for this pilot and whether it is
    // its own (then "USE GLOBAL" offers the way back).
    if (pilot_thr_label_) {
        const uint8_t e = seat_thr_enter_[s];
        if (!e) snprintf(t, sizeof t, "THR --");
        else if (seat_thr_own_[s]) snprintf(t, sizeof t, "THR %u own", (unsigned)e);
        else snprintf(t, sizeof t, "THR %u", (unsigned)e);
        lv_label_set_text(pilot_thr_label_, t);
    }
    if (pilot_thr_reset_) {
        if (seat_thr_own_[s]) lv_obj_clear_flag(pilot_thr_reset_, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(pilot_thr_reset_, LV_OBJ_FLAG_HIDDEN);
    }
}

void LcdUI::pilotBandCb(lv_event_t* e) {
    LcdUI* ui = static_cast<LcdUI*>(lv_event_get_user_data(e));
    if (!ui) return;
    ui->applyPilotBand((uint8_t)(uintptr_t)lv_obj_get_user_data(lv_event_get_target(e)));
}

void LcdUI::pilotChannelCb(lv_event_t* e) {
    LcdUI* ui = static_cast<LcdUI*>(lv_event_get_user_data(e));
    if (!ui) return;
    ui->applyPilotChannel((uint8_t)(uintptr_t)lv_obj_get_user_data(lv_event_get_target(e)));
}

// Keep the channel number when the band changes, so R8 -> F8 with one tap.
void LcdUI::applyPilotBand(uint8_t band) {
    if (pilot_seat_ >= 8 || band >= sf::kBandCount) return;
    uint8_t b = 0, ch = 0;
    if (seat_mhz_val_[pilot_seat_]) sf::mhzToBandChannel(seat_mhz_val_[pilot_seat_], b, ch);
    const uint16_t mhz = sf::kBandTable[band][ch];
    if (_seatApplyCallback) _seatApplyCallback(pilot_seat_, mhz);
    seat_mhz_val_[pilot_seat_] = mhz;
    log_fmt("LCD: P%u -> %s%u %u MHz\n", pilot_seat_ + 1, sf::bandName(band),
            (unsigned)(ch + 1), mhz);
    refreshPilotScreen();
}

void LcdUI::applyPilotChannel(uint8_t channel) {
    if (pilot_seat_ >= 8 || channel >= sf::kChannelsPerBand) return;
    uint8_t b = 0, ch = 0;
    if (seat_mhz_val_[pilot_seat_]) sf::mhzToBandChannel(seat_mhz_val_[pilot_seat_], b, ch);
    const uint16_t mhz = sf::kBandTable[b][channel];
    if (_seatApplyCallback) _seatApplyCallback(pilot_seat_, mhz);
    seat_mhz_val_[pilot_seat_] = mhz;
    log_fmt("LCD: P%u -> %s%u %u MHz\n", pilot_seat_ + 1, sf::bandName(b),
            (unsigned)(channel + 1), mhz);
    refreshPilotScreen();
}

void LcdUI::pilotGridCb(lv_event_t* e) {
    LcdUI* ui = static_cast<LcdUI*>(lv_event_get_user_data(e));
    if (ui) ui->showSeatsScreen();
}

void LcdUI::pilotTimerCb(lv_event_t* e) {
    LcdUI* ui = static_cast<LcdUI*>(lv_event_get_user_data(e));
    if (ui) ui->showMainScreen();
}

void LcdUI::createSeatsScreen() {
    seats_screen_ = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(seats_screen_, lv_color_hex(0x000000), 0);
    lv_obj_set_style_pad_all(seats_screen_, 0, 0);
    lv_obj_clear_flag(seats_screen_, LV_OBJ_FLAG_SCROLLABLE);

    for (int i = 0; i < 8; ++i) {
        const int col = i % 2;
        const int row = i / 2;

        lv_obj_t* tile = lv_obj_create(seats_screen_);
        lv_obj_set_size(tile, 112, 72);
        lv_obj_set_pos(tile, 4 + col * 116, 18 + row * 76);   // below the header
        lv_obj_set_style_bg_color(tile, lv_color_hex(0x16161c), 0);
        lv_obj_set_style_border_width(tile, 1, 0);
        lv_obj_set_style_border_color(tile, lv_color_hex(0x2c2c36), 0);
        lv_obj_set_style_radius(tile, 6, 0);
        lv_obj_set_style_pad_all(tile, 0, 0);
        lv_obj_clear_flag(tile, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
        // PRESSED/RELEASED rather than CLICKED/LONG_PRESSED: the hold is timed
        // here, so the gesture does not depend on LVGL's long-press timer.
        lv_obj_add_event_cb(tile, tileEventCb, LV_EVENT_PRESSED, this);
        lv_obj_add_event_cb(tile, tileEventCb, LV_EVENT_RELEASED, this);
        tiles_[i] = tile;

        lv_obj_t* rssi = lv_label_create(tile);
        lv_label_set_text(rssi, "0");
        lv_obj_set_style_text_font(rssi, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(rssi, lv_color_hex(0xffffff), 0);
        lv_obj_align(rssi, LV_ALIGN_TOP_LEFT, 7, 4);
        seat_rssi_[i] = rssi;

        lv_obj_t* bar = lv_bar_create(tile);
        lv_obj_set_size(bar, 98, 5);
        lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 30);
        lv_bar_set_range(bar, 0, 255);
        lv_bar_set_value(bar, 0, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(bar, lv_color_hex(0x26262e), LV_PART_MAIN);
        lv_obj_set_style_bg_color(bar, lv_color_hex(0x35d07f), LV_PART_INDICATOR);
        lv_obj_set_style_radius(bar, 3, LV_PART_MAIN);
        lv_obj_set_style_radius(bar, 3, LV_PART_INDICATOR);
        // A bar is clickable by default: a tap that landed on the 5 px strip
        // hit the bar, its bubbled event carried target = bar, and
        // tileEventCb's tiles_[i] == target match found nothing, so the tap
        // was silently dropped. Let the tile own every touch on its area.
        lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE);
        seat_bar_[i] = bar;

        lv_obj_t* meta = lv_label_create(tile);
        lv_label_set_text_fmt(meta, "P%d", i + 1);
        lv_obj_set_style_text_font(meta, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_color(meta, lv_color_hex(0x7f8691), 0);
        lv_obj_align(meta, LV_ALIGN_BOTTOM_LEFT, 7, -5);
        seat_laps_[i] = meta;
    }
    addHeader(seats_screen_);
    // After the tiles exist: the tracker flags every child it has to bubble.
    attachPageSwipe(seats_screen_);
    layoutSeatTiles(_seat_count);
    setSelectedSeat(seat_selected_);
}

void LcdUI::updateSeats(const uint8_t* rssi, const uint16_t* laps,
                        const uint16_t* mhz, const uint16_t* lap_times,
                        const uint16_t* best_times, uint8_t count) {
    _seat_count = count;
    // The settings stepper and the "NP" grid button both name the count.
    if (pilot_count_label_ && pilot_label_shown_ != count) {
        pilot_label_shown_ = count;
        lv_label_set_text_fmt(pilot_count_label_, "%u", (unsigned)count);
    }
    // Reflow the tiles whenever the count differs from what is laid out: a
    // stepper tap moves _seat_count ahead of this pass, so compare against
    // the layout's own record rather than the previous count.
    if (tile_layout_count_ != count) layoutSeatTiles(count);
    if (count <= 1) {
        if (lbl_edit_) lv_obj_add_flag(lbl_edit_, LV_OBJ_FLAG_HIDDEN);
        // With one pilot the grid page is skipped: the timer is both the first
        // and the last stop before config, so leave the grid for the timer.
        if (seats_screen_ && lv_scr_act() == seats_screen_ && main_screen_) {
            _page = PAGE_TIMER;
            _repaint_pending_ = true;
            lv_scr_load(main_screen_);
        }
        return;
    }

    // Which pilot the settings screens act on. Without this the timer screen
    // gives no clue, and an edit on the wrong pilot is silent. The label is
    // created in createUI() (below the header in z-order); here it is just
    // made visible with the current pilot.
    if (lbl_edit_) {
        lv_obj_clear_flag(lbl_edit_, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text_fmt(lbl_edit_, "P%u", (unsigned)(seat_selected_ + 1));
    }
    // The timer is the default page now: no automatic jump to the grid. The
    // grid is one swipe left away (or the "3P" button) and tapping a tile
    // selects that pilot and opens its screen.
    if (pilot_screen_ && lv_scr_act() == pilot_screen_) {
        // The pilot screen paints from these caches, and the loop further
        // down only fills them while the grid is on screen - so a band or
        // channel change reached the node and the panel kept showing the
        // old frequency, which read as "the buttons do nothing".
        for (uint8_t i = 0; i < count && i < 8; ++i) {
            if (mhz) seat_mhz_val_[i] = mhz[i];
            if (laps) seat_laps_val_[i] = laps[i];
            if (lap_times) seat_last_val_[i] = lap_times[i];
            if (best_times) seat_best_val_[i] = best_times[i];
        }
        refreshPilotScreen();
        return;
    }
    if (!seats_screen_ || lv_scr_act() != seats_screen_) {
        // Still track laps while the user is on another screen, so the flash is
        // not lost by the time they look back.
        if (laps) for (uint8_t i = 0; i < count && i < 8; ++i) seat_last_laps_[i] = laps[i];
        return;
    }

    const uint32_t now = hal_millis();
    if (_lastSeatsUpdate && now - _lastSeatsUpdate < 250) return;
    _lastSeatsUpdate = now;

    for (uint8_t i = 0; i < count && i < 8; ++i) {
        if (!seat_rssi_[i]) continue;
        seat_laps_val_[i] = (laps && i < count) ? laps[i] : 0;
        seat_last_val_[i] = (lap_times && i < count) ? lap_times[i] : 0;
        seat_best_val_[i] = (best_times && i < count) ? best_times[i] : 0;
        seat_mhz_val_[i] = (mhz && i < count) ? mhz[i] : 0;
        const uint8_t level = (rssi && i < count) ? rssi[i] : 0;
        const uint16_t l = (laps && i < count) ? laps[i] : 0;  // lap flash

        if (!seat_paint_valid_[i] || seat_paint_level_[i] != level) {
            seat_paint_level_[i] = level;
            lv_label_set_text_fmt(seat_rssi_[i], "%u", level);
            if (seat_bar_[i]) lv_bar_set_value(seat_bar_[i], level, LV_ANIM_OFF);
        }
        if (seat_laps_[i]) {
            const uint16_t f = (mhz && i < count) ? mhz[i] : 0;
            // The channel, not the lap time: on a 112x72 tile the best/last
            // pair ("6.09/6.48") was unreadable and changed every lap, while
            // the channel is the one thing a pilot needs at a glance.
            char text[16];
            if (f) {
                uint8_t b = 0, ch = 0;
                sf::mhzToBandChannel(f, b, ch);
                snprintf(text, sizeof(text), "%s%u", sf::bandName(b),
                         (unsigned)(ch + 1));
            } else {
                snprintf(text, sizeof(text), "P%u", i + 1);
            }
            if (!seat_paint_valid_[i] || strcmp(text, seat_paint_text_[i]) != 0) {
                strncpy(seat_paint_text_[i], text, sizeof(seat_paint_text_[i]) - 1);
                seat_paint_text_[i][sizeof(seat_paint_text_[i]) - 1] = 0;
                lv_label_set_text(seat_laps_[i], text);
            }
        }

        if (laps && i < count && l > seat_last_laps_[i]) {
            seat_last_laps_[i] = l;
            seat_flash_until_[i] = now + 700;
        }

        const bool flashing = seat_flash_until_[i] && now < seat_flash_until_[i];
        const uint8_t border = flashing ? 2 : (i == seat_selected_ ? 1 : 0);
        if (tiles_[i] && (!seat_paint_valid_[i] || seat_paint_border_[i] != border)) {
            seat_paint_border_[i] = border;
            lv_obj_set_style_border_color(
                tiles_[i],
                lv_color_hex(border == 2 ? 0x35d07f : (border == 1 ? 0x3fa9f5 : 0x2c2c36)), 0);
            lv_obj_set_style_border_width(tiles_[i], border ? 2 : 1, 0);
            lv_obj_set_style_text_color(seat_rssi_[i],
                                        i < count ? lv_color_hex(0xffffff) : lv_color_hex(0x3a3a44), 0);
        }
        seat_paint_valid_[i] = true;
    }
}


#endif // ENABLE_LCD_UI
