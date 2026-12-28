// Host stub: uiTask() is not run by the simulator (the sim pumps lv_timer_handler
// itself), so the task delay is a no-op.
#pragma once
#include "FreeRTOS.h"

#define pdMS_TO_TICKS(ms) ((unsigned)(ms))
static inline void vTaskDelay(unsigned ticks) { (void)ticks; }
