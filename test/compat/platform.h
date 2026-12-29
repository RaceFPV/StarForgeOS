#pragma once
// The host's side of the board: the ESP-IDF calls SfLink, Session and settings
// make, over the simulated clock and UART. Shared by test/compat and test/web.
#include "glue.h"

struct NoMoreData {};              // unwinds the endless receive task when idle
extern void (*rx_task)(void*);
extern void* rx_arg;
extern std::atomic<bool> rx_blocks;   // wait for bytes instead: a real thread runs it
extern bool verbose;

extern int64_t pass_at[8];         // centre of the pass a seat is flying, 0 = none
extern uint8_t floor_level;
void airMillisecond();             // 1 ms on the clock, the air and the daughterboard
