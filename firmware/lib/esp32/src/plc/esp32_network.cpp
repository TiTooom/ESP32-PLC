#include <plc/esp32_network.h>

#include <ETH.h>
#include <Network.h>
#include <WiFi.h>
#include <driver/gpio.h>
#include <esp_mac.h>
#include <lwip/def.h>
#include <lwip/err.h>
#include <lwip/netif.h>
#include <lwip/pbuf.h>
#include <lwip/prot/ip.h>
#include <lwip/prot/ip4.h>

// The ESP-IDF libraries are built to forward packets from one interface to another. The
// linker sends every received IPv4 packet here first (--wrap=ip4_input, platformio.ini):
// those that are not for the interface they came by go no further.
namespace {

// An answer of an address server: UDP to port 68, in a packet that is not a fragment.
bool offersAddress(const struct pbuf* packet, const struct ip_hdr* header)
{
    const size_t length = IPH_HL_BYTES(header);
    if (IPH_PROTO(header) != IP_PROTO_UDP || length < IP_HLEN || packet->len < length + 4 ||
        (lwip_ntohs(IPH_OFFSET(header)) & (IP_OFFMASK | IP_MF)) != 0) {
        return false;
    }
    const uint8_t* udp = static_cast<const uint8_t*>(packet->payload) + length;
    return udp[2] == 0 && udp[3] == 68;
}

}  // namespace

extern "C" {

err_t __real_ip4_input(struct pbuf* packet, struct netif* from);

err_t __wrap_ip4_input(struct pbuf* packet, struct netif* from)
{
    if (packet != nullptr && from != nullptr && packet->len >= IP_HLEN) {
        const auto* header = static_cast<const struct ip_hdr*>(packet->payload);
        if (IPH_V(header) == 4 &&
            !plc::forThisInterface(lwip_ntohl(header->dest.addr),
                                   lwip_ntohl(netif_ip4_addr(from)->addr),
                                   lwip_ntohl(netif_ip4_netmask(from)->addr),
                                   offersAddress(packet, header))) {
            pbuf_free(packet);
            return ERR_OK;
        }
    }
    return __real_ip4_input(packet, from);
}

}  // extern "C"

namespace plc {
namespace {

IPAddress toAddress(uint32_t value)
{
    return IPAddress(static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
                     static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value));
}

uint32_t toNumber(const IPAddress& address)
{
    return ipv4(address[0], address[1], address[2], address[3]);
}

}  // namespace

void Esp32Network::begin()
{
    // On the core of this call: that of the pin interrupts, the Ethernet one included.
    // Already installed is no failure.
    gpio_install_isr_service(0);
    Network.begin();  // the network stack, which the server needs
    if (!board_.wifi) return;
    WiFi.persistent(false);
    // The link policy alone decides when to join.
    WiFi.setAutoReconnect(false);
    // The driver stays on for good: starting it again would read the flash and take
    // memory during a run.
    WiFi.mode(WIFI_STA);
}

bool Esp32Network::startEthernet(const IpSettings& ip)
{
    if (board_.ethernet == nullptr) return false;
    const BoardEthernet& wiring = *board_.ethernet;
    // A start that failed half way answers "already started" for ever: stop it first.
    if (ETH.netif() != nullptr) ETH.end();
    if (ETH.netif() != nullptr) return false;
    const spi_host_device_t host = wiring.spiHost == 3 ? SPI3_HOST : SPI2_HOST;
    // Without an interrupt pin (kNoPin), the library asks the chip regularly.
    if (!ETH.begin(ETH_PHY_W5500, wiring.phyAddress, wiring.cs, wiring.interrupt,
                   wiring.reset, host, wiring.sck, wiring.miso, wiring.mosi)) {
        ETH.end();
        return false;
    }
    if (!ip.dhcp && !ETH.config(toAddress(ip.address), toAddress(ip.gateway),
                                toAddress(ip.mask), toAddress(ip.dns))) {
        ETH.end();
        return false;
    }
    return true;
}

void Esp32Network::stopEthernet()
{
    ETH.end();
}

uint32_t Esp32Network::ethernetAddress()
{
    // A fixed address is there without a cable.
    return ETH.linkUp() && ETH.hasIP() ? toNumber(ETH.localIP()) : 0;
}

bool Esp32Network::joinWifi(const char* ssid, const char* password, const IpSettings& ip)
{
    if (!board_.wifi || !WiFi.enableSTA(true)) return false;
    // Zeros ask the network for an address again, after a fixed one.
    const bool set = ip.dhcp ? WiFi.config(toAddress(0), toAddress(0), toAddress(0))
                             : WiFi.config(toAddress(ip.address), toAddress(ip.gateway),
                                           toAddress(ip.mask), toAddress(ip.dns));
    if (!set) return false;
    return WiFi.begin(ssid, password[0] != '\0' ? password : nullptr) != WL_CONNECT_FAILED;
}

void Esp32Network::leaveWifi()
{
    WiFi.disconnect(false);
}

uint32_t Esp32Network::wifiAddress()
{
    return WiFi.status() == WL_CONNECTED ? toNumber(WiFi.localIP()) : 0;
}

bool Esp32Network::openHotspot(const char* ssid, const char* password)
{
    return board_.wifi && WiFi.softAP(ssid, password);
}

void Esp32Network::closeHotspot()
{
    WiFi.softAPdisconnect(true);
}

uint32_t Esp32Network::hotspotAddress()
{
    return toNumber(WiFi.softAPIP());
}

uint8_t Esp32Network::hotspotClients()
{
    return WiFi.softAPgetStationNum();
}

uint16_t Esp32Network::boardNumber()
{
    uint8_t mac[8] = {};
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) return 0;
    return static_cast<uint16_t>(mac[4] << 8 | mac[5]);
}

}  // namespace plc
