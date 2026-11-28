// Shares the network connections of the chip between the web and the other services.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/config.h>

namespace plc {

inline constexpr uint8_t kNoService = 0xFF;

enum class BudgetStatus : uint8_t {
    kFits,
    kOverBudget,      // at least one service is refused
    kNoRoomForWeb,    // nothing is served
    kInvalidRequest,  // no web connection, or too many services: no service is served
};

// A connection is one socket, listening ones included.
struct ConnectionRequest {
    uint8_t totalSockets = 0;     // of the platform
    uint8_t reservedSockets = 0;  // kept for the system
    uint8_t webSockets = 0;       // at least 1: the web cannot be disabled
    // In the order of priority, highest first. 0 for a disabled service.
    uint8_t serviceSockets[kMaxNetworkServices] = {};
    uint8_t serviceCount = 0;
};

struct ConnectionPlan {
    BudgetStatus status = BudgetStatus::kInvalidRequest;
    bool webServed = false;
    bool served[kMaxNetworkServices] = {};  // a served service has all it asked for
    uint8_t firstRefused = kNoService;      // enabled service of highest priority left out
    uint16_t available = 0;                 // total less reserve
    uint16_t requested = 0;                 // web included
    uint16_t used = 0;                      // by what is served
};

// The web first, then each service in order if what is left holds all of it: a service
// after a refused one may still be served. Meant to check a configuration before it is
// applied, and to choose what starts. A caller opens no socket for what is not served.
ConnectionPlan planConnections(const ConnectionRequest& request);

}  // namespace plc
