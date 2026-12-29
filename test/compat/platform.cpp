#include "platform.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <thread>

#include "driver/uart.h"
#include "platform/hal.h"
#include "platform/nvs_store.h"
#include "platform/spiffs_vfs.h"

std::atomic<int64_t> sim_us{5000000};
ByteQueue to_node, to_host;
void (*rx_task)(void*) = nullptr;
void* rx_arg = nullptr;
std::atomic<bool> rx_blocks{false};
bool verbose = false;
uint8_t floor_level = 60;
int64_t pass_at[8] = {};

namespace {
std::mutex nvs_mu;
std::map<std::string, uint32_t> nvs;
uint32_t stored(const char* key, uint32_t fallback) {
    std::lock_guard<std::mutex> l(nvs_mu);
    const auto it = nvs.find(key);
    return it == nvs.end() ? fallback : it->second;
}
void store(const char* key, uint32_t value) {
    std::lock_guard<std::mutex> l(nvs_mu);
    nvs[key] = value;
}
}  // namespace

void airMillisecond() {
    sim_us += 1000;
    for (unsigned s = 0; s < 8; ++s) {
        // A quad flies in and out over ~400 ms around the centre.
        const int64_t off = llabs(sim_us - pass_at[s]) / 1000;
        node::level(s, off < 200 ? static_cast<uint8_t>(210 - off * 150 / 200) : floor_level);
    }
    node::tick();
}

int64_t esp_timer_get_time() { return sim_us; }
uint32_t hal_millis() { return static_cast<uint32_t>(sim_us / 1000); }
void hal_delay_ms(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
void log_line(const char* s) { if (verbose) printf("  | %s\n", s); }
void log_fmt(const char* f, ...) {
    if (!verbose) return;
    va_list ap;
    va_start(ap, f);
    printf("  | ");
    vprintf(f, ap);
    va_end(ap);
}
int xTaskCreate(void (*fn)(void*), const char*, int, void* arg, int, void*) {
    rx_task = fn;
    rx_arg = arg;
    return 1;
}
int uart_write_bytes(int, const void* data, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    if (node::powered && !(node::c5mk_only && p[0] == 0xA5)) to_node.write(p, len);
    return static_cast<int>(len);
}
int uart_read_bytes(int, void* out, size_t cap, unsigned) {
    const size_t n = to_host.read(static_cast<uint8_t*>(out), cap);
    if (n == 0) {
        if (!rx_blocks) throw NoMoreData{};
        hal_delay_ms(1);
    }
    return static_cast<int>(n);
}

NvsStore::NvsStore(const char*, bool) { open_ = true; }
bool NvsStore::close() { return true; }
uint8_t NvsStore::getUChar(const char* k, uint8_t d) const { return stored(k, d); }
uint32_t NvsStore::getUInt(const char* k, uint32_t d) const { return stored(k, d); }
void NvsStore::putUChar(const char* k, uint8_t v) { store(k, v); }
void NvsStore::putUInt(const char* k, uint32_t v) { store(k, v); }

// test/web points WEB_DATA at the staged web files; test/compat has none.
bool spiffs_mount(bool) { return true; }
bool spiffs_ready() { return getenv("WEB_DATA") != nullptr; }
size_t spiffs_total_bytes() { return 1441792; }
size_t spiffs_used_bytes() { return 100000; }
size_t spiffs_file_size(const char*) { return 7; }
void spiffs_vfs_path(const char* web_path, char* out, size_t n) {
    const char* root = getenv("WEB_DATA");
    snprintf(out, n, "%s%s", root ? root : "/nonexistent", web_path);
}
