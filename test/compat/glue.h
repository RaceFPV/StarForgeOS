#pragma once
// What the two halves see of each other: a clock, two byte queues, and the
// daughterboard behind plain functions. test/web runs the same halves on real
// threads, so the clock is atomic and the queues lock.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>

class ByteQueue {
public:
    void write(const uint8_t* p, size_t n) {
        std::lock_guard<std::mutex> l(mu_);
        q_.insert(q_.end(), p, p + n);
    }
    size_t read(uint8_t* out, size_t cap) {
        std::lock_guard<std::mutex> l(mu_);
        size_t n = 0;
        for (; n < cap && !q_.empty(); ++n) {
            out[n] = q_.front();
            q_.pop_front();
        }
        return n;
    }
    size_t size() {
        std::lock_guard<std::mutex> l(mu_);
        return q_.size();
    }
    void clear() {
        std::lock_guard<std::mutex> l(mu_);
        q_.clear();
    }

private:
    std::mutex mu_;
    std::deque<uint8_t> q_;
};

extern std::atomic<int64_t> sim_us;        // the host's clock
extern ByteQueue to_node, to_host;

namespace node {
extern std::atomic<bool> powered;
extern std::atomic<bool> c5mk_only;        // deaf to the binary protocol, like a stock C5MK node
extern uint32_t frames_nak;
void boot(uint32_t clock_us = 0);          // (re)start with this clock value
void tick();
void level(unsigned seat, uint8_t rssi);   // what the receiver hears
uint16_t frequency(unsigned seat);
uint8_t enter(unsigned seat);
uint8_t exit(unsigned seat);
}  // namespace node
