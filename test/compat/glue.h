#pragma once
// What the two halves see of each other: a clock, two byte queues, and the
// daughterboard behind plain functions.
#include <cstdint>
#include <deque>

extern int64_t sim_us;                     // the host's clock
extern std::deque<uint8_t> to_node, to_host;

namespace node {
extern bool powered;
extern uint32_t frames_nak;
void boot(uint32_t clock_us = 0);          // (re)start with this clock value
void tick();
void level(unsigned seat, uint8_t rssi);   // what the receiver hears
uint16_t frequency(unsigned seat);
uint8_t enter(unsigned seat);
uint8_t exit(unsigned seat);
}  // namespace node
