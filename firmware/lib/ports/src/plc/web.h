// Between a web server, which moves bytes, and what answers its requests.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace plc {

enum class Method : uint8_t { kGet, kPost, kPut, kOther };

enum class LiveState : uint8_t { kClosed, kNothing, kFrame };

// A request as the server received it. An absent header is an empty text. Addresses are
// those of the connection, never taken from the request; 0 for one that is not IPv4.
struct HttpRequest {
    Method method = Method::kOther;
    std::string_view path;  // without the query
    std::string_view host;
    std::string_view origin;
    std::string_view contentType;
    std::string_view authorization;
    uint8_t* body = nullptr;  // wiped once handled
    size_t size = 0;
    uint32_t localAddress = 0;  // the one the board was reached at
    uint32_t remoteAddress = 0;
};

struct HttpReply {
    uint16_t status = 500;
    bool binary = false;  // else JSON
    size_t size = 0;      // of the answer written
};

// The page served at "/": one gzip file, and the content security policy that goes with it.
struct WebPage {
    const uint8_t* data;
    size_t size;
    const char* policy;
};

// A lock between tasks.
class Lock {
public:
    virtual void lock() = 0;
    virtual void unlock() = 0;

protected:
    virtual ~Lock() = default;
};

// What a server calls, from its one task.
class WebHandler {
public:
    // Around handle, openLive, liveFrame and closeLive, and around nothing that waits
    // for a client.
    virtual void lock() = 0;
    virtual void unlock() = 0;
    virtual HttpReply handle(const HttpRequest& request, char* reply, size_t capacity) = 0;
    // The first message of a live channel; false if refused.
    virtual bool openLive(const HttpRequest& request) = 0;
    virtual LiveState liveFrame(char* out, size_t capacity, size_t& size) = 0;
    virtual void closeLive() = 0;

    // The four functions below take the lock themselves if they need it.
    // A new connection; false to refuse it. drop: another connection to close to make
    // room, else -1.
    virtual bool connectionOpened(int socket, uint32_t localAddress, uint32_t remoteAddress,
                                  int& drop) = 0;
    virtual void connectionClosed(int socket) = 0;
    // Before each read or write: false once the transfer under way has lasted too long.
    virtual bool mayTransfer(int socket) = 0;
    // A request was read, or an answer sent: the next transfer starts its own delay.
    virtual void transferDone(int socket) = 0;

protected:
    virtual ~WebHandler() = default;
};

}  // namespace plc
