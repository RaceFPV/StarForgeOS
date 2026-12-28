// Host stub: lv_conf.h LV_TICK_CUSTOM reads esp_timer_get_time(); the simulator
// owns the clock so scripted waits/swipes line up with LVGL's timers.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
extern int64_t sim_now_us;
#ifdef __cplusplus
}
#endif

static inline int64_t esp_timer_get_time(void) { return sim_now_us; }
