// Network settings of a board: factory values, check and file.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/storage.h>

namespace plc {

inline constexpr size_t kMaxSsidLength = 32;       // bytes
inline constexpr size_t kMinPasswordLength = 8;    // WPA2
inline constexpr size_t kMaxPasswordLength = 63;
inline constexpr uint16_t kMinFallbackS = 5;
inline constexpr uint16_t kMaxFallbackS = 600;
inline constexpr uint16_t kMinRetryS = 10;
inline constexpr uint16_t kMaxRetryS = 3600;

// An IPv4 address as a number, the first byte of the dotted form on top.
constexpr uint32_t ipv4(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    return static_cast<uint32_t>(a) << 24 | static_cast<uint32_t>(b) << 16 |
           static_cast<uint32_t>(c) << 8 | d;
}

struct IpSettings {
    bool dhcp = true;  // else the four values below
    uint32_t address = 0;
    uint32_t mask = 0;
    uint32_t gateway = 0;  // 0 without one
    uint32_t dns = 0;      // 0 without one
};

struct EthernetSettings {
    bool enabled = true;  // ignored by a board without Ethernet
    IpSettings ip;
};

// The Wi-Fi network the board joins.
struct WifiSettings {
    bool enabled = false;
    char ssid[kMaxSsidLength + 1] = "";
    char password[kMaxPasswordLength + 1] = "";  // empty for an open network
    IpSettings ip;
};

// The Wi-Fi network the board opens.
struct AccessPointSettings {
    char ssid[kMaxSsidLength + 1] = "";  // empty: a name made by the board
    // The factory password is the same on every board, and published.
    char password[kMaxPasswordLength + 1] = "esp32plc";
};

// Where the web is served once the board is configured (plc/link_policy.h).
enum class WebAccess : uint8_t {
    kPlant,    // the plant network; the access point opens only without it
    kHotspot,  // the access point of the board, then always open
};

// A new object holds the factory values.
struct NetworkSettings {
    bool configured = false;  // by the user, from the web
    // Somebody has since come through that link: its settings lead to the board. To be
    // false in new settings.
    bool ethernetConfirmed = false;
    bool wifiConfirmed = false;
    WebAccess web = WebAccess::kPlant;
    uint16_t fallbackS = 30;  // without the plant network before the access point opens
    uint16_t retryS = 60;     // between two tries to join Wi-Fi, access point open
    EthernetSettings ethernet;
    WifiSettings wifi;
    AccessPointSettings accessPoint;
};

enum class NetworkError : uint8_t {
    kNone,
    kSsid,
    kPassword,
    kAddress,
    kMask,
    kGateway,
    kDns,
    kDelay,
    kWebAccess,
};
// kFallback: the web access and the delays.
enum class NetworkPart : uint8_t { kEthernet, kWifi, kAccessPoint, kFallback };

struct NetworkCheck {
    NetworkError error = NetworkError::kNone;
    NetworkPart part = NetworkPart::kEthernet;  // where the error is
    bool ok() const { return error == NetworkError::kNone; }
};

// The first error, if any. Texts must always be bounded and printable; a missing Wi-Fi
// name and fixed addresses count only for an enabled interface.
NetworkCheck checkNetworkSettings(const NetworkSettings& settings);

enum class SettingsSource : uint8_t {
    kFactory,  // no file
    kStored,
    kDamaged,  // the file cannot be read or is not valid: factory values
};

// settings always receives values that pass the check.
SettingsSource loadNetworkSettings(Storage& storage, NetworkSettings& settings);

enum class SettingsSave : uint8_t { kSaved, kRefused, kWriteFailed };

// Writes nothing if the check refuses the settings. After a failure the file holds what it
// held before. Passwords are written as they are. Writes to flash: never during a run.
SettingsSave saveNetworkSettings(Storage& storage, const NetworkSettings& settings);

}  // namespace plc
