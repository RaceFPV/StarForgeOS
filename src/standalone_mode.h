#ifndef STANDALONE_MODE_H
#define STANDALONE_MODE_H

#include "platform/hal.h"
#include "config/config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Forward declarations
class SettingsManager;
class WiFiManager;
class WebServerManager;

#if ENABLE_BATTERY_MONITOR
class BatteryMonitor;
#endif

// What the web just did to the race (declared here, defined in web_server.h);
// the LCD is owned here, so the server reports back through a callback.
enum class WebRaceEvent : uint8_t;

#if ENABLE_LCD_UI
#include "ui/lcd_ui.h"
#endif

class StandaloneMode {
public:
    StandaloneMode();
    void begin();
    void process();

private:
    // Module managers (using composition)
    SettingsManager* _settingsManager;
    WiFiManager* _wifiManager;
    WebServerManager* _webServer;

#if ENABLE_BATTERY_MONITOR
    // Battery monitoring - may be nullptr if BATTERY_ADC_PIN is not defined
    BatteryMonitor* _batteryMonitor;
#endif

#if ENABLE_LCD_UI
    // LCD UI
    LcdUI* _lcdUI;
    TaskHandle_t _lcdTaskHandle;
    // user_prefs::pilotRevision() when the boot welcome was shown; a later
    // write (the web page changing the count) dismisses the welcome.
    uint32_t _welcomeRev = 0;

    // LCD button callbacks (called from the LCD task)
    static void lcdStartCallback();
    static void lcdStopCallback();
    static void lcdClearCallback();
    // Web-initiated race actions -> keep the touchscreen in step.
    static void lcdRaceStateCallback(WebRaceEvent ev);
    // Threshold +/- on the timer screen (selected seat's pair).
    static void lcdThresholdCallback(uint8_t enter);
    static StandaloneMode* _lcdInstance;  // For static callbacks
#endif
};

#endif // STANDALONE_MODE_H
