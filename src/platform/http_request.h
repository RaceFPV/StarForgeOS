#pragma once

#include <cstring>
#include <string>

#include "esp_http_server.h"
#include "web/json_writer.h"

// One request on the ESP-IDF HTTP server: path, query, form body, and the
// response. Parameter parsing is api::Params (src/web/web_api.h).
//
// A handler returns result(): when a send failed the client is gone, and
// answering ESP_FAIL makes httpd close that socket instead of keeping a dead
// connection in one of its few slots.
class HttpRequest {
public:
    explicit HttpRequest(httpd_req_t* request) : req_(request) {}

    // Path only: httpd hands over the raw URI, query string included.
    std::string path() const {
        const char* uri = req_->uri;
        return std::string(uri, std::strcspn(uri, "?#"));
    }

    // Query string without the leading '?'. Empty when there is none, or when
    // it is longer than the buffer (nothing in this API is).
    std::string query() const {
        char buf[160];
        return httpd_req_get_url_query_str(req_, buf, sizeof(buf)) == ESP_OK ? buf : "";
    }

    // Form body (application/x-www-form-urlencoded). TCP may deliver it in
    // pieces, so read until Content-Length is satisfied. False when it is too
    // long or did not arrive in time.
    bool body(std::string* out) {
        char buf[512];
        if (req_->content_len >= sizeof(buf)) return false;
        size_t got = 0;
        while (got < req_->content_len) {
            const int n = httpd_req_recv(req_, buf + got, req_->content_len - got);
            if (n <= 0) {
                result_ = ESP_FAIL;
                return false;
            }
            got += static_cast<size_t>(n);
        }
        out->assign(buf, got);
        return true;
    }

    bool accepts(const char* encoding) const {
        char buf[96];
        // Truncated is fine: browsers list gzip first.
        const esp_err_t err = httpd_req_get_hdr_value_str(req_, "Accept-Encoding", buf, sizeof(buf));
        return (err == ESP_OK || err == ESP_ERR_HTTPD_RESULT_TRUNC) && std::strstr(buf, encoding);
    }

    // The strings must outlive the response.
    void type(const char* mime) { httpd_resp_set_type(req_, mime); }
    void header(const char* name, const char* value) { httpd_resp_set_hdr(req_, name, value); }

    void send(int code, const char* type, const char* body, size_t len) {
        httpd_resp_set_status(req_, statusText(code));
        httpd_resp_set_type(req_, type);
        check(httpd_resp_send(req_, body, static_cast<ssize_t>(len)));
    }
    void send(int code, const char* type, const char* body) { send(code, type, body, std::strlen(body)); }

    void error(int code, const char* name) {
        char buf[96];
        api::Writer w(buf, sizeof(buf));
        w.obj();
        w.kv("error", name);
        w.ch('}');
        send(code, "application/json", w.c_str());
    }

    // Chunked body: any number of chunk() calls, then endChunks().
    bool chunk(const char* data, size_t len) {
        return len == 0 || check(httpd_resp_send_chunk(req_, data, static_cast<ssize_t>(len)));
    }
    void endChunks() { check(httpd_resp_send_chunk(req_, nullptr, 0)); }

    // Runs `format(writer)` into `buf`. A body that fits goes out in one piece
    // with a Content-Length; a longer one is streamed each time the buffer
    // fills. A failure before anything was sent is a clean 500; after that the
    // chunked body is left unterminated and the socket closed, so the client
    // sees a broken transfer, never a short document that looks complete.
    template <typename Format>
    void stream(const char* type, char* buf, size_t cap, Format format) {
        struct Ctx {
            HttpRequest* self;
            bool started;
        } ctx{this, false};
        httpd_resp_set_type(req_, type);
        api::Writer w(buf, cap, [](void* c, const char* data, size_t len) {
            auto* x = static_cast<Ctx*>(c);
            x->started = true;
            return x->self->chunk(data, len);
        }, &ctx);

        const bool ok = format(w) && w.ok();
        if (!ctx.started) {
            if (ok) send(200, type, w.c_str(), w.size());
            else error(500, "response_too_large");
        } else if (ok && chunk(w.c_str(), w.size())) {
            endChunks();
        } else {
            abort();
        }
    }

    // Give up on a body that has already started: close the socket.
    void abort() { result_ = ESP_FAIL; }

    esp_err_t result() const { return result_; }

private:
    httpd_req_t* req_;
    esp_err_t result_ = ESP_OK;

    bool check(esp_err_t err) {
        if (err != ESP_OK) result_ = ESP_FAIL;
        return err == ESP_OK;
    }

    static const char* statusText(int code) {
        switch (code) {
            case 200: return "200 OK";
            case 400: return "400 Bad Request";
            case 404: return "404 Not Found";
            case 405: return "405 Method Not Allowed";
            case 409: return "409 Conflict";
            case 413: return "413 Payload Too Large";
            case 501: return "501 Not Implemented";
            case 503: return "503 Service Unavailable";
            default: return "500 Internal Server Error";
        }
    }
};
