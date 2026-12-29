#include <Arduino.h>

#include <memory>

#include "glue.h"
#include "multipilot/bench_counters.h"
#include "multipilot/c5_seat_sampler.h"
#include "multipilot/rh_node.h"
#include "multipilot/sf_link.h"

namespace mp {
volatile uint32_t g_sampler_passes = 0, g_sampler_samples = 0;
volatile int16_t g_last_raw[kBenchSeats] = {0}, g_filtered[kBenchSeats] = {0};
volatile uint16_t g_last_freq[kBenchSeats] = {0};
volatile uint32_t g_last_count[kBenchSeats] = {0};
}  // namespace mp

ConsoleStub Serial;
LinkStub Serial1;

namespace {
int64_t clock_offset = 0;
bool wired = false;       // the harness is soldered to one pin pair only
std::unique_ptr<mp::RhNode> rh;
std::unique_ptr<mp::C5SeatSampler> sampler;
std::unique_ptr<SfLinkNode> link_node;
// 64 bits like the chip's timer: only the truncated microseconds wrap at 71.6
// minutes, millis() does not.
int64_t clock64() { return sim_us + clock_offset; }
uint32_t clockUs() { return static_cast<uint32_t>(clock64()); }
}  // namespace

// The node sees its own clock. (The host's esp_timer_get_time is hostTime().)
int64_t nodeTime() { return clock64(); }
uint32_t millis() { return static_cast<uint32_t>(clock64() / 1000); }

void LinkStub::begin(unsigned long baud, int, int rx, int tx) {
    wired = baud == 921600 && rx == 12 && tx == 11;
    to_node.clear();
}
int LinkStub::available() { return wired ? static_cast<int>(to_node.size()) : 0; }
int LinkStub::read() {
    uint8_t b = 0;
    to_node.read(&b, 1);
    return b;
}
size_t LinkStub::write(const uint8_t* data, size_t len) {
    if (!wired) return len;
    if (len > 3 && data[0] == 0xA5 && data[1] == 0x5A && data[3] == 0x86) ++node::frames_nak;
    to_host.write(data, len);
    return len;
}

namespace node {
std::atomic<bool> powered{false};
std::atomic<bool> c5mk_only{false};
uint32_t frames_nak = 0;

void boot(uint32_t clock_us) {
    clock_offset = static_cast<int64_t>(clock_us) - sim_us;
    to_node.clear();
    rh.reset(new mp::RhNode());
    rh->begin(8, 120, 100, [](void*, const uint8_t*, unsigned) {}, nullptr,
              [](void*, unsigned, uint16_t) {}, nullptr);
    sampler.reset(new mp::C5SeatSampler());
    link_node.reset(new SfLinkNode());
    link_node->begin(rh.get(), sampler.get());
    powered = true;
}
void tick() {
    if (!powered) return;
    sampler->endSweep();
    link_node->tick();
}
void level(unsigned seat, uint8_t rssi) {
    if (!powered) return;
    rh->sample(seat, rssi, clockUs());
    if (rh->engine().enabled(seat)) sampler->set(seat, rssi * 4, clockUs());
}
uint16_t frequency(unsigned seat) { return rh->engine().frequency(seat); }
uint8_t enter(unsigned seat) { return rh->engine().enter(seat); }
uint8_t exit(unsigned seat) { return rh->engine().exit(seat); }
}  // namespace node
