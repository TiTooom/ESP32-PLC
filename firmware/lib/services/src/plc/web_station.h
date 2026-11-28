// The web side of a station: the reset button, the API and the network interfaces.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/api.h>
#include <plc/board.h>
#include <plc/connection_guard.h>
#include <plc/factory_reset.h>
#include <plc/hardware.h>
#include <plc/link_driver.h>
#include <plc/port_interfaces.h>
#include <plc/web.h>

namespace plc {

enum class ResetOutcome : uint8_t { kNone, kDone, kFailed };

// step belongs to one task, which alone drives the interfaces. A server task calls the
// WebHandler functions, between lock and unlock; so does any other use of the API.
class WebStation final : public WebHandler {
public:
    // Everything must outlive the station. button: null without one.
    WebStation(Api& api, LinkDriver& driver, Lock& guard, Clock& clock, DigitalPins& pins,
               const BoardInput* button);

    // One turn, several times per second: looks at the button and updates the API under
    // the lock, then makes the interfaces follow, outside it.
    ResetOutcome step();

    void lock() override { guard_.lock(); }
    void unlock() override { guard_.unlock(); }
    HttpReply handle(const HttpRequest& request, char* reply, size_t capacity) override;
    bool openLive(const HttpRequest& request) override;
    LiveState liveFrame(char* out, size_t capacity, size_t& size) override
    {
        return api_.liveFrame(out, capacity, size);
    }
    void closeLive() override { api_.closeLive(); }

    bool connectionOpened(int socket, uint32_t localAddress, uint32_t remoteAddress) override;
    void connectionClosed(int socket) override { connections_.close(socket); }
    bool mayTransfer(int socket) override
    {
        return connections_.mayTransfer(socket, clock_.nowMs());
    }
    void transferDone(int socket) override { connections_.done(socket); }

private:
    // The request as the API takes it. False if its network cannot be told.
    bool translate(const HttpRequest& received, Request& request) const;

    Api& api_;
    LinkDriver& driver_;
    Lock& guard_;
    Clock& clock_;
    DigitalPins& pins_;
    const BoardInput* const button_;
    HoldDetector hold_;
    ConnectionGuard connections_;  // server task only
    LinkInputs inputs_;           // of the latest turn
    NetworkAddresses addresses_;  // shared with the server, under the lock
};

}  // namespace plc
