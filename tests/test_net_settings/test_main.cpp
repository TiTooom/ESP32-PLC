// Network settings: factory values, check and file.
#include <plc/network_settings.h>
#include <unity.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../common/fake_storage.h"
#include "../common/program_builder.h"
#include "../common/random.h"

using plc::ipv4;
using plc::NetworkError;
using plc::NetworkPart;
using plc::NetworkSettings;
using plc::SettingsSave;
using plc::SettingsSource;
using plc::StorageFile;

static uint32_t seed = 0;

void setUp() {}
void tearDown() {}

template <size_t N>
static void setText(char (&field)[N], const std::string& text)
{
    TEST_ASSERT_TRUE(text.size() < N);
    std::memset(field, 0, N);
    std::memcpy(field, text.data(), text.size());
}

static plc::IpSettings fixedAddress()
{
    plc::IpSettings ip;
    ip.dhcp = false;
    ip.address = ipv4(192, 168, 1, 20);
    ip.mask = ipv4(255, 255, 255, 0);
    ip.gateway = ipv4(192, 168, 1, 1);
    ip.dns = ipv4(9, 9, 9, 9);
    return ip;
}

// Every field away from its factory value.
static NetworkSettings custom()
{
    NetworkSettings settings;
    settings.configured = true;
    settings.ethernetConfirmed = true;
    settings.wifiConfirmed = true;
    settings.web = plc::WebAccess::kHotspot;
    settings.fallbackS = 45;
    settings.retryS = 600;
    settings.ethernet.enabled = true;
    settings.ethernet.ip = fixedAddress();
    settings.wifi.enabled = true;
    setText(settings.wifi.ssid, "Workshop");
    setText(settings.wifi.password, "a long secret");
    settings.wifi.ip = fixedAddress();
    settings.wifi.ip.address = ipv4(10, 0, 0, 5);
    settings.wifi.ip.mask = ipv4(255, 0, 0, 0);
    settings.wifi.ip.gateway = ipv4(10, 0, 0, 1);
    settings.wifi.ip.dns = 0;
    setText(settings.accessPoint.ssid, "My board");
    setText(settings.accessPoint.password, "another secret");
    return settings;
}

static void assertSameIp(const plc::IpSettings& a, const plc::IpSettings& b)
{
    TEST_ASSERT_EQUAL(a.dhcp, b.dhcp);
    TEST_ASSERT_EQUAL_HEX32(a.address, b.address);
    TEST_ASSERT_EQUAL_HEX32(a.mask, b.mask);
    TEST_ASSERT_EQUAL_HEX32(a.gateway, b.gateway);
    TEST_ASSERT_EQUAL_HEX32(a.dns, b.dns);
}

static void assertSame(const NetworkSettings& a, const NetworkSettings& b)
{
    TEST_ASSERT_EQUAL(a.configured, b.configured);
    TEST_ASSERT_EQUAL(a.ethernetConfirmed, b.ethernetConfirmed);
    TEST_ASSERT_EQUAL(a.wifiConfirmed, b.wifiConfirmed);
    TEST_ASSERT_EQUAL(static_cast<int>(a.web), static_cast<int>(b.web));
    TEST_ASSERT_EQUAL(a.fallbackS, b.fallbackS);
    TEST_ASSERT_EQUAL(a.retryS, b.retryS);
    TEST_ASSERT_EQUAL(a.ethernet.enabled, b.ethernet.enabled);
    assertSameIp(a.ethernet.ip, b.ethernet.ip);
    TEST_ASSERT_EQUAL(a.wifi.enabled, b.wifi.enabled);
    TEST_ASSERT_EQUAL_STRING(a.wifi.ssid, b.wifi.ssid);
    TEST_ASSERT_EQUAL_STRING(a.wifi.password, b.wifi.password);
    assertSameIp(a.wifi.ip, b.wifi.ip);
    TEST_ASSERT_EQUAL_STRING(a.accessPoint.ssid, b.accessPoint.ssid);
    TEST_ASSERT_EQUAL_STRING(a.accessPoint.password, b.accessPoint.password);
}

static void assertCheck(const NetworkSettings& settings, NetworkError error, NetworkPart part)
{
    const plc::NetworkCheck check = plc::checkNetworkSettings(settings);
    TEST_ASSERT_EQUAL(static_cast<int>(error), static_cast<int>(check.error));
    TEST_ASSERT_EQUAL(static_cast<int>(part), static_cast<int>(check.part));
    TEST_ASSERT_FALSE(check.ok());
}

static void assertAccepted(const NetworkSettings& settings)
{
    const plc::NetworkCheck check = plc::checkNetworkSettings(settings);
    TEST_ASSERT_EQUAL(static_cast<int>(NetworkError::kNone), static_cast<int>(check.error));
    TEST_ASSERT_TRUE(check.ok());
}

static void test_factory_values()
{
    const NetworkSettings settings;
    TEST_ASSERT_FALSE(settings.configured);
    TEST_ASSERT_FALSE(settings.ethernetConfirmed);
    TEST_ASSERT_FALSE(settings.wifiConfirmed);
    TEST_ASSERT_TRUE(settings.web == plc::WebAccess::kPlant);
    TEST_ASSERT_EQUAL(30, settings.fallbackS);
    TEST_ASSERT_EQUAL(60, settings.retryS);
    TEST_ASSERT_TRUE(settings.ethernet.enabled);
    TEST_ASSERT_TRUE(settings.ethernet.ip.dhcp);
    TEST_ASSERT_FALSE(settings.wifi.enabled);
    TEST_ASSERT_TRUE(settings.wifi.ip.dhcp);
    TEST_ASSERT_EQUAL_STRING("", settings.wifi.ssid);
    TEST_ASSERT_EQUAL_STRING("", settings.accessPoint.ssid);
    TEST_ASSERT_EQUAL_STRING("esp32plc", settings.accessPoint.password);
    assertAccepted(settings);
    assertAccepted(custom());
}

static void test_wifi_needs_a_name_when_enabled()
{
    NetworkSettings settings;
    settings.wifi.enabled = true;
    assertCheck(settings, NetworkError::kSsid, NetworkPart::kWifi);
    setText(settings.wifi.ssid, std::string(32, 'n'));
    assertAccepted(settings);
}

static void test_names_are_bounded_text()
{
    NetworkSettings settings;
    std::memset(settings.wifi.ssid, 'n', sizeof(settings.wifi.ssid));  // no terminator
    assertCheck(settings, NetworkError::kSsid, NetworkPart::kWifi);

    settings = NetworkSettings{};
    std::memset(settings.accessPoint.ssid, 'n', sizeof(settings.accessPoint.ssid));
    assertCheck(settings, NetworkError::kSsid, NetworkPart::kAccessPoint);

    for (const char* bad : {"a\nb", "a\x01", "a\x7F"}) {
        settings = NetworkSettings{};
        setText(settings.accessPoint.ssid, bad);
        assertCheck(settings, NetworkError::kSsid, NetworkPart::kAccessPoint);
    }
    settings = NetworkSettings{};
    setText(settings.accessPoint.ssid, "Atelier \xC3\xA9tage");  // UTF-8
    assertAccepted(settings);
}

static void test_wifi_password()
{
    NetworkSettings settings;
    settings.wifi.enabled = true;
    setText(settings.wifi.ssid, "net");
    assertAccepted(settings);  // open network
    setText(settings.wifi.password, "1234567");
    assertCheck(settings, NetworkError::kPassword, NetworkPart::kWifi);
    setText(settings.wifi.password, "12345678");
    assertAccepted(settings);
    setText(settings.wifi.password, std::string(63, 'p'));
    assertAccepted(settings);
    std::memset(settings.wifi.password, 'p', sizeof(settings.wifi.password));
    assertCheck(settings, NetworkError::kPassword, NetworkPart::kWifi);
    setText(settings.wifi.password, "1234567\t");
    assertCheck(settings, NetworkError::kPassword, NetworkPart::kWifi);
    setText(settings.wifi.password, "1234567\xC3\xA9");
    assertCheck(settings, NetworkError::kPassword, NetworkPart::kWifi);
}

static void test_access_point_always_has_a_password()
{
    NetworkSettings settings;
    setText(settings.accessPoint.password, "");
    assertCheck(settings, NetworkError::kPassword, NetworkPart::kAccessPoint);
    setText(settings.accessPoint.password, "1234567");
    assertCheck(settings, NetworkError::kPassword, NetworkPart::kAccessPoint);
    setText(settings.accessPoint.password, std::string(63, 'p'));
    assertAccepted(settings);
}

static void test_fixed_address()
{
    struct Case {
        uint32_t address, mask, gateway, dns;
        NetworkError error;
    };
    const uint32_t a = ipv4(192, 168, 1, 20);
    const uint32_t m = ipv4(255, 255, 255, 0);
    const uint32_t g = ipv4(192, 168, 1, 1);
    const Case cases[] = {
        {a, m, g, 0, NetworkError::kNone},
        {a, m, 0, 0, NetworkError::kNone},
        {ipv4(10, 0, 0, 1), ipv4(255, 255, 255, 252), ipv4(10, 0, 0, 2), 0, NetworkError::kNone},
        {ipv4(223, 0, 0, 1), m, 0, 0, NetworkError::kNone},
        {0, m, g, 0, NetworkError::kAddress},
        {ipv4(0, 1, 2, 3), m, 0, 0, NetworkError::kAddress},
        {ipv4(127, 0, 0, 1), m, 0, 0, NetworkError::kAddress},
        {ipv4(224, 0, 0, 1), m, 0, 0, NetworkError::kAddress},
        {ipv4(255, 255, 255, 255), m, 0, 0, NetworkError::kAddress},
        {ipv4(192, 168, 1, 0), m, g, 0, NetworkError::kAddress},    // the network
        {ipv4(192, 168, 1, 255), m, g, 0, NetworkError::kAddress},  // its broadcast
        {a, 0, 0, 0, NetworkError::kMask},
        {a, ipv4(255, 0, 255, 0), 0, 0, NetworkError::kMask},
        {a, ipv4(0, 255, 255, 255), 0, 0, NetworkError::kMask},
        {a, ipv4(255, 255, 255, 254), 0, 0, NetworkError::kMask},
        {a, ipv4(255, 255, 255, 255), 0, 0, NetworkError::kMask},
        {a, m, ipv4(192, 168, 2, 1), 0, NetworkError::kGateway},
        {a, m, a, 0, NetworkError::kGateway},
        {a, m, ipv4(192, 168, 1, 0), 0, NetworkError::kGateway},
        {a, m, ipv4(192, 168, 1, 255), 0, NetworkError::kGateway},
        {a, m, g, ipv4(224, 0, 0, 1), NetworkError::kDns},
        {a, m, g, ipv4(127, 0, 0, 1), NetworkError::kDns},
        // The subnet of the access point, and its neighbours.
        {ipv4(192, 168, 4, 1), m, 0, 0, NetworkError::kAddress},
        {ipv4(192, 168, 4, 200), ipv4(255, 255, 0, 0), 0, 0, NetworkError::kAddress},
        {ipv4(192, 168, 3, 1), m, 0, 0, NetworkError::kNone},
        {ipv4(192, 168, 5, 1), m, 0, 0, NetworkError::kNone},
    };
    for (const Case& test : cases) {
        NetworkSettings settings;
        settings.ethernet.ip = {false, test.address, test.mask, test.gateway, test.dns};
        char message[80];
        std::snprintf(message, sizeof(message), "%08lX / %08lX via %08lX dns %08lX",
                      static_cast<unsigned long>(test.address),
                      static_cast<unsigned long>(test.mask),
                      static_cast<unsigned long>(test.gateway),
                      static_cast<unsigned long>(test.dns));
        const plc::NetworkCheck check = plc::checkNetworkSettings(settings);
        TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(test.error), static_cast<int>(check.error),
                                  message);
    }
}

static void test_address_is_checked_only_when_used()
{
    NetworkSettings settings;
    settings.ethernet.ip = {true, 1, 2, 3, 4};  // given by the network
    settings.wifi.ip = {false, 0, 0, 0, 0};     // Wi-Fi disabled
    assertAccepted(settings);
    settings.wifi.enabled = true;
    setText(settings.wifi.ssid, "net");
    assertCheck(settings, NetworkError::kAddress, NetworkPart::kWifi);
    settings.wifi.enabled = false;
    settings.ethernet.ip.dhcp = false;
    assertCheck(settings, NetworkError::kAddress, NetworkPart::kEthernet);
    settings.ethernet.enabled = false;
    assertAccepted(settings);
}

static void test_delays_are_bounded()
{
    NetworkSettings settings;
    for (uint16_t good : {5, 600}) {
        settings.fallbackS = good;
        assertAccepted(settings);
    }
    for (uint16_t bad : {0, 4, 601, 65535}) {
        settings.fallbackS = bad;
        assertCheck(settings, NetworkError::kDelay, NetworkPart::kFallback);
    }
    settings = NetworkSettings{};
    for (uint16_t good : {10, 3600}) {
        settings.retryS = good;
        assertAccepted(settings);
    }
    for (uint16_t bad : {0, 9, 3601, 65535}) {
        settings.retryS = bad;
        assertCheck(settings, NetworkError::kDelay, NetworkPart::kFallback);
    }
    settings = NetworkSettings{};
    settings.web = static_cast<plc::WebAccess>(2);
    assertCheck(settings, NetworkError::kWebAccess, NetworkPart::kFallback);
}

static void test_no_file_gives_factory_values()
{
    FakeStorage storage;
    NetworkSettings settings = custom();
    TEST_ASSERT_TRUE(plc::loadNetworkSettings(storage, settings) == SettingsSource::kFactory);
    assertSame(NetworkSettings{}, settings);
    TEST_ASSERT_EQUAL(0, storage.writes);
}

static void test_a_file_that_cannot_be_read_is_damaged()
{
    for (size_t size : {0u, 1000u}) {  // empty, or longer than any read
        FakeStorage storage;
        storage.files[StorageFile::kNetwork].assign(size, 0x4E);
        NetworkSettings settings = custom();
        TEST_ASSERT_TRUE(plc::loadNetworkSettings(storage, settings) ==
                         SettingsSource::kDamaged);
        assertSame(NetworkSettings{}, settings);
    }
}

static void test_each_confirmation_is_kept_apart()
{
    for (int which = 0; which < 2; ++which) {
        FakeStorage storage;
        NetworkSettings settings;
        settings.ethernetConfirmed = which == 0;
        settings.wifiConfirmed = which == 1;
        TEST_ASSERT_TRUE(plc::saveNetworkSettings(storage, settings) == SettingsSave::kSaved);
        NetworkSettings read;
        plc::loadNetworkSettings(storage, read);
        assertSame(settings, read);
    }
}

static void test_saved_settings_are_read_back()
{
    FakeStorage storage;
    TEST_ASSERT_TRUE(plc::saveNetworkSettings(storage, custom()) == SettingsSave::kSaved);
    NetworkSettings settings;
    TEST_ASSERT_TRUE(plc::loadNetworkSettings(storage, settings) == SettingsSource::kStored);
    assertSame(custom(), settings);
    TEST_ASSERT_EQUAL(1, storage.files.size());
    TEST_ASSERT_EQUAL(1, storage.files.count(StorageFile::kNetwork));
}

static void test_refused_settings_are_not_written()
{
    FakeStorage storage;
    NetworkSettings settings = custom();
    setText(settings.accessPoint.password, "short");
    TEST_ASSERT_TRUE(plc::saveNetworkSettings(storage, settings) == SettingsSave::kRefused);
    TEST_ASSERT_EQUAL(0, storage.writes);
}

static void test_failed_write_keeps_the_settings_in_flash()
{
    FakeStorage storage;
    TEST_ASSERT_TRUE(plc::saveNetworkSettings(storage, custom()) == SettingsSave::kSaved);
    storage.writesLeft = 0;
    TEST_ASSERT_TRUE(plc::saveNetworkSettings(storage, NetworkSettings{}) ==
                     SettingsSave::kWriteFailed);
    NetworkSettings settings;
    TEST_ASSERT_TRUE(plc::loadNetworkSettings(storage, settings) == SettingsSource::kStored);
    assertSame(custom(), settings);
}

static void test_nothing_of_a_longer_text_is_written()
{
    FakeStorage storage;
    NetworkSettings settings = custom();
    setText(settings.wifi.password, "former-password-0123456789");
    std::strcpy(settings.wifi.password, "newpass1");  // the rest of the old one stays in RAM
    TEST_ASSERT_TRUE(plc::saveNetworkSettings(storage, settings) == SettingsSave::kSaved);
    const std::vector<uint8_t>& file = storage.files[StorageFile::kNetwork];
    const std::string old = "0123456789";
    TEST_ASSERT_TRUE(std::search(file.begin(), file.end(), old.begin(), old.end()) ==
                     file.end());
}

static std::vector<uint8_t> savedFile()
{
    FakeStorage storage;
    TEST_ASSERT_TRUE(plc::saveNetworkSettings(storage, custom()) == SettingsSave::kSaved);
    return storage.files[StorageFile::kNetwork];
}

static void assertDamaged(const std::vector<uint8_t>& file, const char* message)
{
    FakeStorage storage;
    storage.files[StorageFile::kNetwork] = file;
    NetworkSettings settings = custom();
    const SettingsSource source = plc::loadNetworkSettings(storage, settings);
    TEST_ASSERT_TRUE_MESSAGE(source == SettingsSource::kDamaged, message);
    assertSame(NetworkSettings{}, settings);
}

static void test_every_changed_byte_is_seen()
{
    const std::vector<uint8_t> file = savedFile();
    for (size_t i = 0; i < file.size(); ++i) {
        std::vector<uint8_t> damaged = file;
        damaged[i] ^= 0x01;
        char message[32];
        std::snprintf(message, sizeof(message), "byte %u", static_cast<unsigned>(i));
        assertDamaged(damaged, message);
    }
}

static void test_wrong_size_is_seen()
{
    const std::vector<uint8_t> file = savedFile();
    for (size_t size = 1; size < file.size(); ++size) {
        assertDamaged({file.begin(), file.begin() + size}, "shorter");
    }
    std::vector<uint8_t> longer = file;
    longer.push_back(0);
    assertDamaged(longer, "one byte more");
}

// A file whose check is right but whose content is not.
static void test_wrong_content_is_seen()
{
    const std::vector<uint8_t> file = savedFile();
    const auto sealed = [](std::vector<uint8_t> bytes) {
        const size_t checked = bytes.size() - 4;
        const uint32_t check = pb::crc32(bytes.data(), checked);
        for (size_t i = 0; i < 4; ++i) {
            bytes[checked + i] = static_cast<uint8_t>(check >> (8 * i));
        }
        return bytes;
    };
    TEST_ASSERT_TRUE(sealed(file) == file);  // the layout the cases below rely on

    std::vector<uint8_t> bytes = file;
    bytes[0] = 'X';
    assertDamaged(sealed(bytes), "magic");
    bytes = file;
    bytes[4] = 2;
    assertDamaged(sealed(bytes), "version");
    bytes = file;
    bytes[6] = 1;
    assertDamaged(sealed(bytes), "unused byte");
    bytes = file;
    std::fill(bytes.begin() + 44, bytes.begin() + 44 + 33, 'n');
    assertDamaged(sealed(bytes), "name without terminator");
    bytes = file;
    bytes[8] = 1;
    bytes[9] = 0;
    assertDamaged(sealed(bytes), "delay out of range");
}

static void test_random_files_never_give_refused_settings()
{
    Rng rng(seed);
    const std::vector<uint8_t> file = savedFile();
    for (int round = 0; round < 5000; ++round) {
        std::vector<uint8_t> bytes = file;
        const uint32_t changes = 1 + rng.below(8);
        for (uint32_t i = 0; i < changes; ++i) {
            bytes[rng.below(static_cast<uint32_t>(bytes.size() - 4))] = rng.byte();
        }
        const uint32_t check = pb::crc32(bytes.data(), bytes.size() - 4);
        for (size_t i = 0; i < 4; ++i) {
            bytes[bytes.size() - 4 + i] = static_cast<uint8_t>(check >> (8 * i));
        }
        FakeStorage storage;
        storage.files[StorageFile::kNetwork] = bytes;
        NetworkSettings settings;
        plc::loadNetworkSettings(storage, settings);
        char message[48];
        std::snprintf(message, sizeof(message), "seed 0x%08lX round %d",
                      static_cast<unsigned long>(seed), round);
        TEST_ASSERT_TRUE_MESSAGE(plc::checkNetworkSettings(settings).ok(), message);
    }
}

int main()
{
    seed = testSeed(0x00C05E77u);
    UNITY_BEGIN();
    RUN_TEST(test_factory_values);
    RUN_TEST(test_wifi_needs_a_name_when_enabled);
    RUN_TEST(test_names_are_bounded_text);
    RUN_TEST(test_wifi_password);
    RUN_TEST(test_access_point_always_has_a_password);
    RUN_TEST(test_fixed_address);
    RUN_TEST(test_address_is_checked_only_when_used);
    RUN_TEST(test_delays_are_bounded);
    RUN_TEST(test_no_file_gives_factory_values);
    RUN_TEST(test_a_file_that_cannot_be_read_is_damaged);
    RUN_TEST(test_each_confirmation_is_kept_apart);
    RUN_TEST(test_saved_settings_are_read_back);
    RUN_TEST(test_refused_settings_are_not_written);
    RUN_TEST(test_failed_write_keeps_the_settings_in_flash);
    RUN_TEST(test_nothing_of_a_longer_text_is_written);
    RUN_TEST(test_every_changed_byte_is_seen);
    RUN_TEST(test_wrong_size_is_seen);
    RUN_TEST(test_wrong_content_is_seen);
    RUN_TEST(test_random_files_never_give_refused_settings);
    return UNITY_END();
}
