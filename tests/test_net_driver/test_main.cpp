// The link driver: it makes the interfaces follow the plan and the settings.
#include <plc/link_driver.h>
#include <unity.h>

#include <cstdio>
#include <string>
#include <vector>

#include "../common/fake_network.h"
#include "../common/random.h"

using plc::ipv4;
using plc::LinkDriver;
using plc::LinkInputs;
using plc::LinkPlan;
using plc::NetworkSettings;
using plc::Origin;

static uint32_t seed = 0;

void setUp() {}
void tearDown() {}

static constexpr plc::NetworkHardware kBoth = {true, true};

static LinkPlan plan(bool ethernet, bool wifi, bool hotspot)
{
    LinkPlan result;
    result.ethernet = ethernet;
    result.wifi = wifi;
    result.hotspot = hotspot;
    return result;
}

static NetworkSettings site()
{
    NetworkSettings settings;
    settings.configured = true;
    settings.wifi.enabled = true;
    std::snprintf(settings.wifi.ssid, sizeof(settings.wifi.ssid), "site");
    std::snprintf(settings.wifi.password, sizeof(settings.wifi.password), "site secret");
    return settings;
}

struct Fixture {
    FakeNetwork network;
    LinkDriver driver{network, kBoth};
    uint32_t now = 1000;
    LinkInputs apply(const LinkPlan& wanted, const NetworkSettings& settings = site())
    {
        now += 100;
        return driver.apply(wanted, settings, now);
    }
    void assertCalls(const std::vector<std::string>& expected)
    {
        std::string got;
        std::string wanted;
        for (const std::string& call : network.calls) got += call + "; ";
        for (const std::string& call : expected) wanted += call + "; ";
        TEST_ASSERT_EQUAL_STRING(wanted.c_str(), got.c_str());
        network.calls.clear();
    }
};

static void test_interfaces_start_once()
{
    Fixture f;
    for (int i = 0; i < 50; ++i) f.apply(plan(true, true, true));
    f.assertCalls({"ethernet dhcp", "join site/site secret dhcp",
                   "open ESP32-PLC-BEEF/esp32plc"});
    for (int i = 0; i < 50; ++i) f.apply(plan(false, false, false));
    f.assertCalls({"ethernet stop", "leave", "close"});
}

static void test_inputs_come_from_what_runs()
{
    Fixture f;
    f.network.ethernet = ipv4(10, 0, 0, 2);
    f.network.wifi = ipv4(10, 0, 1, 2);
    f.network.clients = 2;
    LinkInputs inputs = f.apply(plan(false, false, false));
    TEST_ASSERT_FALSE(inputs.ethernetUp);
    TEST_ASSERT_FALSE(inputs.wifiUp);
    TEST_ASSERT_EQUAL(0, inputs.hotspotClients);
    TEST_ASSERT_EQUAL_HEX32(0, f.driver.addresses().plant);
    TEST_ASSERT_EQUAL_HEX32(0, f.driver.addresses().hotspot);
    inputs = f.apply(plan(true, true, true));
    TEST_ASSERT_TRUE(inputs.ethernetUp);
    TEST_ASSERT_TRUE(inputs.wifiUp);
    TEST_ASSERT_EQUAL(2, inputs.hotspotClients);
    TEST_ASSERT_EQUAL_HEX32(ipv4(10, 0, 0, 2), f.driver.addresses().plant);
    TEST_ASSERT_EQUAL_HEX32(ipv4(192, 168, 4, 1), f.driver.addresses().hotspot);
    f.network.ethernet = 0;  // cable out
    inputs = f.apply(plan(true, true, true));
    TEST_ASSERT_FALSE(inputs.ethernetUp);
    TEST_ASSERT_EQUAL_HEX32(ipv4(10, 0, 1, 2), f.driver.addresses().plant);
}

static void test_new_settings_apply_after_a_delay()
{
    Fixture f;
    NetworkSettings settings = site();
    f.apply(plan(true, true, true), settings);
    f.network.calls.clear();
    settings.ethernet.ip = {false, ipv4(10, 0, 0, 5), ipv4(255, 255, 255, 0), 0, 0};
    std::snprintf(settings.accessPoint.ssid, sizeof(settings.accessPoint.ssid), "mine");
    const uint32_t changed = f.now + 100;
    while (f.now + 100 - changed < plc::kApplyDelayMs) {
        f.apply(plan(true, true, true), settings);
        f.assertCalls({});
    }
    f.apply(plan(true, true, true), settings);
    // Everything that changed stops before anything starts again.
    f.assertCalls({"ethernet stop", "close", "ethernet 10.0.0.5", "open mine/esp32plc"});
    for (int i = 0; i < 30; ++i) f.apply(plan(true, true, true), settings);
    f.assertCalls({});
}

static void test_every_change_waits_again()
{
    Fixture f;
    NetworkSettings settings = site();
    f.apply(plan(true, false, false), settings);
    f.network.calls.clear();
    for (int i = 0; i < 20; ++i) {
        settings.ethernet.ip = {false, ipv4(10, 0, 0, static_cast<uint8_t>(10 + i)),
                                ipv4(255, 255, 255, 0), 0, 0};
        for (int j = 0; j < 5; ++j) f.apply(plan(true, false, false), settings);
        f.assertCalls({});
    }
}

static void test_a_failed_start_is_tried_again_after_a_pause()
{
    Fixture f;
    f.network.refuse = true;
    for (int i = 0; i < 10; ++i) f.apply(plan(true, false, true));
    f.assertCalls({"ethernet dhcp", "open ESP32-PLC-BEEF/esp32plc"});
    f.now += plc::kRetryStartMs;
    f.network.refuse = false;
    for (int i = 0; i < 10; ++i) f.apply(plan(true, false, true));
    f.assertCalls({"ethernet dhcp", "open ESP32-PLC-BEEF/esp32plc"});
    TEST_ASSERT_EQUAL_HEX32(ipv4(192, 168, 4, 1), f.driver.addresses().hotspot);
}

static void test_what_the_board_has_not_is_never_started()
{
    FakeNetwork network;
    LinkDriver wifiOnly(network, {false, true});
    wifiOnly.apply(plan(true, false, false), site(), 0);
    TEST_ASSERT_TRUE(network.calls.empty());
    LinkDriver wired(network, {true, false});
    wired.apply(plan(false, true, true), site(), 0);
    TEST_ASSERT_TRUE(network.calls.empty());
}

static void test_ethernet_forced_while_disabled_uses_dhcp()
{
    FakeNetwork network;
    LinkDriver wired(network, {true, false});
    NetworkSettings settings;
    settings.ethernet.enabled = false;
    settings.ethernet.ip = {false, 0, 0, 0, 0};  // never checked
    wired.apply(plan(true, false, false), settings, 0);
    TEST_ASSERT_EQUAL_STRING("ethernet dhcp", network.calls.at(0).c_str());
}

static void test_origin_of_a_connection()
{
    const plc::NetworkAddresses both = {ipv4(192, 168, 4, 1), ipv4(10, 0, 0, 2)};
    Origin origin = Origin::kPlant;
    TEST_ASSERT_TRUE(plc::originOf(both.hotspot, both, origin));
    TEST_ASSERT_TRUE(origin == Origin::kHotspot);
    TEST_ASSERT_TRUE(plc::originOf(both.plant, both, origin));
    TEST_ASSERT_TRUE(origin == Origin::kPlant);
    TEST_ASSERT_FALSE(plc::originOf(ipv4(10, 0, 0, 3), both, origin));
    TEST_ASSERT_FALSE(plc::originOf(0, both, origin));
    TEST_ASSERT_FALSE(plc::originOf(0, {}, origin));
    // The same address on both: the network that may be refused the web.
    const plc::NetworkAddresses same = {ipv4(192, 168, 4, 1), ipv4(192, 168, 4, 1)};
    TEST_ASSERT_TRUE(plc::originOf(same.plant, same, origin));
    TEST_ASSERT_TRUE(origin == Origin::kPlant);
}

// A board is no router: an interface takes only what is sent to it.
static void test_packets_for_this_interface_only()
{
    const uint32_t address = ipv4(192, 168, 4, 1);
    const uint32_t mask = ipv4(255, 255, 255, 0);
    for (const uint32_t destination :
         {address, ipv4(255, 255, 255, 255), ipv4(192, 168, 4, 255), ipv4(224, 0, 0, 251),
          ipv4(239, 255, 255, 250)}) {
        TEST_ASSERT_TRUE(plc::forThisInterface(destination, address, mask));
    }
    for (const uint32_t destination :
         {ipv4(10, 0, 0, 7), ipv4(10, 0, 0, 2), ipv4(192, 168, 4, 2), ipv4(192, 168, 5, 255),
          ipv4(10, 0, 0, 255), ipv4(240, 0, 0, 1), uint32_t{0}}) {
        TEST_ASSERT_FALSE(plc::forThisInterface(destination, address, mask));
    }
    // An interface without an address takes what gives it one, and nothing else.
    TEST_ASSERT_TRUE(plc::forThisInterface(ipv4(255, 255, 255, 255), 0, 0));
    TEST_ASSERT_TRUE(plc::forThisInterface(ipv4(10, 0, 0, 7), 0, 0, true));
    for (const uint32_t destination :
         {ipv4(10, 0, 0, 7), ipv4(192, 168, 4, 1), ipv4(192, 168, 4, 2), uint32_t{0},
          ipv4(224, 0, 0, 1)}) {
        TEST_ASSERT_FALSE(plc::forThisInterface(destination, 0, 0));
    }
    // Not even an offer may head for the access point or its visitors.
    TEST_ASSERT_FALSE(plc::forThisInterface(ipv4(192, 168, 4, 1), 0, 0, true));
    TEST_ASSERT_FALSE(plc::forThisInterface(ipv4(192, 168, 4, 9), 0, 0, true));
    // An interface with an address gives an offer no other way in.
    TEST_ASSERT_FALSE(plc::forThisInterface(ipv4(10, 0, 0, 7), address, mask, true));
    // Without a mask there is no broadcast of a subnet.
    TEST_ASSERT_FALSE(plc::forThisInterface(ipv4(10, 255, 255, 255), ipv4(10, 0, 0, 1), 0));
}

static void test_a_plant_address_taken_by_the_hotspot_counts_as_none()
{
    Fixture f;
    f.network.ethernet = ipv4(192, 168, 4, 1);
    LinkInputs inputs = f.apply(plan(true, false, true));
    TEST_ASSERT_FALSE(inputs.ethernetUp);
    TEST_ASSERT_EQUAL_HEX32(0, f.driver.addresses().plant);
    TEST_ASSERT_TRUE(f.driver.addressConflict());
    // The interface does not stay up with such an address.
    TEST_ASSERT_FALSE(f.network.ethernetOn);
    TEST_ASSERT_TRUE(f.network.hotspotOn);
    f.network.calls.clear();
    for (int i = 0; i < 100; ++i) f.apply(plan(true, false, true));
    f.assertCalls({});
    TEST_ASSERT_TRUE(f.driver.addressConflict());
    // Tried again much later; a sound address then ends the matter.
    f.network.ethernet = ipv4(192, 168, 5, 2);
    f.now += plc::kConflictRetryMs;
    inputs = f.apply(plan(true, false, true));
    f.assertCalls({"ethernet dhcp"});
    TEST_ASSERT_TRUE(inputs.ethernetUp);
    TEST_ASSERT_FALSE(f.driver.addressConflict());
}

static void test_a_wifi_network_that_gives_such_an_address_is_left()
{
    Fixture f;
    f.network.wifi = ipv4(192, 168, 4, 77);
    const LinkInputs inputs = f.apply(plan(false, true, true));
    TEST_ASSERT_FALSE(inputs.wifiUp);
    TEST_ASSERT_FALSE(f.network.wifiOn);
    TEST_ASSERT_TRUE(f.driver.addressConflict());
    for (int i = 0; i < 100; ++i) f.apply(plan(false, true, true));
    TEST_ASSERT_FALSE(f.network.wifiOn);
}

static void test_random_plans_leave_the_interfaces_as_asked()
{
    Rng rng(seed);
    Fixture f;
    NetworkSettings settings = site();
    for (int step = 0; step < 20000; ++step) {
        if (rng.below(200) == 0) {
            settings.wifi.password[0] = static_cast<char>('a' + rng.below(26));
        }
        const LinkPlan wanted =
            plan(rng.below(10) != 0, rng.below(10) != 0, rng.below(10) != 0);
        f.network.refuse = rng.below(20) == 0;
        f.apply(wanted, settings);
        f.network.calls.clear();
    }
    f.network.refuse = false;
    f.now += plc::kRetryStartMs + plc::kApplyDelayMs;
    for (int i = 0; i < 20; ++i) {
        f.now += 1000;
        f.apply(plan(true, false, true), settings);
    }
    TEST_ASSERT_TRUE(f.network.ethernetOn);
    TEST_ASSERT_FALSE(f.network.wifiOn);
    TEST_ASSERT_TRUE(f.network.hotspotOn);
}

int main()
{
    seed = testSeed(0x00D11E55u);
    UNITY_BEGIN();
    RUN_TEST(test_interfaces_start_once);
    RUN_TEST(test_inputs_come_from_what_runs);
    RUN_TEST(test_new_settings_apply_after_a_delay);
    RUN_TEST(test_every_change_waits_again);
    RUN_TEST(test_a_failed_start_is_tried_again_after_a_pause);
    RUN_TEST(test_what_the_board_has_not_is_never_started);
    RUN_TEST(test_ethernet_forced_while_disabled_uses_dhcp);
    RUN_TEST(test_origin_of_a_connection);
    RUN_TEST(test_packets_for_this_interface_only);
    RUN_TEST(test_a_plant_address_taken_by_the_hotspot_counts_as_none);
    RUN_TEST(test_a_wifi_network_that_gives_such_an_address_is_left);
    RUN_TEST(test_random_plans_leave_the_interfaces_as_asked);
    return UNITY_END();
}
