#include <nvs_flash.h>

#include "config/config.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "link/sf_link.h"
#include "platform/hal.h"
#include "session/session.h"
#include "settings/settings.h"
#include "standalone_mode.h"

namespace {

// SfLink and Session register themselves as the globals the web and the LCD
// resolve through (sflink_global / session_global).
SfLink c5link;
Session session;
StandaloneMode standalone;

#if ENABLE_POWER_BUTTON
// Long press = deep sleep; the same button (active LOW) wakes the board.
void checkPowerButton() {
  static uint32_t pressed_at = 0;
  static bool pressed = false;

  if (hal_gpio_read(POWER_BUTTON_PIN) != 0) {
    pressed = false;
    return;
  }
  const uint32_t now = hal_millis();
  if (!pressed) {
    pressed = true;
    pressed_at = now;
    return;
  }
  if (now - pressed_at < POWER_BUTTON_LONG_PRESS_MS) return;

  log_line("Power button held - entering deep sleep, press it to wake up");
  hal_delay_ms(100);  // let the serial output drain
#if ENABLE_LCD_UI
  hal_gpio_write(LCD_BACKLIGHT, 0);
#endif
  esp_deep_sleep_start();
}
#endif

void setup() {
  hal_delay_ms(200);
  log_fmt("StarForge %s\n", SF_FW_VERSION);

  // NVS first: Wi-Fi calibration and every setting live there. Re-initialise it
  // when it was erased (a full chip erase) or written by another layout.
  const esp_err_t nvs = nvs_flash_init();
  if (nvs == ESP_ERR_NVS_NO_FREE_PAGES || nvs == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    nvs_flash_erase();
    nvs_flash_init();
  }

  log_line("\n=== BOARD CONFIGURATION ===");
  log_line("Board: " BOARD_NAME);
  log_fmt("Receiver: C5 daughterboard, link TX=%d RX=%d reset=%d boot=%d\n",
          C5_LINK_TX_PIN, C5_LINK_RX_PIN, C5_RESET_PIN, C5_BOOT_PIN);
  log_line("===========================\n");
  hal_delay_ms(1000);  // Give everything time to start up

#if ENABLE_POWER_BUTTON
  hal_gpio_input_pullup(POWER_BUTTON_PIN);
  esp_sleep_enable_ext0_wakeup((gpio_num_t)POWER_BUTTON_PIN, 0);
#endif

  // Settings, then the seat layer that reads them (it is what the web and the
  // LCD resolve), then the link that feeds it, then the Wi-Fi/web/LCD stack.
  settings::load();
  session.begin();
  c5link.begin();
  standalone.begin();

  // Logged here, not at the top of setup(): the logger is not up yet during
  // early init, so an earlier call is silently dropped.
  // 4=panic, 6=task WDT, 9=brownout, 12=SW reset.
  log_fmt("boot: reset reason %d\n", (int)esp_reset_reason());
}

void loop() {
#if ENABLE_POWER_BUTTON
  checkPowerButton();
#endif
  c5link.poll();
  session.update();
  standalone.process();

  // One tick per pass. Nothing here needs more than that: laps are timed on the
  // daughterboard's clock, its bytes are read by their own task, and the
  // consumers run at 20 and 10 Hz. Spinning instead kept a whole core busy next
  // to the Wi-Fi, web and LCD tasks.
  hal_delay_ms(10);
}

}  // namespace

extern "C" void app_main(void) {
  setup();
  while (true) loop();
}
