#pragma once
// The part of ESP-IDF's HTTP server the firmware uses, implemented on plain
// sockets in httpd.cpp with the same rules: one task serves every connection,
// a handler that fails closes its socket, an unread body is drained.
#include <sys/types.h>

#include <cstddef>
#include <cstdint>

#include "driver/uart.h"  // esp_err_t

constexpr int ESP_FAIL = -1, ESP_ERR_NOT_FOUND = 0x105, ESP_ERR_HTTPD_RESULT_TRUNC = 0x8004;
enum httpd_method_t { HTTP_GET = 1, HTTP_POST = 3 };
using httpd_handle_t = void*;
struct httpd_req_t {
    httpd_handle_t handle;
    int method;
    char uri[513];
    size_t content_len;
    void* aux;
    void* user_ctx;
};
struct httpd_uri_t {
    const char* uri;
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t*);
    void* user_ctx;
};
struct httpd_config_t {
    unsigned server_port = 80, max_uri_handlers = 8, stack_size = 4096, max_open_sockets = 7;
    unsigned recv_wait_timeout = 5, send_wait_timeout = 5;
    bool lru_purge_enable = false, keep_alive_enable = false;
    int keep_alive_idle = 0, keep_alive_interval = 0, keep_alive_count = 0;
    esp_err_t (*open_fn)(httpd_handle_t, int) = nullptr;
};
#define HTTPD_DEFAULT_CONFIG() httpd_config_t()
#define CONFIG_LWIP_MAX_SOCKETS 16

esp_err_t httpd_start(httpd_handle_t*, const httpd_config_t*);
esp_err_t httpd_register_uri_handler(httpd_handle_t, const httpd_uri_t*);
esp_err_t httpd_resp_set_status(httpd_req_t*, const char*);
esp_err_t httpd_resp_set_type(httpd_req_t*, const char*);
esp_err_t httpd_resp_set_hdr(httpd_req_t*, const char*, const char*);
esp_err_t httpd_resp_send(httpd_req_t*, const char*, ssize_t);
esp_err_t httpd_resp_send_chunk(httpd_req_t*, const char*, ssize_t);
int httpd_req_recv(httpd_req_t*, char*, size_t);
esp_err_t httpd_req_get_url_query_str(httpd_req_t*, char*, size_t);
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t*, const char*, char*, size_t);
