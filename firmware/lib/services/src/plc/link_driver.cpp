#include <plc/link_driver.h>

#include <cstdio>
#include <cstring>

namespace plc {
namespace {

bool sameIp(const IpSettings& a, const IpSettings& b)
{
    return a.dhcp == b.dhcp && a.address == b.address && a.mask == b.mask &&
           a.gateway == b.gateway && a.dns == b.dns;
}

// What Ethernet is started with: a disabled one runs only on a board that has no other
// way in, with the address the network gives.
IpSettings ethernetIp(const NetworkSettings& settings)
{
    return settings.ethernet.enabled ? settings.ethernet.ip : IpSettings{};
}

bool sameEthernet(const NetworkSettings& a, const NetworkSettings& b)
{
    return sameIp(ethernetIp(a), ethernetIp(b));
}

bool sameWifi(const NetworkSettings& a, const NetworkSettings& b)
{
    return std::strcmp(a.wifi.ssid, b.wifi.ssid) == 0 &&
           std::strcmp(a.wifi.password, b.wifi.password) == 0 && sameIp(a.wifi.ip, b.wifi.ip);
}

bool sameHotspot(const NetworkSettings& a, const NetworkSettings& b)
{
    return std::strcmp(a.accessPoint.ssid, b.accessPoint.ssid) == 0 &&
           std::strcmp(a.accessPoint.password, b.accessPoint.password) == 0;
}

bool sameInterfaces(const NetworkSettings& a, const NetworkSettings& b)
{
    return sameEthernet(a, b) && sameWifi(a, b) && sameHotspot(a, b);
}

}  // namespace

bool originOf(uint32_t local, const NetworkAddresses& addresses, Origin& origin)
{
    if (local == 0) return false;
    if (local == addresses.plant) {
        origin = Origin::kPlant;
    } else if (local == addresses.hotspot) {
        origin = Origin::kHotspot;
    } else {
        return false;
    }
    return true;
}

LinkInputs LinkDriver::apply(const LinkPlan& plan, const NetworkSettings& settings,
                             uint32_t nowMs)
{
    if (!given_) {
        given_ = true;
        settings_ = settings;
        applied_ = settings;
    } else if (!sameInterfaces(settings, settings_)) {
        settings_ = settings;
        pending_ = true;
        changedMs_ = nowMs;
    }
    if (pending_ && nowMs - changedMs_ < kApplyDelayMs) return read(nowMs);

    // An interface whose settings changed starts again with the new ones.
    if (pending_) {
        pending_ = false;
        if (ethernet_.on && !sameEthernet(applied_, settings_)) applyEthernet(false, nowMs);
        const bool wifiChanged = wifi_.on && !sameWifi(applied_, settings_);
        if (wifiChanged) applyWifi(false, nowMs);
        if (hotspot_.on && !sameHotspot(applied_, settings_)) applyHotspot(false, nowMs);
        applied_ = settings_;
    }
    applyEthernet(plan.ethernet && hardware_.ethernet, nowMs);
    applyWifi(plan.wifi && hardware_.wifi, nowMs);
    applyHotspot(plan.hotspot && hardware_.wifi, nowMs);
    return read(nowMs);
}

// Stopped, then due again after a long pause.
void LinkDriver::setAside(Interface& interface, uint32_t nowMs)
{
    interface = {false, true, nowMs, kConflictRetryMs};
}

void LinkDriver::applyEthernet(bool wanted, uint32_t nowMs)
{
    if (!wanted) {
        if (ethernet_.on) port_.stopEthernet();
        ethernet_ = {};
    } else if (ethernet_.due(nowMs)) {
        ethernet_.started(port_.startEthernet(ethernetIp(applied_)), nowMs);
    }
}

void LinkDriver::applyWifi(bool wanted, uint32_t nowMs)
{
    if (!wanted) {
        if (wifi_.on) port_.leaveWifi();
        wifi_ = {};
    } else if (wifi_.due(nowMs)) {
        wifi_.started(
            port_.joinWifi(applied_.wifi.ssid, applied_.wifi.password, applied_.wifi.ip),
            nowMs);
    }
}

void LinkDriver::applyHotspot(bool wanted, uint32_t nowMs)
{
    if (!wanted) {
        if (hotspot_.on) port_.closeHotspot();
        hotspot_ = {};
    } else if (hotspot_.due(nowMs)) {
        char name[kMaxSsidLength + 1] = {};
        if (applied_.accessPoint.ssid[0] != '\0') {
            std::memcpy(name, applied_.accessPoint.ssid, sizeof(name));
        } else {
            std::snprintf(name, sizeof(name), "ESP32-PLC-%04X",
                          static_cast<unsigned>(port_.boardNumber()));
        }
        hotspot_.started(port_.openHotspot(name, applied_.accessPoint.password), nowMs);
    }
}

LinkInputs LinkDriver::read(uint32_t nowMs)
{
    uint32_t ethernet = ethernet_.on ? port_.ethernetAddress() : 0;
    uint32_t wifi = wifi_.on ? port_.wifiAddress() : 0;
    // An interface that took an address of the access point must not stay up: what comes
    // by it would pass for a visitor of the access point.
    if (ethernet != 0 && takenByHotspot(ethernet)) {
        port_.stopEthernet();
        setAside(ethernet_, nowMs);
        ethernet = 0;
        conflict_ = true;
    }
    if (wifi != 0 && takenByHotspot(wifi)) {
        port_.leaveWifi();
        setAside(wifi_, nowMs);
        wifi = 0;
        conflict_ = true;
    }
    if (ethernet != 0 || wifi != 0) conflict_ = false;
    LinkInputs inputs;
    inputs.ethernetUp = ethernet != 0;
    inputs.wifiUp = wifi != 0;
    inputs.hotspotClients = hotspot_.on ? port_.hotspotClients() : 0;
    addresses_.hotspot = hotspot_.on ? port_.hotspotAddress() : 0;
    addresses_.plant = ethernet != 0 ? ethernet : wifi;
    return inputs;
}

}  // namespace plc
