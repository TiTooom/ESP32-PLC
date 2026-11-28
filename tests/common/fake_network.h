// Network interfaces driven by the test: calls are logged, addresses given by hand.
#pragma once

#include <plc/network.h>

#include <cstdint>
#include <string>
#include <vector>

class FakeNetwork : public plc::NetworkPort {
public:
    std::vector<std::string> calls;
    bool refuse = false;  // starts fail
    bool ethernetOn = false;
    bool wifiOn = false;
    bool hotspotOn = false;
    uint32_t ethernet = 0;  // address, 0 while not connected
    uint32_t wifi = 0;
    uint8_t clients = 0;

    bool startEthernet(const plc::IpSettings& ip) override
    {
        calls.push_back("ethernet " + describe(ip));
        return ethernetOn = !refuse;
    }
    void stopEthernet() override
    {
        calls.push_back("ethernet stop");
        ethernetOn = false;
    }
    uint32_t ethernetAddress() override { return ethernet; }

    bool joinWifi(const char* ssid, const char* password, const plc::IpSettings& ip) override
    {
        calls.push_back("join " + std::string(ssid) + "/" + password + " " + describe(ip));
        return wifiOn = !refuse;
    }
    void leaveWifi() override
    {
        calls.push_back("leave");
        wifiOn = false;
    }
    uint32_t wifiAddress() override { return wifi; }

    bool openHotspot(const char* ssid, const char* password) override
    {
        calls.push_back("open " + std::string(ssid) + "/" + password);
        return hotspotOn = !refuse;
    }
    void closeHotspot() override
    {
        calls.push_back("close");
        hotspotOn = false;
    }
    uint32_t hotspotAddress() override { return plc::ipv4(192, 168, 4, 1); }
    uint8_t hotspotClients() override { return clients; }
    uint16_t boardNumber() override { return 0xBEEF; }

private:
    static std::string describe(const plc::IpSettings& ip)
    {
        if (ip.dhcp) return "dhcp";
        return std::to_string(ip.address >> 24) + "." +
               std::to_string((ip.address >> 16) & 0xFF) + "." +
               std::to_string((ip.address >> 8) & 0xFF) + "." +
               std::to_string(ip.address & 0xFF);
    }
};
