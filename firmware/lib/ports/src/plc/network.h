// The network interfaces of a board. Chip code implements them; tests use a fake.
#pragma once

#include <cstdint>

namespace plc {

// An IPv4 address as a number, the first byte of the dotted form on top.
constexpr uint32_t ipv4(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    return static_cast<uint32_t>(a) << 24 | static_cast<uint32_t>(b) << 16 |
           static_cast<uint32_t>(c) << 8 | d;
}

// The address of the access point of a board is in this subnet, which the plant network
// must therefore leave alone.
constexpr bool takenByHotspot(uint32_t address)
{
    return (address & ipv4(255, 255, 255, 0)) == ipv4(192, 168, 4, 0);
}

// True if a packet sent to "destination" is for the interface that has this address and
// mask: a board is not a router, and nothing goes from one network to another. An
// interface without an address takes only what may give it one: a broadcast, or an answer
// of an address server (UDP port 68) that does not head for the access point.
constexpr bool forThisInterface(uint32_t destination, uint32_t address, uint32_t mask,
                                bool addressOffer = false)
{
    if (destination == 0xFFFFFFFFu) return true;
    if (address == 0) return addressOffer && !takenByHotspot(destination);
    return destination == address || (destination >> 28) == 0xEu ||  // multicast
           (mask != 0 && destination == (address | ~mask));
}

struct IpSettings {
    bool dhcp = true;  // else the four values below
    uint32_t address = 0;
    uint32_t mask = 0;
    uint32_t gateway = 0;  // 0 without one
    uint32_t dns = 0;      // 0 without one
};

// Used by one task. A start returns without waiting for the connection; false if it could
// not be asked for. An address is 0 while the interface is not connected.
class NetworkPort {
public:
    virtual bool startEthernet(const IpSettings& ip) = 0;
    virtual void stopEthernet() = 0;
    virtual uint32_t ethernetAddress() = 0;  // 0 also without a cable

    virtual bool joinWifi(const char* ssid, const char* password, const IpSettings& ip) = 0;
    virtual void leaveWifi() = 0;
    virtual uint32_t wifiAddress() = 0;

    // The network the board opens itself.
    virtual bool openHotspot(const char* ssid, const char* password) = 0;
    virtual void closeHotspot() = 0;
    virtual uint32_t hotspotAddress() = 0;
    virtual uint8_t hotspotClients() = 0;

    // Tells boards apart, for default names.
    virtual uint16_t boardNumber() = 0;

protected:
    virtual ~NetworkPort() = default;
};

}  // namespace plc
