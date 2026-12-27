#ifndef CONFIG_GLOBALS_H
#define CONFIG_GLOBALS_H

#include "platform/hal.h"
#include "config.h"

// Board pin variables, defined in main.cpp from the config.h defaults.
#if ENABLE_POWER_BUTTON
extern uint8_t g_power_button_pin;
#endif

#if ENABLE_BATTERY_MONITOR
extern uint8_t g_battery_adc_pin;
#endif

#if defined(USB_DETECT_PIN)
extern uint8_t g_usb_detect_pin;
#endif

#if ENABLE_LCD_UI
extern int8_t g_lcd_i2c_sda;
extern int8_t g_lcd_i2c_scl;
extern int8_t g_lcd_backlight;
#endif

#endif // CONFIG_GLOBALS_H
