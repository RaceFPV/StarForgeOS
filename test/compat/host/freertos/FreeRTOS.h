#pragma once
#include <mutex>
// A spinlock is a lock here too, so the thread sanitizer in test/web sees what
// the firmware protects and what it does not.
struct portMUX_TYPE { std::recursive_mutex m; };
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(mux) (mux)->m.lock()
#define portEXIT_CRITICAL(mux) (mux)->m.unlock()
#define pdMS_TO_TICKS(ms) (ms)
