#ifndef CONFIG_H
#define CONFIG_H

#define SF_FW_VERSION "4.0.0-alpha.6"

// StarForgeOS 4.x is the C5 daughterboard line. Every host board keeps the pin
// map it had in 3.x minus the RX5808 SPI pins (they are gone with the SPI
// path), and gains a C5 link UART plus two control lines:
//
//   C5_LINK_TX_PIN / C5_LINK_RX_PIN  UART to the daughterboard (starforge-legacy)
//   C5_RESET_PIN                     -> C5 EN  (pull low = reset the C5)
//   C5_BOOT_PIN                      -> C5 IO9 (pull low at reset = serial bootloader)
//
// The control lines are what let the host put the C5 into its ROM bootloader
// and flash it over the link UART - the daughterboard needs no USB of its own.
// Each pair below is free of every other task on that board.
//
// Boards: esp32-s3-touch, jc2432w328c (CYD), esp32-s3-t-energy, esp32-s3
// (devkit), esp32dev, esp32-c6, esp32-c3.
// Dropped at 4.0: esp32-s2, esp32dev-2mb, and the C3 variants that were only
// ever distinct for a status LED / OLED (nuclearcounter, c3-zero, c3-supermini).

// This file is what a board or a build can change. Product-wide limits (seats,
// frequency range, countdown choices) are in limits.h, what the user changes at
// run time is in settings/settings.h, and the ESP-IDF side (Wi-Fi buffers, TCP
// windows) is in sdkconfig.defaults.

// Hardware pin definitions - board-specific.
// BOARD_NAME is printed on the boot banner; the web flasher's "Detect board"
// matches on it (flash_web/index.html, BANNER_BOARDS).
#if defined(CONFIG_IDF_TARGET_ESP32C6)
    // ESP32-C6 (WiFi 6, single-core RISC-V)
    #define BOARD_NAME          "ESP32-C6"
    #define RSSI_HISTORY_SIZE   4000
    // C5 link: ex-RX5808 CLK/DATA pins are the UART; ex-RSSI/SEL the controls.
    #define C5_LINK_TX_PIN      6
    #define C5_LINK_RX_PIN      7
    #define C5_RESET_PIN        4
    #define C5_BOOT_PIN         5
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
    // ESP32-C3 (generic target: SuperMini, C3 DevKit, ...)
    #define BOARD_NAME          "ESP32-C3"
    #define RSSI_HISTORY_SIZE   4000
    #define C5_LINK_TX_PIN      6
    #define C5_LINK_RX_PIN      7
    #define C5_RESET_PIN        4
    #define C5_BOOT_PIN         3
#elif defined(BOARD_ESP32_S3_TOUCH)
    // Waveshare ESP32-S3-Touch-LCD-2 (2" ST7789T3 240x320, CST816D touch)
    // Display: 1 (BL), 38 (MOSI), 39 (SCLK), 40 (MISO), 42 (DC), 45 (CS)
    // Touch I2C: 47 (SCL), 48 (SDA)
    #define BOARD_NAME          "Waveshare ESP32-S3-Touch-LCD-2"
    #define POWER_BUTTON_PIN    0     // boot button (long press = deep sleep)
    #define RSSI_HISTORY_SIZE   10000
    // The C5 wiring that exists today: host UART0 pins 43/44 -> XIAO D4/D5.
    #define C5_LINK_TX_PIN      43
    #define C5_LINK_RX_PIN      44
    #define C5_RESET_PIN        17    // ex-RX5808 DATA
    #define C5_BOOT_PIN         18    // ex-RX5808 CLK
#elif defined(BOARD_JC2432W328C)
    // JC2432W328C (CYD) - ESP32-D0WD-V3, ST7789 240x320, CST820 touch
    // Broken-out GPIOs: 35, 22, 21, 16, 4, 17 (35 is input-only -> never a control)
    #define BOARD_NAME          "JC2432W328C"
    #define USB_DETECT_PIN      22
    #define RSSI_HISTORY_SIZE   4000
    #define C5_LINK_TX_PIN      16
    #define C5_LINK_RX_PIN      17
    #define C5_RESET_PIN        4
    #define C5_BOOT_PIN         21    // shares the (unused) touch INT line
#elif defined(BOARD_T_ENERGY)
    // LilyGo T-Energy (ESP32-S3 with built-in battery)
    // Available GPIOs: 1-21, 35-48 (avoid 43-46 if using USB/JTAG)
    #define BOARD_NAME          "LilyGo T-Energy (ESP32-S3)"
    #define BATTERY_ADC_PIN             3
    #define BATTERY_VOLTAGE_DIVIDER     2.0
    #define BATTERY_ADC_CALIBRATION     1.0
    #define BATTERY_ADC_OFFSET          2
    #define BATTERY_MIN_VOLTAGE         3.0
    #define BATTERY_MAX_VOLTAGE         4.2
    #define BATTERY_SAMPLES             10
    #define ENABLE_BATTERY_MONITOR      1
    #define ENABLE_POWER_BUTTON         0
    #define RSSI_HISTORY_SIZE           8000
    #define C5_LINK_TX_PIN              5
    #define C5_LINK_RX_PIN              6
    #define C5_RESET_PIN                7
    #define C5_BOOT_PIN                 4
#elif defined(BOARD_ESP32_S3_DEVKITC)
    // ESP32-S3-DevKitC-1
    #define BOARD_NAME          "ESP32-S3-DevKitC-1"
    #define RSSI_HISTORY_SIZE   8000
    #define C5_LINK_TX_PIN      11
    #define C5_LINK_RX_PIN      12
    #define C5_RESET_PIN        10
    #define C5_BOOT_PIN         4
#else
    // Generic ESP32 DevKit / ESP32-WROOM-32 (esp32dev)
    #define BOARD_NAME          "Generic ESP32"
    #define RSSI_HISTORY_SIZE   4000
    #define C5_LINK_TX_PIN      23
    #define C5_LINK_RX_PIN      18
    #define C5_RESET_PIN        5
    #define C5_BOOT_PIN         4
#endif

// Timing / thresholds
#define ENTER_RSSI          120   // pass thresholds pushed to the node; calibrate derives its own
#define EXIT_RSSI           100
#define MIN_LAP_TIME_MS     3000  // bounce guard between crossings; a shorter one is not a lap
#define MAX_LAPS_STORED     50

// Wi-Fi access point
#define WIFI_AP_SSID_PREFIX "SFOS"
#define WIFI_AP_PASSWORD    ""    // 8-63 chars = WPA2-PSK; empty = open AP
#define WIFI_AP_CHANNEL     1
#define WIFI_AP_MAX_CLIENTS 4
#define WIFI_AP_IDLE_SEC    120   // free the slot of a phone that walked away (IDF default 300)
#define WIFI_AP_START_MS    3000  // give up waiting for the AP to come up

// Web server. One task serves every client, so one stalled phone holds up all
// the others for as long as these timeouts allow.
#define WEB_SERVER_PORT     80
#define MDNS_HOSTNAME       "sfos"
#define WEB_RECV_TIMEOUT_S  5
#define WEB_SEND_TIMEOUT_S  5
#define WEB_TASK_STACK      8192
#define WEB_BUFFER_SIZE     4096  // response buffer; longer bodies stream through it

// LCD UI
#ifndef ENABLE_LCD_UI
    #if defined(BOARD_JC2432W328C) || defined(BOARD_ESP32_S3_TOUCH)
        #define ENABLE_LCD_UI   1
    #else
        #define ENABLE_LCD_UI   0
    #endif
#endif

#if ENABLE_LCD_UI
    #define LCD_PRIORITY    1     // below the link and the web server

    #if defined(BOARD_ESP32_S3_TOUCH)
        #define LCD_I2C_SDA         48
        #define LCD_I2C_SCL         47
        #define LCD_TOUCH_RST       -1
        #define LCD_TOUCH_INT       -1
        #define LCD_BACKLIGHT       1
        // Panel SPI pins (esp_lcd ST7789) - were hardcoded in lcd_ui.cpp.
        #define LCD_PANEL_MOSI      38
        #define LCD_PANEL_MISO      40
        #define LCD_PANEL_SCLK      39
        #define LCD_PANEL_CS        45
        #define LCD_PANEL_DC        42
        #define LCD_PANEL_RST       -1
        #define LCD_PANEL_HZ        80000000
        #define LCD_PANEL_INVERT    1
        #if !defined(ENABLE_BATTERY_MONITOR)
            #define ENABLE_BATTERY_MONITOR      1
        #endif
        #if ENABLE_BATTERY_MONITOR
            #define BATTERY_ADC_PIN             5     // GPIO5 (ADC1_CH4), onboard 3:1 divider
            #define BATTERY_VOLTAGE_DIVIDER     3.0
            #define BATTERY_ADC_CALIBRATION     1.0
            #define BATTERY_MIN_VOLTAGE         3.0
            #define BATTERY_MAX_VOLTAGE         4.2
            #define BATTERY_SAMPLES             10
        #endif
        #if !defined(ENABLE_POWER_BUTTON)
            #define ENABLE_POWER_BUTTON         1
        #endif
        #if ENABLE_POWER_BUTTON
            #define POWER_BUTTON_LONG_PRESS_MS  3000
        #endif
    #elif defined(BOARD_JC2432W328C)
        #define LCD_I2C_SDA         33
        #define LCD_I2C_SCL         32
        #define LCD_TOUCH_RST       25
        #define LCD_TOUCH_INT       -1    // GPIO21 is the touch INT pad; it is C5_BOOT now
        #define LCD_BACKLIGHT       27
        #define LCD_PANEL_MOSI      13
        #define LCD_PANEL_MISO      12
        #define LCD_PANEL_SCLK      14
        #define LCD_PANEL_CS        15
        #define LCD_PANEL_DC        2
        #define LCD_PANEL_RST       -1
        #define LCD_PANEL_HZ        40000000
        #define LCD_PANEL_INVERT    0
        #if !defined(ENABLE_BATTERY_MONITOR)
            #define ENABLE_BATTERY_MONITOR      1
        #endif
        #if ENABLE_BATTERY_MONITOR
            #define BATTERY_ADC_PIN             34    // external 2:1 divider
            #define BATTERY_VOLTAGE_DIVIDER     2.0
            #define BATTERY_ADC_CALIBRATION     1.0
            #define BATTERY_MIN_VOLTAGE         3.0
            #define BATTERY_MAX_VOLTAGE         4.2
            #define BATTERY_SAMPLES             10
        #endif
        #define USB_DETECT_SAMPLES    10
    #endif
#endif

// Feature defaults, AFTER the board sections: the per-board blocks above use
// `#if !defined(...)` to switch a feature on, so nothing may pre-define them
// to 0 up top - that silently disabled the battery monitor and power button on
// the S3-touch and the CYD.
#ifndef ENABLE_BATTERY_MONITOR
#define ENABLE_BATTERY_MONITOR 0
#endif
#ifndef ENABLE_POWER_BUTTON
#define ENABLE_POWER_BUTTON 0
#endif
#if defined(ENABLE_BATTERY_MONITOR) && ENABLE_BATTERY_MONITOR
    #ifndef BATTERY_VOLTAGE_DIVIDER
        #define BATTERY_VOLTAGE_DIVIDER     2.0
    #endif
    #ifndef BATTERY_ADC_CALIBRATION
        #define BATTERY_ADC_CALIBRATION     1.0
    #endif
    #ifndef BATTERY_MIN_VOLTAGE
        #define BATTERY_MIN_VOLTAGE         3.0
    #endif
    #ifndef BATTERY_MAX_VOLTAGE
        #define BATTERY_MAX_VOLTAGE         4.2
    #endif
    #ifndef BATTERY_SAMPLES
        #define BATTERY_SAMPLES             10
    #endif
#endif

// RSSI history for the export trace: the selected seat's smoothed level, one
// sample per Session update (20 Hz). Heap-allocated by Session::beginHistory()
// after Wi-Fi is up; the per-board size above keeps C3/C6/ESP32 honest.
#ifndef RSSI_HISTORY_SIZE
#define RSSI_HISTORY_SIZE   4000
#endif

// Defaults for anything a board did not define (sf_link reads these)
#ifndef C5_LINK_BAUD
#define C5_LINK_BAUD        921600
#endif

#endif // CONFIG_H
