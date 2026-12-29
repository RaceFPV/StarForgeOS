#pragma once
// The names link/sf_link.cpp uses; the two transfer functions are in main.cpp.
#include <cstddef>
#include <cstdint>
using uart_port_t = int;
using esp_err_t = int;
constexpr int UART_NUM_1 = 1, ESP_OK = 0, UART_PIN_NO_CHANGE = -1;
enum { UART_DATA_8_BITS, UART_PARITY_DISABLE, UART_STOP_BITS_1, UART_HW_FLOWCTRL_DISABLE, UART_SCLK_DEFAULT };
struct uart_config_t { int baud_rate, data_bits, parity, stop_bits, flow_ctrl, source_clk; };
inline int uart_driver_install(int, int, int, int, void*, int) { return ESP_OK; }
inline int uart_param_config(int, const uart_config_t*) { return ESP_OK; }
inline int uart_set_pin(int, int, int, int, int) { return ESP_OK; }
inline const char* esp_err_to_name(int) { return ""; }
int uart_write_bytes(uart_port_t, const void* data, size_t len);
int uart_read_bytes(uart_port_t, void* out, size_t cap, unsigned ticks);
