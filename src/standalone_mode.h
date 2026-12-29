#pragma once

#include "config/config.h"
#include "web/web_server.h"

#if ENABLE_BATTERY_MONITOR
#include "hardware/battery_monitor.h"
#endif
#if ENABLE_LCD_UI
#include "ui/lcd_ui.h"
#endif

// Wi-Fi, web server, battery and touchscreen: everything around the Session.
// It holds no race state of its own - the LCD is fed from Session and settings
// ten times a second, and its buttons write back to the same two places the web
// API writes to, so neither UI has to be told what the other one did.
class StandaloneMode {
public:
    void begin();
    void process();  // main loop

private:
    void updateBattery();

    WebServerManager web_;
#if ENABLE_BATTERY_MONITOR
    BatteryMonitor battery_;
#endif

#if ENABLE_LCD_UI
    void beginLcd();
    void updateLcd();

    LcdUI* lcd_ = nullptr;     // stays null when the panel did not come up
    // settings::pilotRevision() when the boot welcome was shown; a later write
    // (the web page changing the count) dismisses the welcome.
    uint32_t welcome_rev_ = 0;
#endif
};
