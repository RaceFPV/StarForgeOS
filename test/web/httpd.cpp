#include <arpa/inet.h>
#include <esp_http_server.h>
#include <lwip/sockets.h>
#include <poll.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
struct Conn {
    int fd;
    std::string in;
};
struct Response {
    Conn* conn;
    std::string request;  // request line and headers
    size_t left = 0;      // body bytes the handler has not read
    std::string status = "200 OK", type = "text/html", headers;
    bool chunked = false;
};
Response& of(httpd_req_t* r) { return *static_cast<Response*>(r->aux); }

// Routes are registered after the server task has started, as on the board.
std::mutex uris_mu;
std::vector<httpd_uri_t> uris;
httpd_config_t cfg;

bool put(int fd, const std::string& s) {
    for (size_t n = 0; n < s.size();) {
        const ssize_t k = send(fd, s.data() + n, s.size() - n, MSG_NOSIGNAL);
        if (k <= 0) return false;
        n += k;
    }
    return true;
}
std::string head(const Response& a, const std::string& framing) {
    return "HTTP/1.1 " + a.status + "\r\nContent-Type: " + a.type + "\r\n" + framing + "\r\n" +
           a.headers + "\r\n";
}

// One request. False closes the connection.
bool serve(Conn& c) {
    char buf[2048];
    size_t end;
    while ((end = c.in.find("\r\n\r\n")) == std::string::npos) {
        const ssize_t k = recv(c.fd, buf, sizeof buf, 0);
        if (k <= 0) return false;
        c.in.append(buf, k);
    }
    httpd_req_t r{};
    Response a;
    a.conn = &c;
    a.request = c.in.substr(0, end + 2);
    c.in.erase(0, end + 4);
    r.aux = &a;
    char method[8], length[16];
    if (sscanf(a.request.c_str(), "%7s %512s", method, r.uri) != 2) return false;
    r.method = strcmp(method, "POST") == 0 ? HTTP_POST : HTTP_GET;
    if (httpd_req_get_hdr_value_str(&r, "Content-Length", length, sizeof length) == ESP_OK) {
        a.left = r.content_len = atoi(length);
    }
    const size_t path = strcspn(r.uri, "?#");
    httpd_uri_t match{};
    {
        std::lock_guard<std::mutex> l(uris_mu);
        for (const auto& u : uris) {
            if (u.method == r.method && strlen(u.uri) == path && !strncmp(u.uri, r.uri, path)) match = u;
        }
    }
    if (!match.handler) {
        httpd_resp_set_status(&r, "404 Not Found");
        return httpd_resp_send(&r, "no route", 8) == ESP_OK;
    }
    r.user_ctx = match.user_ctx;
    if (match.handler(&r) != ESP_OK) return false;
    while (a.left) {
        if (httpd_req_recv(&r, buf, sizeof buf) <= 0) return false;
    }
    return true;
}

void serverTask(int listener) {
    std::vector<Conn*> conns;
    for (;;) {
        std::vector<pollfd> p{{listener, POLLIN, 0}};
        for (auto* c : conns) p.push_back({c->fd, POLLIN, 0});
        poll(p.data(), p.size(), -1);
        for (size_t i = conns.size(); i-- > 0;) {
            if (!p[i + 1].revents || serve(*conns[i])) continue;
            close(conns[i]->fd);
            delete conns[i];
            conns.erase(conns.begin() + i);
        }
        if (!p[0].revents) continue;
        const int fd = accept(listener, nullptr, nullptr);
        if (fd < 0) continue;
        timeval tv{static_cast<time_t>(cfg.send_wait_timeout), 0};
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        tv.tv_sec = cfg.recv_wait_timeout;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        if (cfg.open_fn) cfg.open_fn(nullptr, fd);
        conns.push_back(new Conn{fd, {}});
    }
}
}  // namespace

esp_err_t httpd_start(httpd_handle_t* handle, const httpd_config_t* config) {
    cfg = *config;
    *handle = &cfg;
    const int s = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // any free port; printed for the client
    socklen_t n = sizeof addr;
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), n) || listen(s, 16) ||
        getsockname(s, reinterpret_cast<sockaddr*>(&addr), &n)) {
        perror("listen");
        exit(1);
    }
    std::thread(serverTask, s).detach();
    printf("PORT %u\n", ntohs(addr.sin_port));
    return ESP_OK;
}
esp_err_t httpd_register_uri_handler(httpd_handle_t, const httpd_uri_t* u) {
    std::lock_guard<std::mutex> l(uris_mu);
    if (uris.size() >= cfg.max_uri_handlers) return ESP_FAIL;
    uris.push_back(*u);
    return ESP_OK;
}
esp_err_t httpd_resp_set_status(httpd_req_t* r, const char* s) { of(r).status = s; return ESP_OK; }
esp_err_t httpd_resp_set_type(httpd_req_t* r, const char* s) { of(r).type = s; return ESP_OK; }
esp_err_t httpd_resp_set_hdr(httpd_req_t* r, const char* k, const char* v) {
    of(r).headers += std::string(k) + ": " + v + "\r\n";
    return ESP_OK;
}
esp_err_t httpd_resp_send(httpd_req_t* r, const char* body, ssize_t n) {
    Response& a = of(r);
    return put(a.conn->fd, head(a, "Content-Length: " + std::to_string(n)) + std::string(body, n))
               ? ESP_OK : ESP_FAIL;
}
esp_err_t httpd_resp_send_chunk(httpd_req_t* r, const char* body, ssize_t n) {
    Response& a = of(r);
    std::string out;
    if (!a.chunked) out = head(a, "Transfer-Encoding: chunked");
    a.chunked = true;
    char size[20];
    snprintf(size, sizeof size, "%zx\r\n", static_cast<size_t>(body ? n : 0));
    out += size;
    if (body) out.append(body, n);
    return put(a.conn->fd, out + "\r\n") ? ESP_OK : ESP_FAIL;
}
int httpd_req_recv(httpd_req_t* r, char* out, size_t cap) {
    Response& a = of(r);
    if (cap > a.left) cap = a.left;
    if (cap == 0) return 0;
    std::string& in = a.conn->in;
    if (!in.empty()) {
        if (cap > in.size()) cap = in.size();
        memcpy(out, in.data(), cap);
        in.erase(0, cap);
        a.left -= cap;
        return static_cast<int>(cap);
    }
    const ssize_t k = recv(a.conn->fd, out, cap, 0);
    if (k <= 0) return -3;  // HTTPD_SOCK_ERR_TIMEOUT
    a.left -= k;
    return static_cast<int>(k);
}
esp_err_t httpd_req_get_url_query_str(httpd_req_t* r, char* out, size_t cap) {
    const char* q = strchr(r->uri, '?');
    if (!q) return ESP_ERR_NOT_FOUND;
    if (strlen(q + 1) >= cap) return ESP_ERR_HTTPD_RESULT_TRUNC;
    strcpy(out, q + 1);
    return ESP_OK;
}
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t* r, const char* key, char* out, size_t cap) {
    const char* p = strcasestr(of(r).request.c_str(), (std::string("\n") + key + ":").c_str());
    if (!p) return ESP_ERR_NOT_FOUND;
    p += strlen(key) + 2;
    while (*p == ' ') ++p;
    size_t n = strcspn(p, "\r\n");
    const bool cut = n >= cap;
    if (cut) n = cap - 1;
    memcpy(out, p, n);
    out[n] = 0;
    return cut ? ESP_ERR_HTTPD_RESULT_TRUNC : ESP_OK;
}
