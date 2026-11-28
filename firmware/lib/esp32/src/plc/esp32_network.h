// Wi-Fi and W5500 Ethernet of an ESP32 (Arduino network libraries).
#pragma once

#include <cstdint>

#include <plc/board.h>
#include <plc/network.h>

namespace plc {

// Used by one task.
class Esp32Network final : public NetworkPort {
public:
    // The board must outlive the object.
    explicit Esp32Network(const BoardProfile& board) : board_(board) {}

    // Once, before the scan starts, from a task of the core of the network: the first
    // start of the radio may write to flash. Prepares the network stack and the radio,
    // whose settings stay out of flash.
    void begin();

    bool startEthernet(const IpSettings& ip) override;
    void stopEthernet() override;
    uint32_t ethernetAddress() override;

    bool joinWifi(const char* ssid, const char* password, const IpSettings& ip) override;
    void leaveWifi() override;
    uint32_t wifiAddress() override;

    bool openHotspot(const char* ssid, const char* password) override;
    void closeHotspot() override;
    uint32_t hotspotAddress() override;
    uint8_t hotspotClients() override;

    uint16_t boardNumber() override;

private:
    const BoardProfile& board_;
};

}  // namespace plc
