#pragma once

#include <cstdlib>
#include <cstring>
#include <string>

#include "esp_http_server.h"

// Small wrapper so route handlers can read the request path, query string and
// form body, and send a response, through the ESP-IDF HTTP server.
//
// The parameter parsing that used to live here (find()/getParam(), std::atoi
// on whatever followed the '=') now lives in api::Params, which is plain C++
// and has host tests: see src/web/web_api.h.
class HttpRequest {
public:
    explicit HttpRequest(httpd_req_t* request) : req_(request) { body_[0] = '\0'; }

    const char* path() const { return (req_ && req_->uri) ? req_->uri : ""; }

    // Query string without the leading '?'. Empty when there is none, or when
    // it is longer than the buffer (nothing in this API is).
    std::string query() {
        char buf[160];
        if (httpd_req_get_url_query_str(req_, buf, sizeof(buf)) == ESP_OK) {
            return std::string(buf);
        }
        return std::string();
    }

    // Form body (application/x-www-form-urlencoded). Read once; a request with
    // no body (any GET, or a POST without one) answers empty.
    std::string body() {
        if (!loaded_) {
            loaded_ = true;
            const int received = httpd_req_recv(req_, body_, sizeof(body_) - 1);
            if (received > 0) {
                body_[received] = '\0';
            } else {
                body_[0] = '\0';
            }
        }
        return std::string(body_);
    }

    void send(int code, const char* type, const char* body) {
        httpd_resp_set_status(req_, status_text(code));
        httpd_resp_set_type(req_, type);
        httpd_resp_send(req_, body ? body : "", HTTPD_RESP_USE_STRLEN);
    }

    httpd_req_t* raw() const { return req_; }

private:
    httpd_req_t* req_;
    char body_[1024];
    bool loaded_ = false;

    // The old table stopped at 501: a 409 or 503 body ("link_not_c5",
    // "no_session") went out with a "500 Internal Server Error" status line.
    static const char* status_text(int code) {
        switch (code) {
            case 200: return "200 OK";
            case 400: return "400 Bad Request";
            case 404: return "404 Not Found";
            case 405: return "405 Method Not Allowed";
            case 409: return "409 Conflict";
            case 500: return "500 Internal Server Error";
            case 501: return "501 Not Implemented";
            case 503: return "503 Service Unavailable";
            default: return "500 Internal Server Error";
        }
    }
};
