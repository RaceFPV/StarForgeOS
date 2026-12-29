#ifndef LCD_UI_H
#define LCD_UI_H

#include "../config/config.h"

#if ENABLE_LCD_UI

#include "platform/hal.h"
#include <lvgl.h>
#include <mutex>

// Forward declaration of CST820 class
class CST820;

class LcdUI {
public:
    LcdUI();
    ~LcdUI();
    
    // Initialize LCD and LVGL
    bool begin();
    
    // LVGL is not thread-safe. The UI task holds this for each uiTick(); any
    // other task must hold it around every call below once the task is running.
    // Callbacks fire with it already held - do not take it there.
    std::mutex& mutex() { return mutex_; }

    // Update UI with current state (called by standalone mode)
    void updateRSSI(uint8_t rssi);
    void updateLapCount(uint16_t laps);
    void updateRaceStatus(bool racing);
    void updateThreshold(uint8_t threshold);
    // "Ask how many pilots? at boot" (settings::askPilotsOnBoot()): the
    // config page toggle mirrors it. updateAskPilots keeps the button in step
    // (the web page's checkbox changes the same flag); the button reports a
    // flip through the callback.
    void updateAskPilots(bool ask);
    // Start countdown before a race: 5, 10 or 15 seconds (settings:: is the
    // source of truth; the 100 ms pass feeds it so the web select and the
    // config page buttons agree). The buttons report a pick through the callback.
    void updateCountdownSeconds(uint8_t seconds);
    void setCountdownCallback(void (*cb)(uint8_t seconds));
    void updateBattery(float voltage, uint8_t percentage, bool isCharging = false);  // For custom PCB with voltage divider
    // Per-lap durations of the selected pilot, oldest first; the newest LAP_ROWS
    // are shown. first_lap is the lap number of times[0].
    static constexpr uint8_t LAP_ROWS = 5;
    void updateLapTimes(const uint16_t* times, uint8_t count, uint16_t first_lap = 1);

    // Pilot grid. count <= 1 hides the grid button (no seats from the node).
    void updateSeats(const uint8_t* rssi, const uint16_t* laps,
                     const uint16_t* mhz, const uint16_t* lap_times,
                     const uint16_t* best_times, uint8_t count);
    // Tapping a pilot tile opens that pilot: big +/- channel buttons and the
    // lap readout. The gesture is a plain tap - a hold is not discoverable on
    // this panel and users do not expect one.
    void showMainScreen();
    void showSeatsScreen();
    // Global configuration page (threshold, brightness, Pilots, Ask at boot):
    // the last page of the swipe chain. Pages run timer (default) -> grid ->
    // config; a swipe right walks back and stops at the timer.
    void showConfigScreen();
    void showPilotScreen(uint8_t seat);
    void refreshPilotScreen();
    // Which pilot the settings screens act on. 0 = P1.
    void setSeatSelectCallback(void (*cb)(uint8_t));
    // Step a pilot's channel from the pilot screen. dir = +1 or -1.
    void setSeatBumpCallback(void (*cb)(uint8_t, int));
    // Band/channel edits from the pilot screen, applied to that pilot's seat.
    void setSeatApplyCallback(void (*cb)(uint8_t, uint16_t));

    // Per-pilot thresholds (fed from the 100 ms pass). enter/exit are what the
    // seat actually uses - its own override, else the global pair; own says
    // which. The pilot screen's threshold row shows the selected pilot; the
    // config page graph always watches P1 (updateThresholdGraph is P1's RSSI).
    void updateSeatThresholds(uint8_t seat, uint8_t enter, uint8_t exit, bool own);
    void updateThresholdGraph(uint8_t rssi);
    // Threshold +/- on the pilot screen: that pilot's own ENTER/EXIT pair
    // (the global pair is the fallback). (seat, 0, 0) clears the override.
    void setSeatThresholdCallback(void (*cb)(uint8_t seat, uint8_t enter, uint8_t exit));
    // How many pilots this board tracks. The welcome screen at boot
    // ("How many pilots?") and the Pilots stepper on the config page both
    // report through this callback; the stepper passes
    // dont_ask = false, the welcome screen passes the "don't ask again" box.
    void setPilotCountCallback(void (*cb)(uint8_t count, bool dont_ask));
    // Full-screen first-run prompt shown at boot while the user still wants
    // to be asked. Tapping a number reports it and leaves the screen.
    void showPilotWelcome(uint8_t current_count);
    bool pilotWelcomeActive() const;
    void dismissPilotWelcome();
    void setSelectedSeat(uint8_t seat);
    uint8_t selectedSeat() const { return seat_selected_; }
    
    // Set button callbacks (called by standalone mode when buttons pressed)
    void setStartCallback(void (*callback)());
    void setStopCallback(void (*callback)());
    void setClearCallback(void (*callback)());
    // Threshold +/- on the timer screen (ENTER only; the host keeps the gap).
    void setThresholdCallback(void (*callback)(uint8_t enter));
    // Config page "Ask at boot" toggle: true = show the welcome every boot.
    void setAskPilotsCallback(void (*callback)(bool ask));
    
    // What the panel is showing, for tools/lcd_sim assertions: "timer" |
    // "grid" | "config" | "pilot" | "welcome" | "none". The overlays are
    // reported separately so a script can wait for/expect them.
    const char* screenName() const;
    bool countdownActive() const { return _countdownActive; }
    bool finishActive() const { return _finishActive; }

    // One pass of the UI task (also driven by tools/lcd_sim on the host): LVGL
    // handler, countdown/finish, pending full repaint, panel blit, brightness.
    void uiTick();
    // Task handler (runs in separate FreeRTOS task)
    static void uiTask(void* parameter);
    
private:
    std::mutex mutex_;
    CST820* touch;
    int8_t _racing_shown_ = -1;   // -1 unknown, 0 READY, 1 RACING

    void createSeatsScreen();
    void createConfigScreen();
    // Header strip at the very top of every screen: the StarForgeOS wordmark on
    // the left, the firmware version and the battery % on the right (battery in
    // the far corner). One copy per screen; updateBattery paints them all.
    void addHeader(lv_obj_t* scr);
    static constexpr uint8_t kHeaderMax = 6;
    lv_obj_t* hdr_batt_label_[kHeaderMax] = {};   // "NN%" per screen (no icon)
    uint8_t hdr_batt_count_ = 0;
    lv_obj_t* main_screen_ = nullptr;
    lv_obj_t* seats_screen_ = nullptr;
    lv_obj_t* config_screen_ = nullptr;
    // Swipe chain order: timer (the default page) -> grid -> config, 0xFF
    // anywhere else (pilot screen, welcome screen) where the swipe tracker is
    // not attached.
    enum : uint8_t { PAGE_TIMER = 0, PAGE_GRID = 1, PAGE_CONFIG = 2, PAGE_OTHER = 0xFF };
    uint8_t _page = PAGE_OTHER;
    // Set by every screen load; uiTick() re-invalidates the active screen once
    // it is set. The load can come from an event while LVGL is rendering, and
    // _lv_inv_area() silently drops
    // invalidations during a render - without this the new screen's background
    // was never painted and the old screen's pixels showed in the gaps.
    volatile bool _repaint_pending_ = false;
    lv_obj_t* tiles_[8] = {};
    uint32_t _tile_press_ms = 0;
    uint8_t _tile_press_seat = 0xFF;
    // Page swipe state. Finger travel is measured from where the press landed
    // (not LVGL's LV_EVENT_GESTURE: it zeroes its running sum whenever a
    // single 30 ms read moves under 3 px, so a pause or a repeated touch
    // sample kills it and the swipe never fires on this panel).
    int16_t _swipe_start_x = 0;
    int16_t _swipe_start_y = 0;
    bool _swipe_active_ = false;
    // Set once a horizontal swipe was recognised in this press: the release
    // that ends the drag is not a tile tap or a button click.
    bool _swipe_done_ = false;
    lv_obj_t* seat_rssi_[8] = {};
    lv_obj_t* seat_bar_[8] = {};
    lv_obj_t* seat_laps_[8] = {};
    unsigned long _lastSeatsUpdate = 0;
    uint16_t seat_last_laps_[8] = {};
    uint32_t seat_flash_until_[8] = {};
    // What is currently painted on each tile. The refresh runs at 4 Hz and
    // every lv_label_set_text_fmt allocates a string and dirties the tile, so
    // an idle grid was spending the UI budget redrawing identical pixels.
    bool seat_paint_valid_[8] = {};
    uint8_t seat_paint_level_[8] = {};
    uint8_t seat_paint_border_[8] = {};   // 0 idle, 1 selected, 2 flashing
    char seat_paint_text_[8][24] = {};
    uint8_t seat_selected_ = 0;
    void (*_seatSelectCallback)(uint8_t) = nullptr;
    void (*_seatBumpCallback)(uint8_t, int) = nullptr;
    void (*_seatApplyCallback)(uint8_t, uint16_t) = nullptr;
    void (*_pilotCountCallback)(uint8_t, bool) = nullptr;
    // Pilot-count UI: the welcome screen and the settings stepper.
    lv_obj_t* welcome_screen_ = nullptr;
    lv_obj_t* welcome_btn_[8] = {};
    lv_obj_t* welcome_remember_btn_ = nullptr;
    lv_obj_t* welcome_remember_label_ = nullptr;
    bool welcome_dont_ask_ = false;
    uint8_t welcome_current_ = 0;
    lv_obj_t* pilot_count_label_ = nullptr;
    // Config page "Ask at boot" toggle (the LCD half of the web page's
    // "Ask how many pilots?" checkbox).
    lv_obj_t* ask_pilots_btn_ = nullptr;
    lv_obj_t* ask_pilots_label_ = nullptr;
    bool _ask_pilots_ = true;
    int8_t _ask_pilots_shown_ = -1;   // -1 unknown, 0 off, 1 on
    void (*_askPilotsCallback)(bool) = nullptr;
    static void ask_pilots_event(lv_event_t* e);
    // Config page Countdown box: 5 s / 10 s / 15 s buttons, the active one lit.
    uint8_t _countdownSeconds = 5;
    uint8_t _countdown_shown_ = 0;      // last value painted on the buttons
    lv_obj_t* countdown_btn_[3] = {};
    void (*_countdownCallback)(uint8_t) = nullptr;
    static void countdown_btn_event(lv_event_t* e);
    void applyCountdownSeconds(uint8_t seconds);
    uint8_t pilot_label_shown_ = 0;
    uint8_t tile_layout_count_ = 0;
    void createPilotWelcome();
    void updatePilotWelcomeButtons();
    void layoutSeatTiles(uint8_t count);
    void applyPilotCount(uint8_t n, bool dont_ask);
    uint8_t _seat_count = 0;
    lv_obj_t* lbl_edit_ = nullptr;     // "P<n>" on the timer screen
    static void tileEventCb(lv_event_t* e);
    // Page swipes: timer (default) -> grid -> config with a left swipe, right
    // to go back, stopping at the ends (grid skipped with one pilot).
    // attachPageSwipe() puts the tracker on a screen and makes every descendant
    // bubble its press events up to it (the brightness slider excepted - a
    // horizontal drag there is the slider).
    void attachPageSwipe(lv_obj_t* scr);
    void bubblePressEvents(lv_obj_t* root);
    static void pageSwipeCb(lv_event_t* e);
    bool pageSwipeCheck(const lv_point_t& p);
    // Travel before a drag counts as a page swipe. 24 px is ~3 mm on the 2"
    // panel (a tenth of the width) - short enough for a lazy thumb swipe, long
    // enough that a wobbly tap or a scroll nudge never reaches it.
    static constexpr int SWIPE_PX = 24;
    // A finger that moved this far on a tile in any direction was dragging,
    // not tapping: a release is a tap only inside this slack.
    static constexpr int TAP_SLOP_PX = 16;
    // Pilot screen: one seat, visible controls.
    lv_obj_t* pilot_screen_ = nullptr;
    lv_obj_t* pilot_title_ = nullptr;
    lv_obj_t* pilot_stats_ = nullptr;
    uint8_t pilot_seat_ = 0xFF;
    uint16_t seat_laps_val_[8] = {};
    uint16_t seat_best_val_[8] = {};
    uint16_t seat_last_val_[8] = {};
    uint16_t seat_mhz_val_[8] = {};
    // Band/channel picker on the pilot screen: six band buttons and eight
    // channel buttons, the same shape as the timer panel's selects. The old
    // -CH/+CH pair walked 48 frequencies one tap at a time.
    lv_obj_t* pilot_band_btn_[8] = {};   // one per sf::kBandCount (room for growth)
    lv_obj_t* pilot_ch_btn_[8] = {};
    void applyPilotBand(uint8_t band);
    void applyPilotChannel(uint8_t channel);
    static void pilotBandCb(lv_event_t* e);
    static void pilotChannelCb(lv_event_t* e);
    static void pilotGridCb(lv_event_t* e);
    static void pilotTimerCb(lv_event_t* e);

    // Per-pilot threshold override: last values fed from the 100 ms pass
    // (effective pair per seat + whether it is the seat's own pair).
    uint8_t seat_thr_enter_[8] = {};
    uint8_t seat_thr_exit_[8] = {};
    bool seat_thr_own_[8] = {};
    void (*_seatThresholdCallback)(uint8_t, uint8_t, uint8_t) = nullptr;
    // Pilot screen threshold row: THR label, -/+ built with pilotButton(),
    // and the "USE GLOBAL" reset that only shows while overridden.
    lv_obj_t* pilot_thr_label_ = nullptr;
    lv_obj_t* pilot_thr_reset_ = nullptr;
    static void pilotThrDecCb(lv_event_t* e);
    static void pilotThrIncCb(lv_event_t* e);
    static void pilotThrResetCb(lv_event_t* e);
    void applyPilotThresholdDelta(int dir);
    void clearPilotThreshold();
    // Config page threshold graph: P1's RSSI trace (green) + its ENTER
    // threshold as a flat red line, and an RSSI bar underneath.
    lv_obj_t* thr_chart_ = nullptr;
    lv_chart_series_t* thr_series_rssi_ = nullptr;
    lv_chart_series_t* thr_series_line_ = nullptr;
    lv_obj_t* thr_bar_ = nullptr;
    lv_obj_t* thr_caption_ = nullptr;
    int16_t thr_line_shown_ = -1;    // threshold the red line was drawn at
    int8_t thr_bar_pass_ = -1;       // -1 unknown, 0 below, 1 at/above ENTER
    unsigned long _lastThrGraphUpdate = 0;
    static const unsigned long THR_GRAPH_MS = 200;   // 30 points ~ 6 s of trace
    void refreshThresholdCaption();
    static constexpr int THR_STEP = 5;
    
    // LVGL objects
    lv_obj_t* rssi_label;
    lv_obj_t* rssi_chart;  // RSSI history graph
    lv_chart_series_t* rssi_series;  // RSSI data series
    lv_obj_t* lap_count_label;
    lv_obj_t* status_label;  // Shows "READY", "RACING", "STOPPED"
    lv_obj_t* start_btn;
    lv_obj_t* stop_btn;
    lv_obj_t* clear_btn;
    
    // Config page UI elements (threshold, brightness, Pilots, Ask at boot)
    lv_obj_t* threshold_label;
    lv_obj_t* brightness_slider;
    lv_obj_t* brightness_label;
    
    // Lap times display (at bottom of screen)
    lv_obj_t* lap_times_box;
    lv_obj_t* lap_times_labels[LAP_ROWS];
    
    // Countdown overlay (for race start)
    lv_obj_t* countdown_overlay;
    lv_obj_t* countdown_label;
    bool _countdownActive;
    int8_t _countdownValue;  // Current countdown value (5, 4, 3, 2, 1, 0 for GO)
    unsigned long _countdownStartTime;
    static const unsigned long COUNTDOWN_INTERVAL = 1000;  // 1 second per number
    
    // Finish overlay (for race stop)
    lv_obj_t* finish_overlay;
    lv_obj_t* finish_label;
    bool _finishActive;
    unsigned long _finishStartTime;
    static const unsigned long FINISH_DISPLAY_DURATION = 2000;  // Show "Finish" for 2 seconds
    
    // Countdown methods
    void startCountdown();
    void updateCountdown();
    void stopCountdown();
    void showFinish();
    void updateFinish();
    void stopFinish();
    
    // Callbacks for button events
    void (*_startCallback)();
    void (*_stopCallback)();
    void (*_clearCallback)();
    void (*_thresholdCallback)(uint8_t);  // ENTER threshold +/- from the timer screen
    uint8_t _threshold_value;               // what the threshold label currently shows
    
    // RSSI graph rate limiting
    unsigned long _lastGraphUpdate;
    static const unsigned long GRAPH_UPDATE_INTERVAL = 250;  // Update graph every 250ms (~4Hz, smoother scrolling)
    
    // Scroll state tracking (to pause updates during scrolling)
    unsigned long _lastScrollTime;
    static const unsigned long SCROLL_SETTLE_TIME = 500;  // Wait 500ms after scroll before resuming updates
    
    // Screen dimming (power saving)
    unsigned long _lastTouchTime;
    bool _screenDimmed;
    uint8_t _userBrightness;  // User's preferred brightness (10-100%)
    static const unsigned long SCREEN_DIM_TIMEOUT = 60000;  // Dim after 60 seconds (1 minute)
    static const uint8_t SCREEN_DIM_BRIGHTNESS = 25;        // 10% brightness when dimmed (0-255)
    void updateScreenBrightness();
    void wakeScreen();
    void setBrightness(uint8_t percent);  // Set user brightness (10-100%)
    bool _brightnessDirty = false;                          // moved, not saved yet
    static const unsigned long BRIGHTNESS_SAVE_DELAY = 1000;
    
    // LVGL display buffer
    static lv_disp_draw_buf_t draw_buf;
    static lv_disp_drv_t disp_drv;
    static lv_indev_drv_t indev_drv;
    
#if defined(BOARD_ESP32_S3_TOUCH)
    // ESP32-S3: Use dynamically allocated buffer in PSRAM (full screen for smooth scrolling)
    static lv_color_t* buf;
#else
    // Other boards: Use static buffer (60 lines for smooth scrolling)
    static lv_color_t buf[240 * 60];
#endif
    
    // Static callbacks for LVGL
    static void my_disp_flush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p);
    static void my_touchpad_read(lv_indev_drv_t *indev_driver, lv_indev_data_t *data);
    
    // Button event handlers (LVGL callbacks)
    static void start_btn_event(lv_event_t* e);
    static void stop_btn_event(lv_event_t* e);
    static void clear_btn_event(lv_event_t* e);
    static void threshold_dec_event(lv_event_t* e);
    static void threshold_inc_event(lv_event_t* e);
    static void brightness_slider_event(lv_event_t* e);
    static void pilot_dec_event(lv_event_t* e);
    static void pilot_inc_event(lv_event_t* e);
    static void welcome_count_event(lv_event_t* e);
    static void welcome_remember_event(lv_event_t* e);
    
    // Create UI elements
    void createUI();
    
    // Singleton instance for static callbacks
    static LcdUI* _instance;
};

#endif // ENABLE_LCD_UI
#endif // LCD_UI_H

