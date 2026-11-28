#include <plc/network_settings.h>

#include <cstring>

#include <plc/bytes.h>
#include <plc/crc32.h>

namespace plc {
namespace {

// File: "NETS", version, flags, 2 zeros, fallback and retry delays, Ethernet addresses,
// Wi-Fi addresses (address, mask, gateway, DNS), Wi-Fi name and password, access point
// name and password, CRC-32 of what precedes. Texts have the size of their field, filled
// with zeros.
constexpr uint8_t kMagic[4] = {'N', 'E', 'T', 'S'};
constexpr uint8_t kVersion = 1;
constexpr size_t kHeaderSize = 12;
constexpr size_t kIpSize = 16;
constexpr size_t kSsidSize = kMaxSsidLength + 1;
constexpr size_t kPasswordSize = kMaxPasswordLength + 1;
constexpr size_t kCheckedSize = kHeaderSize + 2 * kIpSize + 2 * (kSsidSize + kPasswordSize);
constexpr size_t kFileSize = kCheckedSize + 4;

constexpr uint8_t kEthernetEnabled = 1u << 0;
constexpr uint8_t kEthernetDhcp = 1u << 1;
constexpr uint8_t kWifiEnabled = 1u << 2;
constexpr uint8_t kWifiDhcp = 1u << 3;
constexpr uint8_t kConfigured = 1u << 4;
constexpr uint8_t kWebOnHotspot = 1u << 5;
constexpr uint8_t kEthernetConfirmed = 1u << 6;
constexpr uint8_t kWifiConfirmed = 1u << 7;

// Length of a text of at most size - 1 bytes, or size without a terminator.
size_t lengthOf(const char* text, size_t size)
{
    const void* end = std::memchr(text, '\0', size);
    return end == nullptr ? size : static_cast<size_t>(static_cast<const char*>(end) - text);
}

bool validSsid(const char (&ssid)[kSsidSize])
{
    const size_t length = lengthOf(ssid, kSsidSize);
    if (length == kSsidSize) return false;
    for (size_t i = 0; i < length; ++i) {
        const uint8_t byte = static_cast<uint8_t>(ssid[i]);
        if (byte < 0x20 || byte == 0x7F) return false;
    }
    return true;
}

bool validPassword(const char (&password)[kPasswordSize], bool mayBeEmpty)
{
    const size_t length = lengthOf(password, kPasswordSize);
    if (length == 0) return mayBeEmpty;
    if (length == kPasswordSize || length < kMinPasswordLength) return false;
    for (size_t i = 0; i < length; ++i) {
        if (password[i] < 0x20 || password[i] > 0x7E) return false;  // printable ASCII
    }
    return true;
}

// An address a single machine may have, whatever its subnet.
bool hostAddress(uint32_t address)
{
    const uint32_t first = address >> 24;
    return first != 0 && first != 127 && first < 224;
}

// Neither the address of the subnet nor its broadcast.
bool insideSubnet(uint32_t address, uint32_t mask)
{
    const uint32_t host = address & ~mask;
    return host != 0 && host != ~mask;
}

NetworkError checkIp(const IpSettings& ip)
{
    if (ip.dhcp) return NetworkError::kNone;
    if (!hostAddress(ip.address)) return NetworkError::kAddress;
    // Taken by the access point of the board.
    if (takenByHotspot(ip.address)) return NetworkError::kAddress;
    // Ones then zeros, with room for two machines at least.
    const uint32_t hosts = ~ip.mask;
    if (ip.mask == 0 || (hosts & (hosts + 1u)) != 0 || hosts < 3) return NetworkError::kMask;
    if (!insideSubnet(ip.address, ip.mask)) return NetworkError::kAddress;
    if (ip.gateway != 0 &&
        (ip.gateway == ip.address || (ip.gateway & ip.mask) != (ip.address & ip.mask) ||
         !insideSubnet(ip.gateway, ip.mask))) {
        return NetworkError::kGateway;
    }
    if (ip.dns != 0 && !hostAddress(ip.dns)) return NetworkError::kDns;
    return NetworkError::kNone;
}

void writeU16(uint8_t* at, uint16_t value)
{
    at[0] = static_cast<uint8_t>(value);
    at[1] = static_cast<uint8_t>(value >> 8);
}

void writeU32(uint8_t* at, uint32_t value)
{
    for (size_t i = 0; i < 4; ++i) at[i] = static_cast<uint8_t>(value >> (8 * i));
}

uint8_t* writeIp(uint8_t* at, const IpSettings& ip)
{
    writeU32(at, ip.address);
    writeU32(at + 4, ip.mask);
    writeU32(at + 8, ip.gateway);
    writeU32(at + 12, ip.dns);
    return at + kIpSize;
}

const uint8_t* readIp(const uint8_t* at, IpSettings& ip)
{
    ip.address = readU32(at);
    ip.mask = readU32(at + 4);
    ip.gateway = readU32(at + 8);
    ip.dns = readU32(at + 12);
    return at + kIpSize;
}

// The destination is zeroed: nothing after the terminator is copied.
template <size_t N>
uint8_t* writeText(uint8_t* at, const char (&text)[N])
{
    std::memcpy(at, text, lengthOf(text, N));
    return at + N;
}

template <size_t N>
const uint8_t* readText(const uint8_t* at, char (&text)[N])
{
    std::memcpy(text, at, N);
    return at + N;
}

bool decode(const uint8_t* file, NetworkSettings& settings)
{
    const uint8_t flags = file[5];
    if (std::memcmp(file, kMagic, sizeof(kMagic)) != 0 || file[4] != kVersion ||
        file[6] != 0 || file[7] != 0 ||
        readU32(file + kCheckedSize) != crc32(file, kCheckedSize)) {
        return false;
    }
    settings.configured = (flags & kConfigured) != 0;
    settings.ethernetConfirmed = (flags & kEthernetConfirmed) != 0;
    settings.wifiConfirmed = (flags & kWifiConfirmed) != 0;
    settings.web = (flags & kWebOnHotspot) != 0 ? WebAccess::kHotspot : WebAccess::kPlant;
    settings.fallbackS = readU16(file + 8);
    settings.retryS = readU16(file + 10);
    settings.ethernet.enabled = (flags & kEthernetEnabled) != 0;
    settings.ethernet.ip.dhcp = (flags & kEthernetDhcp) != 0;
    settings.wifi.enabled = (flags & kWifiEnabled) != 0;
    settings.wifi.ip.dhcp = (flags & kWifiDhcp) != 0;
    const uint8_t* at = file + kHeaderSize;
    at = readIp(at, settings.ethernet.ip);
    at = readIp(at, settings.wifi.ip);
    at = readText(at, settings.wifi.ssid);
    at = readText(at, settings.wifi.password);
    at = readText(at, settings.accessPoint.ssid);
    readText(at, settings.accessPoint.password);
    return checkNetworkSettings(settings).ok();
}

}  // namespace

NetworkCheck checkNetworkSettings(const NetworkSettings& settings)
{
    if (settings.web != WebAccess::kPlant && settings.web != WebAccess::kHotspot) {
        return {NetworkError::kWebAccess, NetworkPart::kFallback};
    }
    if (settings.fallbackS < kMinFallbackS || settings.fallbackS > kMaxFallbackS ||
        settings.retryS < kMinRetryS || settings.retryS > kMaxRetryS) {
        return {NetworkError::kDelay, NetworkPart::kFallback};
    }
    const EthernetSettings& ethernet = settings.ethernet;
    if (ethernet.enabled) {
        const NetworkError error = checkIp(ethernet.ip);
        if (error != NetworkError::kNone) return {error, NetworkPart::kEthernet};
    }
    const WifiSettings& wifi = settings.wifi;
    if (!validSsid(wifi.ssid) || (wifi.enabled && wifi.ssid[0] == '\0')) {
        return {NetworkError::kSsid, NetworkPart::kWifi};
    }
    if (!validPassword(wifi.password, true)) {
        return {NetworkError::kPassword, NetworkPart::kWifi};
    }
    if (wifi.enabled) {
        const NetworkError error = checkIp(wifi.ip);
        if (error != NetworkError::kNone) return {error, NetworkPart::kWifi};
    }
    if (!validSsid(settings.accessPoint.ssid)) {
        return {NetworkError::kSsid, NetworkPart::kAccessPoint};
    }
    if (!validPassword(settings.accessPoint.password, false)) {
        return {NetworkError::kPassword, NetworkPart::kAccessPoint};
    }
    return {};
}

SettingsSource loadNetworkSettings(Storage& storage, NetworkSettings& settings)
{
    settings = NetworkSettings{};
    // A longer file reads as nothing, and is then seen to exist.
    uint8_t file[kFileSize] = {};
    const size_t size = storage.read(StorageFile::kNetwork, file, sizeof(file));
    if (size == 0) {
        return storage.exists(StorageFile::kNetwork) ? SettingsSource::kDamaged
                                                     : SettingsSource::kFactory;
    }
    NetworkSettings stored;
    if (size != kFileSize || !decode(file, stored)) return SettingsSource::kDamaged;
    settings = stored;
    return SettingsSource::kStored;
}

SettingsSave saveNetworkSettings(Storage& storage, const NetworkSettings& settings)
{
    if (!checkNetworkSettings(settings).ok()) return SettingsSave::kRefused;
    uint8_t file[kFileSize] = {};
    std::memcpy(file, kMagic, sizeof(kMagic));
    file[4] = kVersion;
    file[5] = static_cast<uint8_t>((settings.ethernet.enabled ? kEthernetEnabled : 0) |
                                   (settings.ethernet.ip.dhcp ? kEthernetDhcp : 0) |
                                   (settings.wifi.enabled ? kWifiEnabled : 0) |
                                   (settings.wifi.ip.dhcp ? kWifiDhcp : 0) |
                                   (settings.configured ? kConfigured : 0) |
                                   (settings.web == WebAccess::kHotspot ? kWebOnHotspot : 0) |
                                   (settings.ethernetConfirmed ? kEthernetConfirmed : 0) |
                                   (settings.wifiConfirmed ? kWifiConfirmed : 0));
    writeU16(file + 8, settings.fallbackS);
    writeU16(file + 10, settings.retryS);
    uint8_t* at = file + kHeaderSize;
    at = writeIp(at, settings.ethernet.ip);
    at = writeIp(at, settings.wifi.ip);
    at = writeText(at, settings.wifi.ssid);
    at = writeText(at, settings.wifi.password);
    at = writeText(at, settings.accessPoint.ssid);
    writeText(at, settings.accessPoint.password);
    writeU32(file + kCheckedSize, crc32(file, kCheckedSize));
    return storage.write(StorageFile::kNetwork, file, sizeof(file)) ? SettingsSave::kSaved
                                                                    : SettingsSave::kWriteFailed;
}

}  // namespace plc
