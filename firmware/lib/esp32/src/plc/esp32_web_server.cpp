#include <plc/esp32_web_server.h>

#include <esp_timer.h>
#include <lwip/sockets.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

namespace plc {
namespace {

constexpr char kLivePath[] = "/api/live";
constexpr char kJson[] = "application/json";

// After a request, so that the idle task of the core runs between two of them.
constexpr uint32_t kRestMs = 10;

// Headers of a request, each empty if absent. One longer than its place reads as "?",
// which nothing accepts.
struct Headers {
    char host[64];
    char origin[96];
    char contentType[64];
    char authorization[64];
};

template <size_t N>
void header(httpd_req_t* request, const char* name, char (&value)[N])
{
    const esp_err_t result = httpd_req_get_hdr_value_str(request, name, value, N);
    if (result == ESP_ERR_NOT_FOUND) {
        value[0] = '\0';
    } else if (result != ESP_OK) {
        std::snprintf(value, N, "?");
    }
}

// The IPv4 address of a socket address, also when it comes mapped into IPv6; else 0.
uint32_t ipv4Of(const sockaddr_storage& address)
{
    const uint8_t* bytes = nullptr;
    if (address.ss_family == AF_INET) {
        bytes = reinterpret_cast<const uint8_t*>(
            &reinterpret_cast<const sockaddr_in&>(address).sin_addr);
    } else if (address.ss_family == AF_INET6) {
        const uint8_t* six = reinterpret_cast<const uint8_t*>(
            &reinterpret_cast<const sockaddr_in6&>(address).sin6_addr);
        static constexpr uint8_t kMapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
        if (std::memcmp(six, kMapped, sizeof(kMapped)) == 0) bytes = six + 12;
    }
    if (bytes == nullptr) return 0;
    return static_cast<uint32_t>(bytes[0]) << 24 | static_cast<uint32_t>(bytes[1]) << 16 |
           static_cast<uint32_t>(bytes[2]) << 8 | bytes[3];
}

void addresses(int socket, HttpRequest& request)
{
    sockaddr_storage address = {};
    socklen_t size = sizeof(address);
    if (getsockname(socket, reinterpret_cast<sockaddr*>(&address), &size) == 0) {
        request.localAddress = ipv4Of(address);
    }
    address = {};
    size = sizeof(address);
    if (getpeername(socket, reinterpret_cast<sockaddr*>(&address), &size) == 0) {
        request.remoteAddress = ipv4Of(address);
    }
}

const char* statusLine(uint16_t status)
{
    switch (status) {
        case 200: return "200 OK";
        case 201: return "201 Created";
        case 202: return "202 Accepted";
        case 400: return "400 Bad Request";
        case 401: return "401 Unauthorized";
        case 403: return "403 Forbidden";
        case 404: return "404 Not Found";
        case 405: return "405 Method Not Allowed";
        case 409: return "409 Conflict";
        case 413: return "413 Payload Too Large";
        case 415: return "415 Unsupported Media Type";
        case 422: return "422 Unprocessable Entity";
        case 429: return "429 Too Many Requests";
        case 503: return "503 Service Unavailable";
        default: return "500 Internal Server Error";
    }
}

esp_err_t send(httpd_req_t* request, uint16_t status, bool binary, const char* body,
               size_t size)
{
    // Nothing is cached, framed or guessed by the browser.
    if (httpd_resp_set_status(request, statusLine(status)) != ESP_OK ||
        httpd_resp_set_type(request, binary ? "application/octet-stream" : kJson) != ESP_OK ||
        httpd_resp_set_hdr(request, "Cache-Control", "no-store") != ESP_OK ||
        httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff") != ESP_OK ||
        httpd_resp_set_hdr(request, "X-Frame-Options", "DENY") != ESP_OK ||
        httpd_resp_set_hdr(request, "Content-Security-Policy", "default-src 'none'") !=
            ESP_OK) {
        return ESP_FAIL;
    }
    return httpd_resp_send(request, body, static_cast<ssize_t>(size));
}

// Passwords may lie there.
void erase(uint8_t* data, size_t size)
{
    volatile uint8_t* bytes = data;
    for (size_t i = 0; i < size; ++i) bytes[i] = 0;
}

void keepNothing(void*) {}

}  // namespace

bool Esp32WebServer::start(uint16_t clients, int core, unsigned priority, size_t stack)
{
    if (server_ != nullptr || buffers_.body == nullptr || buffers_.reply == nullptr) {
        return false;
    }
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.core_id = core;
    config.task_priority = priority;
    config.stack_size = stack;
    config.max_open_sockets = clients;
    config.lru_purge_enable = true;  // a new client takes the place of the oldest
    config.uri_match_fn = httpd_uri_match_wildcard;
    config.global_user_ctx = this;
    config.global_user_ctx_free_fn = keepNothing;
    config.open_fn = &Esp32WebServer::onOpen;
    config.close_fn = &Esp32WebServer::onClose;
    // A client that vanished without closing is found out, and its place freed.
    config.keep_alive_enable = true;
    config.keep_alive_idle = 10;
    config.keep_alive_interval = 5;
    config.keep_alive_count = 3;
    config.recv_wait_timeout = kSocketWaitS;
    config.send_wait_timeout = kSocketWaitS;
    httpd_handle_t started = nullptr;
    if (httpd_start(&started, &config) != ESP_OK) return false;
    server_ = started;  // before the first handler may run

    // The live path first: the first match wins.
    httpd_uri_t route = {};
    route.uri = kLivePath;
    route.method = HTTP_GET;
    route.handler = &Esp32WebServer::onLive;
    route.user_ctx = this;
    route.is_websocket = true;
    bool registered = httpd_register_uri_handler(started, &route) == ESP_OK;
    route = {};
    route.uri = "/api/*";
    route.handler = &Esp32WebServer::onRequest;
    route.user_ctx = this;
    for (const httpd_method_t method : {HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_DELETE}) {
        route.method = method;
        registered = httpd_register_uri_handler(started, &route) == ESP_OK && registered;
    }
    route = {};
    route.uri = "/";
    route.method = HTTP_GET;
    route.handler = &Esp32WebServer::onPage;
    route.user_ctx = this;
    registered = httpd_register_uri_handler(started, &route) == ESP_OK && registered;
    if (!registered) {
        httpd_stop(started);
        server_ = nullptr;
        return false;
    }
    return true;
}

esp_err_t Esp32WebServer::onPage(httpd_req_t* request)
{
    return static_cast<Esp32WebServer*>(request->user_ctx)->page(request);
}

// The same for everybody and holding nothing of the board: no login, no lock.
esp_err_t Esp32WebServer::page(httpd_req_t* request)
{
    if (request->content_len != 0) return ESP_FAIL;  // a body that nothing reads
    const int socket = httpd_req_to_sockfd(request);
    handler_.transferDone(socket);
    if (httpd_resp_set_type(request, "text/html; charset=utf-8") != ESP_OK ||
        httpd_resp_set_hdr(request, "Content-Encoding", "gzip") != ESP_OK ||
        httpd_resp_set_hdr(request, "Cache-Control", "no-store") != ESP_OK ||
        httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff") != ESP_OK ||
        httpd_resp_set_hdr(request, "X-Frame-Options", "DENY") != ESP_OK ||
        httpd_resp_set_hdr(request, "Referrer-Policy", "no-referrer") != ESP_OK ||
        httpd_resp_set_hdr(request, "Content-Security-Policy", page_.policy) != ESP_OK) {
        return ESP_FAIL;
    }
    const esp_err_t sent = httpd_resp_send(request, reinterpret_cast<const char*>(page_.data),
                                           static_cast<ssize_t>(page_.size));
    handler_.transferDone(socket);
    vTaskDelay(pdMS_TO_TICKS(kRestMs));
    return sent;
}

esp_err_t Esp32WebServer::onRequest(httpd_req_t* request)
{
    return static_cast<Esp32WebServer*>(request->user_ctx)->answer(request);
}

esp_err_t Esp32WebServer::onLive(httpd_req_t* request)
{
    return static_cast<Esp32WebServer*>(request->user_ctx)->live(request);
}

// Returning an error closes the connection.
esp_err_t Esp32WebServer::answer(httpd_req_t* request)
{
    const size_t length = request->content_len;
    if (length > buffers_.bodySize) {
        constexpr char kTooLarge[] = "{\"error\":\"too_large\"}";
        send(request, 413, false, kTooLarge, sizeof(kTooLarge) - 1);
        return ESP_FAIL;  // the body is not read
    }
    const int64_t deadline = esp_timer_get_time() + kBodyTimeoutMs * 1000LL;
    size_t received = 0;
    while (received < length) {
        const int part = httpd_req_recv(
            request, reinterpret_cast<char*>(buffers_.body) + received, length - received);
        if ((part <= 0 && part != HTTPD_SOCK_ERR_TIMEOUT) || esp_timer_get_time() > deadline) {
            erase(buffers_.body, received);
            return ESP_FAIL;
        }
        if (part > 0) received += static_cast<size_t>(part);
    }

    Headers headers;
    header(request, "Host", headers.host);
    header(request, "Origin", headers.origin);
    header(request, "Content-Type", headers.contentType);
    header(request, "Authorization", headers.authorization);

    HttpRequest read;
    switch (request->method) {
        case HTTP_GET: read.method = Method::kGet; break;
        case HTTP_POST: read.method = Method::kPost; break;
        case HTTP_PUT: read.method = Method::kPut; break;
        default: read.method = Method::kOther; break;
    }
    const std::string_view uri(request->uri);
    read.path = uri.substr(0, uri.find('?'));
    read.host = headers.host;
    read.origin = headers.origin;
    read.contentType = headers.contentType;
    read.authorization = headers.authorization;
    read.body = length != 0 ? buffers_.body : nullptr;
    read.size = length;
    const int socket = httpd_req_to_sockfd(request);
    addresses(socket, read);
    handler_.transferDone(socket);

    // The answer leaves without the lock: a client that reads slowly holds no other task.
    // What the request changed in the network is applied a moment later.
    handler_.lock();
    const HttpReply reply = handler_.handle(read, buffers_.reply, buffers_.replySize);
    handler_.unlock();
    const esp_err_t sent =
        send(request, reply.status, reply.binary, buffers_.reply, reply.size);
    handler_.transferDone(socket);
    // A token or a project lay there.
    erase(reinterpret_cast<uint8_t*>(buffers_.reply), reply.size);
    erase(reinterpret_cast<uint8_t*>(headers.authorization), sizeof(headers.authorization));
    vTaskDelay(pdMS_TO_TICKS(kRestMs));
    return sent;
}

esp_err_t Esp32WebServer::live(httpd_req_t* request)
{
    // The server answers the opening of a channel by itself. A plain GET is closed.
    if (request->method == HTTP_GET) {
        return httpd_req_get_hdr_value_len(request, "Upgrade") != 0 ? ESP_OK : ESP_FAIL;
    }

    httpd_ws_frame_t frame = {};
    if (httpd_ws_recv_frame(request, &frame, 0) != ESP_OK) return ESP_FAIL;
    if (frame.len > kMaxLiveMessage || frame.len > buffers_.bodySize) return ESP_FAIL;
    if (frame.len == 0) return ESP_OK;
    frame.payload = buffers_.body;
    if (httpd_ws_recv_frame(request, &frame, frame.len) != ESP_OK) {
        erase(buffers_.body, frame.len);
        return ESP_FAIL;
    }
    if (frame.type != HTTPD_WS_TYPE_TEXT) {
        erase(buffers_.body, frame.len);
        return ESP_OK;
    }

    const int socket = httpd_req_to_sockfd(request);
    HttpRequest read;
    read.method = Method::kGet;
    read.path = kLivePath;
    read.body = buffers_.body;
    read.size = frame.len;
    addresses(socket, read);
    // This build of the server shows no header of the opening: the address the board was
    // reached at stands for the host. The network and the token of the message admit.
    char host[16] = {};
    std::snprintf(host, sizeof(host), "%u.%u.%u.%u",
                  static_cast<unsigned>(read.localAddress >> 24),
                  static_cast<unsigned>((read.localAddress >> 16) & 0xFF),
                  static_cast<unsigned>((read.localAddress >> 8) & 0xFF),
                  static_cast<unsigned>(read.localAddress & 0xFF));
    read.host = host;
    handler_.transferDone(socket);

    int former = -1;
    handler_.lock();
    const bool opened = handler_.openLive(read);
    if (opened) {
        former = liveSocket_;
        liveSocket_ = socket;
    }
    handler_.unlock();
    // One live channel: the new one replaces the former.
    if (former >= 0 && former != socket) httpd_sess_trigger_close(server_, former);
    vTaskDelay(pdMS_TO_TICKS(kRestMs));
    return opened ? ESP_OK : ESP_FAIL;
}

esp_err_t Esp32WebServer::onOpen(httpd_handle_t server, int socket)
{
    Esp32WebServer& self =
        *static_cast<Esp32WebServer*>(httpd_get_global_user_ctx(server));
    HttpRequest connection;
    addresses(socket, connection);
    int drop = -1;
    if (!self.handler_.connectionOpened(socket, connection.localAddress,
                                        connection.remoteAddress, drop)) {
        return ESP_FAIL;
    }
    if (drop >= 0) httpd_sess_trigger_close(server, drop);
    // Every byte of the connection goes through the two functions below.
    if (httpd_sess_set_recv_override(server, socket, &Esp32WebServer::onReceive) != ESP_OK ||
        httpd_sess_set_send_override(server, socket, &Esp32WebServer::onSend) != ESP_OK) {
        return ESP_FAIL;
    }
    return ESP_OK;
}

int Esp32WebServer::onReceive(httpd_handle_t server, int socket, char* data, size_t size,
                              int flags)
{
    Esp32WebServer& self =
        *static_cast<Esp32WebServer*>(httpd_get_global_user_ctx(server));
    if (data == nullptr) return HTTPD_SOCK_ERR_INVALID;
    if (!self.handler_.mayTransfer(socket)) return HTTPD_SOCK_ERR_FAIL;
    const int received = static_cast<int>(recv(socket, data, size, flags));
    if (received >= 0) return received;
    return errno == EAGAIN || errno == EWOULDBLOCK ? HTTPD_SOCK_ERR_TIMEOUT
                                                   : HTTPD_SOCK_ERR_FAIL;
}

int Esp32WebServer::onSend(httpd_handle_t server, int socket, const char* data, size_t size,
                           int flags)
{
    Esp32WebServer& self =
        *static_cast<Esp32WebServer*>(httpd_get_global_user_ctx(server));
    if (data == nullptr) return HTTPD_SOCK_ERR_INVALID;
    if (!self.handler_.mayTransfer(socket)) return HTTPD_SOCK_ERR_FAIL;
    const int sent = static_cast<int>(::send(socket, data, size, flags));
    if (sent >= 0) return sent;
    return errno == EAGAIN || errno == EWOULDBLOCK ? HTTPD_SOCK_ERR_TIMEOUT
                                                   : HTTPD_SOCK_ERR_FAIL;
}

// By the task of the server, for every connection that ends.
void Esp32WebServer::onClose(httpd_handle_t server, int socket)
{
    Esp32WebServer& self =
        *static_cast<Esp32WebServer*>(httpd_get_global_user_ctx(server));
    self.handler_.lock();
    if (socket == self.liveSocket_) {
        self.liveSocket_ = -1;
        self.handler_.closeLive();
    }
    self.handler_.unlock();
    self.handler_.connectionClosed(socket);
    close(socket);  // left to this function once it is set
}

void Esp32WebServer::pushLive()
{
    if (server_ == nullptr || sending_.load(std::memory_order_acquire)) return;
    size_t size = 0;
    handler_.lock();
    const LiveState state = handler_.liveFrame(frame_, sizeof(frame_), size);
    const int socket = liveSocket_;
    if (state == LiveState::kClosed) liveSocket_ = -1;
    handler_.unlock();
    if (socket < 0) return;
    if (state == LiveState::kClosed) {
        httpd_sess_trigger_close(server_, socket);  // its session has ended
        return;
    }
    if (state != LiveState::kFrame) return;
    frameSocket_ = socket;
    frameSize_ = size;
    sending_.store(true, std::memory_order_release);
    if (httpd_queue_work(server_, &Esp32WebServer::sendFrame, this) != ESP_OK) {
        sending_.store(false, std::memory_order_release);
    }
}

// By the task of the server.
void Esp32WebServer::sendFrame(void* given)
{
    Esp32WebServer& self = *static_cast<Esp32WebServer*>(given);
    self.handler_.lock();
    // The socket may have closed since, and its number serve another connection.
    const bool still = self.liveSocket_ == self.frameSocket_;
    self.handler_.unlock();
    if (still) {
        httpd_ws_frame_t frame = {};
        frame.final = true;
        frame.type = HTTPD_WS_TYPE_TEXT;
        frame.payload = reinterpret_cast<uint8_t*>(self.frame_);
        frame.len = self.frameSize_;
        self.handler_.transferDone(self.frameSocket_);
        if (httpd_ws_send_frame_async(self.server_, self.frameSocket_, &frame) != ESP_OK) {
            httpd_sess_trigger_close(self.server_, self.frameSocket_);
        }
        self.handler_.transferDone(self.frameSocket_);
    }
    self.sending_.store(false, std::memory_order_release);
}

}  // namespace plc
