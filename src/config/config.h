#ifndef CONFIG_H
#define CONFIG_H

#define SF_FW_VERSION "4.0.0-alpha.1"

// StarForgeOS 4.x is the C5 daughterboard timer: an ESP32-S3 host board feeding
// a link from an ESP32-C5 running starforge-legacy, up to 8 seats. The RX5808 /
// NovaCore SPI path (and every board that only hosted it) was removed at 4.0.0;
// v3.2.0 on the release/3.2 branch is the last build for an RX5808.
//
// This is the one supported board.
#if !defined(BOARD_ESP32_S3_TOUCH)
#error "StarForgeOS 4.x builds only for the Waveshare ESP32-S3-Touch-LCD-2 (BOARD_ESP32_S3_TOUCH) with a C5 daughterboard"
#endif

// C5 daughterboard link. UART1 remapped to GPIO43/44 (the pins the S3's UART0
// would otherwise use); the console therefore lives on USB Serial/JTAG.
// See docs/DAUGHTERBOARD_PROTOCOL.md.
#define C5_LINK_TX_PIN      43    // host TX -> C5 RX (D4 / GPIO23)
#define C5_LINK_RX_PIN      44    // host RX <- C5 TX (D5 / GPIO24)
#define C5_LINK_BAUD        921600

// --- LCD / touch (Waveshare ESP32-S3-Touch-LCD-2: ST7789T3 240x320, CST816D) --
// Display uses: 1 (BL), 38 (MOSI), 39 (SCLK), 40 (MISO), 42 (DC), 45 (CS)
// Touch I2C uses: 47 (SCL), 48 (SDA)
#define LCD_I2C_SDA         48
#define LCD_I2C_SCL         47
#define LCD_TOUCH_RST       -1    // not used
#define LCD_TOUCH_INT       -1    // not used
#define LCD_BACKLIGHT       1

#define ENABLE_LCD_UI       1
#define LCD_PRIORITY        1     // below the link and the web server

// --- Battery (onboard 3:1 divider on GPIO5) ---------------------------------
#ifndef ENABLE_BATTERY_MONITOR
#define ENABLE_BATTERY_MONITOR 1
#endif
#if ENABLE_BATTERY_MONITOR
#define BATTERY_ADC_PIN             5     // GPIO5 (ADC1_CH4)
#define BATTERY_VOLTAGE_DIVIDER     3.0
#define BATTERY_ADC_CALIBRATION     1.0
#define BATTERY_MIN_VOLTAGE         3.0   // 1S LiPo empty
#define BATTERY_MAX_VOLTAGE         4.2   // 1S LiPo full
#define BATTERY_SAMPLES             10
#endif

// --- Power button (GPIO0 boot button, long press = deep sleep) ---------------
#ifndef ENABLE_POWER_BUTTON
#define ENABLE_POWER_BUTTON         1
#endif
#if ENABLE_POWER_BUTTON
#define POWER_BUTTON_PIN            0
#define POWER_BUTTON_LONG_PRESS_MS  3000
#endif

// The S3 has no DAC and this board has no amplifier: no device-side audio.
// (The page still speaks lap times through the browser.)
#define ENABLE_AUDIO        0
#define AUDIO_DAC_PIN       -1

// --- Timing ------------------------------------------------------------------
// Pass thresholds pushed to the node. These are starting values only: this
// receiver's idle floor sits around 118, so POST /api/calibrate derives the
// pair that is actually used (src/web/calibration.h).
#define ENTER_RSSI          120
#define EXIT_RSSI           100
#define MIN_LAP_TIME_MS     3000   // bounce guard between crossings; a shorter one is not a lap

#define MAX_LAPS_STORED     50     // rows per export / /api/laps

// RSSI history for the export trace: the selected seat's smoothed level, one
// sample per Session update (20 Hz). 10 000 samples = ~8 minutes, heap-allocated
// by Session::beginHistory() after Wi-Fi is up.
#define RSSI_HISTORY_ENABLED 1
#define RSSI_HISTORY_SIZE   10000

// --- Wi-Fi / web -------------------------------------------------------------
#define WIFI_AP_SSID_PREFIX "SFOS"
#define WIFI_AP_PASSWORD    ""     // open network
#define WEB_SERVER_PORT     80
#define MDNS_HOSTNAME       "sfos" // http://sfos.local

// --- Debug -------------------------------------------------------------------
#define DEBUG_SERIAL        0
#define DEBUG_TIMING        0

#if DEBUG_SERIAL
  #define DEBUG_PRINT(x)    log_raw(x)
  #define DEBUG_PRINTLN(x)  log_line(x)
#else
  #define DEBUG_PRINT(x)
  #define DEBUG_PRINTLN(x)
#endif

#endif // CONFIG_H
