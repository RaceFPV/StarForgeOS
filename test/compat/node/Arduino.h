#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
constexpr int SERIAL_8N1 = 0;
uint32_t millis();
int64_t esp_timer_get_time();
struct ConsoleStub {
    template <typename... A> void printf(const char*, A...) {}
    void println(const char*) {}
};
struct LinkStub {
    void begin(unsigned long baud, int config, int rx, int tx);
    void end() {}
    int available();
    int read();
    size_t write(const uint8_t* data, size_t len);
};
extern ConsoleStub Serial;
extern LinkStub Serial1;
