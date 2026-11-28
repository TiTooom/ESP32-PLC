#include <plc/link_policy.h>

#include <algorithm>

namespace plc {

void LinkPolicy::configure(const NetworkSettings& settings)
{
    // Without Wi-Fi there is no access point: Ethernet is the only way in, and runs
    // whatever the settings say.
    ethernetUsed_ = hardware_.ethernet &&
                    (!hardware_.wifi || (settings.configured && settings.ethernet.enabled));
    wifiUsed_ = hardware_.wifi && settings.configured && settings.wifi.enabled;
    configured_ = settings.configured;
    ethernetConfirmed_ = settings.ethernetConfirmed;
    wifiConfirmed_ = settings.wifiConfirmed;
    webOnHotspotOnly_ = settings.web == WebAccess::kHotspot;
    fallbackMs_ = settings.fallbackS * 1000u;
    retryMs_ = settings.retryS * 1000u;
    steady_ = false;
    lost_ = false;
    restart_ = true;
}

LinkPlan LinkPolicy::update(const LinkInputs& inputs, uint32_t nowMs)
{
    LinkPlan plan;
    if (ethernetUsed_ && inputs.ethernetUp) {
        plan.plant = PlantLink::kEthernet;
    } else if (wifiUsed_ && inputs.wifiUp) {
        plan.plant = PlantLink::kWifi;
    }
    const bool plantUp = plan.plant != PlantLink::kNone;

    const bool trusted = plan.plant == PlantLink::kEthernet ? ethernetConfirmed_
                         : plan.plant == PlantLink::kWifi
                             ? wifiConfirmed_
                             : ethernetConfirmed_ || wifiConfirmed_;
    const bool required =
        !configured_ || !trusted || webOnHotspotOnly_ || (!ethernetUsed_ && !wifiUsed_);
    chooseHotspot(required, plantUp, inputs.hotspotClients, nowMs);
    chooseJoin(plantUp, inputs.hotspotClients, nowMs);

    plan.ethernet = ethernetUsed_;
    plan.wifi = wifiUsed_ && plan.plant != PlantLink::kEthernet && joining_;
    plan.hotspot = hotspot_;
    plan.webOnHotspot = hotspot_;
    plan.webOnPlant = plantUp && (!hardware_.wifi || (configured_ && !webOnHotspotOnly_));
    return plan;
}

// A plant network that comes and goes counts as lost until it stays: only that ends the
// delay before the access point opens. The delays are looked at only while they run, so a
// counter that wraps does no harm.
void LinkPolicy::chooseHotspot(bool required, bool plantUp, uint8_t clients, uint32_t nowMs)
{
    if (!hardware_.wifi || required) {
        hotspot_ = hardware_.wifi;
        steady_ = false;
        lost_ = false;
        return;
    }
    if (!plantUp) {
        steady_ = false;
        if (hotspot_) return;
        if (!lost_) {
            lost_ = true;
            lostMs_ = nowMs;
        }
        if (nowMs - lostMs_ >= fallbackMs_) {
            hotspot_ = true;
            lost_ = false;
        }
        return;
    }
    if (!steady_) {
        steady_ = true;
        steadyMs_ = nowMs;
    }
    const uint32_t held = nowMs - steadyMs_;
    if (held < kPlantStableMs) return;
    lost_ = false;
    if (hotspot_ && (clients == 0 || held >= kHotspotKeepMs)) hotspot_ = false;
}

// Without an access point to disturb, Wi-Fi is tried all the time.
void LinkPolicy::chooseJoin(bool connected, uint8_t clients, uint32_t nowMs)
{
    if (restart_ || connected || !hotspot_) {
        restart_ = false;
        joining_ = true;
        joinMs_ = nowMs;
        return;
    }
    const uint32_t pause = clients == 0 ? retryMs_ : std::max(retryMs_, kHotspotKeepMs);
    if (nowMs - joinMs_ >= (joining_ ? kJoinAttemptMs : pause)) {
        joining_ = !joining_;
        joinMs_ = nowMs;
    }
}

}  // namespace plc
