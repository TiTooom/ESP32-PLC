// Chooses the network links: the plant network first, else the access point of the board.
#pragma once

#include <cstdint>

#include <plc/network_settings.h>

namespace plc {

inline constexpr uint32_t kJoinAttemptMs = 15000;  // one try to join the Wi-Fi network
// A plant network there that long is relied on: the access point may then close, and a
// later loss starts its delay anew.
inline constexpr uint32_t kPlantStableMs = 10000;
// Longest wait for the visitors of the access point: before it closes, and between two
// tries to join Wi-Fi, which disturb them.
inline constexpr uint32_t kHotspotKeepMs = 300000;

// What the board has.
struct NetworkHardware {
    bool ethernet;
    bool wifi;
};

// What the links are doing.
struct LinkInputs {
    bool ethernetUp = false;  // cable and address
    bool wifiUp = false;      // joined, with an address
    uint8_t hotspotClients = 0;
};

// The plant network: the one the user's site provides, by cable or by Wi-Fi.
enum class PlantLink : uint8_t { kNone, kEthernet, kWifi };

// What the links must be doing. A driver follows it: an interface switched off here is
// stopped.
struct LinkPlan {
    bool ethernet = false;
    bool wifi = false;     // join the Wi-Fi network, or stay joined
    bool hotspot = false;  // the access point of the board is open
    PlantLink plant = PlantLink::kNone;
    bool webOnPlant = false;    // else the web refuses what comes from the plant network
    bool webOnHotspot = false;
};

// Until the user has configured the board, only its access point runs and the web is
// there. A board without Wi-Fi always has Ethernet and the web on it instead.
// Ethernet is used before Wi-Fi. Used by one task.
class LinkPolicy {
public:
    LinkPolicy(NetworkHardware hardware, const NetworkSettings& settings)
        : hardware_(hardware)
    {
        configure(settings);
    }

    // New settings. They must pass checkNetworkSettings. An open access point stays open
    // until the rules close it, and Wi-Fi is tried at once.
    void configure(const NetworkSettings& settings);

    // Somebody has come through this link of the plant network. The access point stays
    // open while the link in use has not been confirmed, or while none has been. The
    // caller saves it with the settings.
    void confirm(PlantLink link)
    {
        if (link == PlantLink::kEthernet) ethernetConfirmed_ = true;
        if (link == PlantLink::kWifi) wifiConfirmed_ = true;
    }

    // To be called regularly, several times per second. nowMs is a free running counter
    // of milliseconds.
    LinkPlan update(const LinkInputs& inputs, uint32_t nowMs);

private:
    void chooseHotspot(bool required, bool plantUp, uint8_t clients, uint32_t nowMs);
    void chooseJoin(bool connected, uint8_t clients, uint32_t nowMs);

    const NetworkHardware hardware_;
    bool ethernetUsed_ = false;
    bool wifiUsed_ = false;
    bool configured_ = false;
    bool ethernetConfirmed_ = false;
    bool wifiConfirmed_ = false;
    bool webOnHotspotOnly_ = false;
    uint32_t fallbackMs_ = 0;
    uint32_t retryMs_ = 0;

    bool hotspot_ = false;
    bool lost_ = false;  // the delay before the access point opens is running
    uint32_t lostMs_ = 0;
    bool steady_ = false;  // the plant network has been there since steadyMs_
    uint32_t steadyMs_ = 0;
    bool restart_ = true;  // try Wi-Fi from now
    bool joining_ = true;   // else a pause between two tries
    uint32_t joinMs_ = 0;   // start of the try or of the pause
};

}  // namespace plc
