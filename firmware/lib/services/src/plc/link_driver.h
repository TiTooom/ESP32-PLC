// Makes the network interfaces follow the plan of the links and the settings.
#pragma once

#include <cstdint>

#include <plc/auth.h>
#include <plc/link_policy.h>
#include <plc/network.h>
#include <plc/network_settings.h>

namespace plc {

// Between new settings and their use: the answer to the request that brought them leaves
// first.
inline constexpr uint32_t kApplyDelayMs = 1000;
inline constexpr uint32_t kRetryStartMs = 5000;  // after a start that failed
// After a plant network gave an address that the access point uses.
inline constexpr uint32_t kConflictRetryMs = 60000;

// The addresses of the board, 0 for a network that is down.
struct NetworkAddresses {
    uint32_t hotspot = 0;
    uint32_t plant = 0;
};

// The network a connection came by, from the address the board was reached at. False if
// it is none of its addresses. The plant network wins when both have the same one: it is
// the one that may be refused the web.
bool originOf(uint32_t local, const NetworkAddresses& addresses, Origin& origin);

// Used by one task.
class LinkDriver {
public:
    // The port must outlive the driver.
    LinkDriver(NetworkPort& port, NetworkHardware hardware) : port_(port), hardware_(hardware)
    {
    }

    // To be called several times per second. Starts and stops what differs from the plan
    // or from the settings, then reads the interfaces. settings: checked ones.
    LinkInputs apply(const LinkPlan& plan, const NetworkSettings& settings, uint32_t nowMs);

    // As read by the latest apply.
    const NetworkAddresses& addresses() const { return addresses_; }
    // True if the plant network gave an address that the access point uses: that
    // interface is stopped, and tried again later.
    bool addressConflict() const { return conflict_; }

private:
    struct Interface {
        bool on = false;
        bool failed = false;
        uint32_t failedMs = 0;
        uint32_t pauseMs = kRetryStartMs;  // before the next try
        bool due(uint32_t nowMs) const
        {
            return !on && (!failed || nowMs - failedMs >= pauseMs);
        }
        void started(bool ok, uint32_t nowMs)
        {
            on = ok;
            failed = !ok;
            failedMs = nowMs;
            pauseMs = kRetryStartMs;
        }
    };

    void applyEthernet(bool wanted, uint32_t nowMs);
    void applyWifi(bool wanted, uint32_t nowMs);
    void applyHotspot(bool wanted, uint32_t nowMs);
    LinkInputs read(uint32_t nowMs);
    // True if the address is one that the access point uses: the interface that has
    // it is then to be stopped for a while.
    static void setAside(Interface& interface, uint32_t nowMs);

    NetworkPort& port_;
    const NetworkHardware hardware_;
    Interface ethernet_;
    Interface wifi_;
    Interface hotspot_;
    NetworkSettings settings_;  // the latest given
    NetworkSettings applied_;   // those the interfaces follow
    bool given_ = false;
    bool pending_ = false;  // new settings wait since changedMs_
    uint32_t changedMs_ = 0;
    NetworkAddresses addresses_;
    bool conflict_ = false;
};

}  // namespace plc
