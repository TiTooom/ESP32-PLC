// The HTTP and WebSocket server of an ESP32 (esp_http_server). It moves bytes: what to
// answer is up to the handler.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <esp_http_server.h>

#include <plc/web.h>

namespace plc {

inline constexpr size_t kMaxLiveMessage = 1024;
inline constexpr size_t kMaxLiveFrame = 1024;
inline constexpr uint32_t kBodyTimeoutMs = 10000;  // to receive a whole body
inline constexpr uint16_t kSocketWaitS = 2;        // for the next bytes of a transfer

// What the server works in, allocated by the caller.
struct WebBuffers {
    uint8_t* body;  // of a request
    size_t bodySize;
    char* reply;
    size_t replySize;
};

// Never stopped. Its own task answers the requests, one at a time.
class Esp32WebServer {
public:
    // The handler, the buffers and the page must outlive the server.
    Esp32WebServer(WebHandler& handler, const WebBuffers& buffers, const WebPage& page)
        : handler_(handler), buffers_(buffers), page_(page)
    {
    }
    Esp32WebServer(const Esp32WebServer&) = delete;
    Esp32WebServer& operator=(const Esp32WebServer&) = delete;

    // clients: connections kept open at once. False on failure.
    bool start(uint16_t clients, int core, unsigned priority, size_t stack);

    // From another task, several times per second: sends the next live frame, unless the
    // former one is still on its way.
    void pushLive();

private:
    static esp_err_t onPage(httpd_req_t* request);
    static esp_err_t onRequest(httpd_req_t* request);
    static esp_err_t onLive(httpd_req_t* request);
    static esp_err_t onOpen(httpd_handle_t server, int socket);
    static void onClose(httpd_handle_t server, int socket);
    static int onReceive(httpd_handle_t server, int socket, char* data, size_t size,
                         int flags);
    static int onSend(httpd_handle_t server, int socket, const char* data, size_t size,
                      int flags);
    static void sendFrame(void* self);

    esp_err_t page(httpd_req_t* request);
    esp_err_t answer(httpd_req_t* request);
    esp_err_t live(httpd_req_t* request);

    WebHandler& handler_;
    const WebBuffers buffers_;
    const WebPage& page_;
    httpd_handle_t server_ = nullptr;
    int liveSocket_ = -1;  // under the lock of the handler
    // The frame on its way: written while sending_ is false, then left to the server.
    std::atomic<bool> sending_{false};
    int frameSocket_ = -1;
    size_t frameSize_ = 0;
    char frame_[kMaxLiveFrame] = {};
};

}  // namespace plc
