#include "esp_system.h"
#include "platform/hal.h"
#include "config/config.h"
#include "config/config_globals.h"
#include "link/sf_link.h"
#include "session/session.h"
#include "settings/user_prefs.h"
#include "standalone_mode.h"
#include <nvs_flash.h>
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#pragma message "BUILD: StarForgeOS 4.x - C5 daughterboard host"

// Board pins, from the config.h defaults.
#if ENABLE_POWER_BUTTON
uint8_t g_power_button_pin = POWER_BUTTON_PIN;
#endif

#if ENABLE_BATTERY_MONITOR
uint8_t g_battery_adc_pin = BATTERY_ADC_PIN;
#endif

#if defined(USB_DETECT_PIN)
uint8_t g_usb_detect_pin = USB_DETECT_PIN;
#endif

#if ENABLE_LCD_UI
int8_t g_lcd_i2c_sda = LCD_I2C_SDA;
int8_t g_lcd_i2c_scl = LCD_I2C_SCL;
int8_t g_lcd_backlight = LCD_BACKLIGHT;
#endif

// Global objects. SfLink and Session register themselves as the globals the
// web and the LCD resolve through (sflink_global / session_global).
static SfLink c5link;
static Session session;
StandaloneMode standalone;

#if ENABLE_POWER_BUTTON
// Power button state tracking
unsigned long power_button_press_start = 0;
bool power_button_pressed = false;
bool deep_sleep_initiated = false;
#endif

// Function declarations
void initializeMode();

#if ENABLE_POWER_BUTTON
void checkPowerButton();
void enterDeepSleep();
#endif

void setup() {
  hal_delay_ms(200);
  log_fmt("StarForge %s\n", SF_FW_VERSION);

  // Initialize NVS (Non-Volatile Storage) early: WiFi calibration, settings.
  // If NVS was erased (e.g., by full chip erase), re-initialize it.
  esp_err_t nvs_ret = nvs_flash_init();
  if (nvs_ret == ESP_ERR_NVS_NO_FREE_PAGES || nvs_ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    nvs_flash_erase();
    nvs_ret = nvs_flash_init();
  }

  log_line("\n=== BOARD CONFIGURATION ===");
#if defined(BOARD_ESP32_S3_TOUCH)
  log_line("Board: Waveshare ESP32-S3-Touch-LCD-2");
#elif defined(BOARD_JC2432W328C)
  log_line("Board: JC2432W328C");
#elif defined(BOARD_T_ENERGY)
  log_line("Board: LilyGo T-Energy (ESP32-S3)");
#elif defined(CONFIG_IDF_TARGET_ESP32C6)
  log_line("Board: ESP32-C6");
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
  log_line("Board: ESP32-C3");
#else
  log_line("Board: Generic ESP32");
#endif
  log_fmt("Receiver: C5 daughterboard, link TX=%d RX=%d reset=%d boot=%d\n",
          C5_LINK_TX_PIN, C5_LINK_RX_PIN, C5_RESET_PIN, C5_BOOT_PIN);
#if ENABLE_LCD_UI
  log_fmt("LCD Backlight Pin: %d\n", LCD_BACKLIGHT);
  log_fmt("LCD I2C SDA: %d, SCL: %d\n", LCD_I2C_SDA, LCD_I2C_SCL);
#endif
  log_line("===========================\n");

  hal_delay_ms(1000);  // Give everything time to start up
  log_line("");
  log_line("=== StarForge ESP32 Timer ===");
  log_line("");
  log_line("Mode: WIFI");

#if ENABLE_POWER_BUTTON
  hal_gpio_input_pullup(g_power_button_pin);

  // Configure deep sleep wake-up on power button press (active LOW)
  esp_sleep_enable_ext0_wakeup((gpio_num_t)g_power_button_pin, 0);  // Wake when pin goes LOW

  log_fmt("Power button enabled on GPIO%d (long press = sleep)\n", g_power_button_pin);
#endif

  // The seat layer first (it is what the web and the LCD resolve), then the
  // link that feeds it, then the Wi-Fi/web/LCD stack. The pilot count is a
  // stored preference the seat layer reads in begin(), so load the prefs first
  // (StandaloneMode's own load() later is a harmless re-read).
  user_prefs::load();
  session.begin();
  c5link.begin();
  initializeMode();

  // Logged here, not at the top of setup(): the logger is not up yet during
  // early init, so an earlier call is silently dropped.
  // 4=panic, 6=task WDT, 9=brownout, 12=SW reset.
  log_fmt("boot: reset reason %d\n", (int)esp_reset_reason());
  log_line("C5 link started");
}

void loop() {
#if ENABLE_POWER_BUTTON
  // Check power button first (highest priority)
  checkPowerButton();
#endif

  c5link.poll();
  session.update();
  standalone.process();
  taskYIELD();

  // The loop never blocks, so the idle task never runs and the task watchdog
  // fires every few seconds printing a backtrace that looks like a crash.
  // One tick every 50 iterations is ~2% of a millisecond-scale loop.
  static uint32_t spin = 0;
  if (++spin % 50u == 0u) vTaskDelay(1);
}

void initializeMode() {
  log_line("=== WIFI MODE ACTIVE ===");
  standalone.begin();
  log_line("");
}

#if ENABLE_POWER_BUTTON
// Check power button state and handle long press for deep sleep
void checkPowerButton() {
  bool button_state = hal_gpio_read(g_power_button_pin);

  // Button pressed (active LOW)
  if (button_state == 0) {
    if (!power_button_pressed) {
      // Button just pressed - start timing
      power_button_press_start = hal_millis();
      power_button_pressed = true;
      deep_sleep_initiated = false;
    } else {
      // Button held down - check duration
      unsigned long press_duration = hal_millis() - power_button_press_start;

      if (press_duration >= POWER_BUTTON_LONG_PRESS_MS && !deep_sleep_initiated) {
        // Long press detected - enter deep sleep
        deep_sleep_initiated = true;
        log_line("Power button long press detected - entering deep sleep...");
        log_line("Press power button to wake up");
        hal_delay_ms(100);  // Let serial output complete
        enterDeepSleep();
      }
    }
  } else {
    // Button released
    if (power_button_pressed) {
      unsigned long press_duration = hal_millis() - power_button_press_start;

      if (press_duration < POWER_BUTTON_LONG_PRESS_MS && press_duration > 50) {
        log_fmt("Power button short press (%lu ms) - ignored\n", press_duration);
      }

      power_button_pressed = false;
      deep_sleep_initiated = false;
    }
  }
}

// Enter deep sleep mode
void enterDeepSleep() {
#if ENABLE_LCD_UI
  // Turn off backlight to save power
  hal_gpio_write(g_lcd_backlight, 0);
#endif

  fflush(stdout);

  // The esp_sleep_enable_ext0_wakeup() was already configured in setup()
  esp_deep_sleep_start();
}
#endif

extern "C" void app_main(void) {
  setup();
  while (true) {
    loop();
  }
}
