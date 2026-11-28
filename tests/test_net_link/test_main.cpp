// Choice of the links: plant network first, else the access point of the board.
#include <plc/link_policy.h>
#include <unity.h>

#include <cstdio>
#include <initializer_list>

#include "../common/random.h"

using plc::LinkInputs;
using plc::LinkPlan;
using plc::LinkPolicy;
using plc::NetworkHardware;
using plc::NetworkSettings;
using plc::PlantLink;
using plc::WebAccess;

static uint32_t seed = 0;

void setUp() {}
void tearDown() {}

static constexpr NetworkHardware kBoth = {true, true};
static constexpr NetworkHardware kWifiOnly = {false, true};
static constexpr NetworkHardware kWired = {true, false};

// After the first configuration: Ethernet and a Wi-Fi network, web on the plant network,
// hotspot after 30 s, a new try every 60 s.
static NetworkSettings configured()
{
    NetworkSettings settings;
    settings.configured = true;
    settings.ethernetConfirmed = true;
    settings.wifiConfirmed = true;
    settings.wifi.enabled = true;
    std::snprintf(settings.wifi.ssid, sizeof(settings.wifi.ssid), "plant");
    return settings;
}

// A policy driven by a clock, one look every 100 ms.
struct Station {
    LinkPolicy policy;
    LinkInputs inputs;
    uint32_t now = 1000;
    LinkPlan plan;

    Station(NetworkHardware hardware, const NetworkSettings& settings)
        : policy(hardware, settings)
    {
        look();
    }
    void look() { plan = policy.update(inputs, now); }
    // Lets the time pass, with a last look at the end of it.
    void wait(uint32_t ms)
    {
        while (ms > 0) {
            const uint32_t step = ms < 100 ? ms : 100;
            now += step;
            ms -= step;
            look();
        }
    }
};

static void assertPlant(PlantLink expected, const LinkPlan& plan)
{
    TEST_ASSERT_EQUAL(static_cast<int>(expected), static_cast<int>(plan.plant));
}

static void test_new_board_has_only_its_hotspot()
{
    Station station(kBoth, NetworkSettings{});
    station.inputs.ethernetUp = true;  // a cable, or a leftover
    station.inputs.wifiUp = true;
    station.wait(3600000);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    TEST_ASSERT_TRUE(station.plan.webOnHotspot);
    TEST_ASSERT_FALSE(station.plan.webOnPlant);
    TEST_ASSERT_FALSE(station.plan.ethernet);
    TEST_ASSERT_FALSE(station.plan.wifi);
    assertPlant(PlantLink::kNone, station.plan);
}

static void test_wifi_settings_count_only_once_configured()
{
    NetworkSettings settings = configured();
    settings.configured = false;
    Station station(kBoth, settings);
    TEST_ASSERT_FALSE(station.plan.wifi);
    TEST_ASSERT_FALSE(station.plan.ethernet);
    TEST_ASSERT_TRUE(station.plan.hotspot);
}

static void test_plant_network_found_in_time_keeps_the_hotspot_closed()
{
    Station station(kBoth, configured());
    TEST_ASSERT_TRUE(station.plan.ethernet);
    TEST_ASSERT_TRUE(station.plan.wifi);
    TEST_ASSERT_FALSE(station.plan.hotspot);
    TEST_ASSERT_FALSE(station.plan.webOnPlant);
    station.wait(29000);
    station.inputs.ethernetUp = true;
    station.wait(3600000);
    TEST_ASSERT_FALSE(station.plan.hotspot);
    TEST_ASSERT_FALSE(station.plan.webOnHotspot);
    TEST_ASSERT_TRUE(station.plan.webOnPlant);
    assertPlant(PlantLink::kEthernet, station.plan);
}

static void test_hotspot_opens_after_the_delay()
{
    NetworkSettings settings = configured();
    settings.fallbackS = 45;
    Station station(kBoth, settings);
    station.wait(44999);
    TEST_ASSERT_FALSE(station.plan.hotspot);
    station.wait(1);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    TEST_ASSERT_TRUE(station.plan.webOnHotspot);
    TEST_ASSERT_FALSE(station.plan.webOnPlant);
}

static void test_a_short_loss_does_not_open_the_hotspot()
{
    Station station(kBoth, configured());
    station.inputs.ethernetUp = true;
    station.wait(plc::kPlantStableMs + 100);
    for (int i = 0; i < 20; ++i) {
        station.inputs.ethernetUp = false;
        station.wait(29000);
        TEST_ASSERT_FALSE(station.plan.hotspot);
        station.inputs.ethernetUp = true;
        station.wait(plc::kPlantStableMs + 100);
    }
}

static void test_a_flapping_plant_network_opens_the_hotspot()
{
    // Never there long enough to be relied on, never gone for the whole delay.
    for (uint32_t up : {100u, 5000u, plc::kPlantStableMs - 100u}) {
        Station station(kBoth, configured());
        for (int i = 0; i < 4 && !station.plan.hotspot; ++i) {
            station.inputs.ethernetUp = false;
            station.wait(25000);
            if (station.plan.hotspot) break;
            station.inputs.ethernetUp = true;
            station.wait(up);
        }
        TEST_ASSERT_TRUE(station.plan.hotspot);
        // And stays open while it goes on.
        for (int i = 0; i < 20; ++i) {
            station.inputs.ethernetUp = true;
            station.wait(up);
            TEST_ASSERT_TRUE(station.plan.hotspot);
            station.inputs.ethernetUp = false;
            station.wait(25000);
            TEST_ASSERT_TRUE(station.plan.hotspot);
        }
    }
}

static void test_hotspot_never_opens_while_the_plant_network_is_there()
{
    Station station(kBoth, configured());
    station.wait(29000);
    station.inputs.ethernetUp = true;
    station.wait(5000);  // past the delay counted from the loss
    TEST_ASSERT_FALSE(station.plan.hotspot);
    station.inputs.ethernetUp = false;
    station.wait(100);
    TEST_ASSERT_TRUE(station.plan.hotspot);
}

static void test_hotspot_closes_once_the_plant_network_is_stable()
{
    Station station(kBoth, configured());
    station.wait(30000);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    station.inputs.ethernetUp = true;
    station.wait(100);
    TEST_ASSERT_TRUE(station.plan.webOnPlant);
    TEST_ASSERT_TRUE(station.plan.webOnHotspot);
    station.wait(9000);
    station.inputs.ethernetUp = false;  // starts the wait again
    station.wait(100);
    station.inputs.ethernetUp = true;
    station.wait(100);
    station.wait(plc::kPlantStableMs - 1);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    station.wait(1);
    TEST_ASSERT_FALSE(station.plan.hotspot);
    TEST_ASSERT_TRUE(station.plan.webOnPlant);
}

static void test_a_visitor_of_the_hotspot_delays_its_closing()
{
    Station station(kBoth, configured());
    station.wait(30000);
    station.inputs.hotspotClients = 1;
    station.inputs.ethernetUp = true;
    station.wait(100);
    station.wait(plc::kHotspotKeepMs - 1);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    station.wait(1);
    TEST_ASSERT_FALSE(station.plan.hotspot);
}

static void test_hotspot_closes_when_the_visitor_leaves()
{
    Station station(kBoth, configured());
    station.wait(30000);
    station.inputs.hotspotClients = 2;
    station.inputs.ethernetUp = true;
    station.wait(60000);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    station.inputs.hotspotClients = 0;
    station.wait(100);
    TEST_ASSERT_FALSE(station.plan.hotspot);
}

static void test_web_on_the_hotspot_only()
{
    NetworkSettings settings = configured();
    settings.web = WebAccess::kHotspot;
    Station station(kBoth, settings);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    TEST_ASSERT_TRUE(station.plan.ethernet);
    station.inputs.ethernetUp = true;
    station.wait(3600000);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    TEST_ASSERT_TRUE(station.plan.webOnHotspot);
    TEST_ASSERT_FALSE(station.plan.webOnPlant);
    assertPlant(PlantLink::kEthernet, station.plan);  // used by the other services
}

static void test_no_plant_interface_opens_the_hotspot_at_once()
{
    NetworkSettings settings = configured();
    settings.ethernet.enabled = false;
    settings.wifi.enabled = false;
    Station station(kBoth, settings);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    TEST_ASSERT_FALSE(station.plan.ethernet);
    TEST_ASSERT_FALSE(station.plan.wifi);
}

static void test_disabled_interfaces_are_ignored()
{
    NetworkSettings settings = configured();
    settings.ethernet.enabled = false;
    Station station(kBoth, settings);
    station.inputs.ethernetUp = true;
    station.wait(30000);
    TEST_ASSERT_FALSE(station.plan.ethernet);
    assertPlant(PlantLink::kNone, station.plan);
    TEST_ASSERT_TRUE(station.plan.hotspot);

    settings = configured();
    settings.wifi.enabled = false;
    Station other(kBoth, settings);
    other.inputs.wifiUp = true;
    other.wait(30000);
    TEST_ASSERT_FALSE(other.plan.wifi);
    assertPlant(PlantLink::kNone, other.plan);
}

static void test_ethernet_comes_before_wifi()
{
    Station station(kBoth, configured());
    station.inputs.wifiUp = true;
    station.wait(100);
    assertPlant(PlantLink::kWifi, station.plan);
    TEST_ASSERT_TRUE(station.plan.wifi);
    station.inputs.ethernetUp = true;
    station.wait(100);
    assertPlant(PlantLink::kEthernet, station.plan);
    TEST_ASSERT_FALSE(station.plan.wifi);
    TEST_ASSERT_TRUE(station.plan.ethernet);
    station.inputs.ethernetUp = false;
    station.inputs.wifiUp = false;
    station.wait(100);
    TEST_ASSERT_TRUE(station.plan.wifi);  // tried at once
    assertPlant(PlantLink::kNone, station.plan);
}

static void test_wifi_is_tried_all_the_time_without_a_hotspot()
{
    NetworkSettings settings = configured();
    settings.fallbackS = 600;
    Station station(kWifiOnly, settings);
    for (int i = 0; i < 590; ++i) {
        station.wait(1000);
        TEST_ASSERT_TRUE(station.plan.wifi);
    }
}

static void test_wifi_is_tried_regularly_while_the_hotspot_is_open()
{
    Station station(kWifiOnly, configured());
    station.wait(30000);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    TEST_ASSERT_TRUE(station.plan.wifi);
    // The attempt under way ends, then one attempt after each pause.
    station.wait(plc::kJoinAttemptMs);
    TEST_ASSERT_FALSE(station.plan.wifi);
    for (int i = 0; i < 5; ++i) {
        station.wait(59800);
        TEST_ASSERT_FALSE(station.plan.wifi);
        station.wait(300);
        TEST_ASSERT_TRUE(station.plan.wifi);
        station.wait(plc::kJoinAttemptMs - 500);
        TEST_ASSERT_TRUE(station.plan.wifi);
        station.wait(400);
        TEST_ASSERT_FALSE(station.plan.wifi);
    }
}

static void test_a_visitor_of_the_hotspot_spaces_the_attempts()
{
    Station station(kWifiOnly, configured());
    station.wait(30000);
    station.inputs.hotspotClients = 1;
    station.wait(plc::kJoinAttemptMs);
    TEST_ASSERT_FALSE(station.plan.wifi);
    station.wait(plc::kHotspotKeepMs - 200);
    TEST_ASSERT_FALSE(station.plan.wifi);
    station.wait(200);
    TEST_ASSERT_TRUE(station.plan.wifi);
}

static void test_a_long_pause_chosen_by_the_user_is_kept()
{
    NetworkSettings settings = configured();
    settings.retryS = 3600;
    Station station(kWifiOnly, settings);
    station.wait(30000);
    station.inputs.hotspotClients = 1;
    station.wait(plc::kJoinAttemptMs);
    station.wait(3599000);
    TEST_ASSERT_FALSE(station.plan.wifi);
    station.wait(1100);
    TEST_ASSERT_TRUE(station.plan.wifi);
}

static void test_wifi_found_again_is_kept()
{
    Station station(kWifiOnly, configured());
    station.wait(120000);
    for (int i = 0; i < 2000 && !station.plan.wifi; ++i) station.wait(100);
    station.inputs.wifiUp = true;
    station.wait(3600000);
    TEST_ASSERT_TRUE(station.plan.wifi);
    TEST_ASSERT_FALSE(station.plan.hotspot);
    TEST_ASSERT_TRUE(station.plan.webOnPlant);
    assertPlant(PlantLink::kWifi, station.plan);
}

static void test_wifi_with_web_on_the_hotspot_is_tried_from_the_start()
{
    NetworkSettings settings = configured();
    settings.web = WebAccess::kHotspot;
    Station station(kWifiOnly, settings);
    TEST_ASSERT_TRUE(station.plan.wifi);
    station.wait(plc::kJoinAttemptMs);
    TEST_ASSERT_FALSE(station.plan.wifi);
    station.wait(60000);
    TEST_ASSERT_TRUE(station.plan.wifi);
}

static void test_board_without_ethernet()
{
    Station station(kWifiOnly, configured());
    station.inputs.ethernetUp = true;
    station.wait(30000);
    TEST_ASSERT_FALSE(station.plan.ethernet);
    assertPlant(PlantLink::kNone, station.plan);
    TEST_ASSERT_TRUE(station.plan.hotspot);
}

static void test_board_without_wifi_serves_the_web_on_ethernet()
{
    Station station(kWired, NetworkSettings{});
    TEST_ASSERT_TRUE(station.plan.ethernet);
    station.inputs.ethernetUp = true;
    station.wait(100);
    TEST_ASSERT_TRUE(station.plan.webOnPlant);
    TEST_ASSERT_FALSE(station.plan.hotspot);
    TEST_ASSERT_FALSE(station.plan.wifi);

    NetworkSettings settings = configured();
    settings.web = WebAccess::kHotspot;  // there is none
    settings.ethernet.enabled = false;   // nothing else could reach the board
    Station other(kWired, settings);
    other.inputs.ethernetUp = true;
    other.wait(3600000);
    TEST_ASSERT_TRUE(other.plan.webOnPlant);
    TEST_ASSERT_FALSE(other.plan.hotspot);
    TEST_ASSERT_FALSE(other.plan.wifi);
}

static void test_first_configuration_keeps_the_hotspot_until_the_plant_answers()
{
    Station station(kBoth, NetworkSettings{});
    station.inputs.hotspotClients = 1;
    station.wait(120000);
    station.policy.configure(configured());
    station.wait(100);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    TEST_ASSERT_TRUE(station.plan.ethernet);
    TEST_ASSERT_TRUE(station.plan.wifi);  // tried at once
    station.wait(120000);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    station.inputs.ethernetUp = true;
    station.inputs.hotspotClients = 0;
    station.wait(plc::kPlantStableMs + 200);
    TEST_ASSERT_FALSE(station.plan.hotspot);
}

static void test_new_settings_try_wifi_at_once()
{
    Station station(kWifiOnly, configured());
    station.wait(30000 + plc::kJoinAttemptMs);
    TEST_ASSERT_FALSE(station.plan.wifi);
    station.policy.configure(configured());
    station.wait(100);
    TEST_ASSERT_TRUE(station.plan.wifi);
}

static void test_back_to_factory_opens_the_hotspot()
{
    Station station(kBoth, configured());
    station.inputs.ethernetUp = true;
    station.wait(60000);
    TEST_ASSERT_FALSE(station.plan.hotspot);
    station.policy.configure(NetworkSettings{});
    station.wait(100);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    TEST_ASSERT_FALSE(station.plan.webOnPlant);
}

// A new setting may be wrong: the access point stays until the plant network has proved
// that it leads to the board.
static void test_unconfirmed_settings_keep_the_hotspot()
{
    NetworkSettings settings = configured();
    settings.ethernetConfirmed = false;
    settings.wifiConfirmed = false;
    Station station(kBoth, settings);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    station.inputs.ethernetUp = true;
    station.wait(3600000);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    TEST_ASSERT_TRUE(station.plan.webOnPlant);
    station.policy.confirm(PlantLink::kEthernet);  // somebody came through it
    station.wait(100);
    station.wait(plc::kPlantStableMs - 1);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    station.wait(1);
    TEST_ASSERT_FALSE(station.plan.hotspot);
    TEST_ASSERT_TRUE(station.plan.webOnPlant);
}

static void test_a_change_opens_the_hotspot_again()
{
    Station station(kBoth, configured());
    station.inputs.ethernetUp = true;
    station.wait(60000);
    TEST_ASSERT_FALSE(station.plan.hotspot);
    NetworkSettings changed = configured();
    changed.ethernetConfirmed = false;
    changed.wifiConfirmed = false;
    station.policy.configure(changed);
    station.wait(100);
    TEST_ASSERT_TRUE(station.plan.hotspot);
}

static void test_confirmation_changes_nothing_for_a_new_board()
{
    Station station(kBoth, NetworkSettings{});
    station.policy.confirm(PlantLink::kEthernet);
    station.wait(60000);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    TEST_ASSERT_FALSE(station.plan.webOnPlant);
}

// A login through one link says nothing of the other one.
static void test_each_link_is_confirmed_apart()
{
    NetworkSettings settings = configured();
    settings.ethernetConfirmed = false;
    settings.wifiConfirmed = false;
    Station station(kBoth, settings);
    station.inputs.wifiUp = true;
    station.wait(100);
    station.policy.confirm(PlantLink::kWifi);
    station.wait(plc::kPlantStableMs + 200);
    TEST_ASSERT_FALSE(station.plan.hotspot);
    station.inputs.ethernetUp = true;  // a cable, with an address nobody has tried
    station.wait(100);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    station.wait(3600000);
    TEST_ASSERT_TRUE(station.plan.hotspot);
    station.inputs.ethernetUp = false;  // back on the link that works
    station.wait(plc::kPlantStableMs + 200);
    TEST_ASSERT_FALSE(station.plan.hotspot);
    station.inputs.ethernetUp = true;
    station.wait(100);
    station.policy.confirm(PlantLink::kEthernet);
    station.wait(plc::kPlantStableMs + 200);
    TEST_ASSERT_FALSE(station.plan.hotspot);
}

static void test_a_confirmed_link_lost_waits_for_the_delay()
{
    NetworkSettings settings = configured();
    settings.wifiConfirmed = false;
    Station station(kBoth, settings);
    station.inputs.ethernetUp = true;
    station.wait(60000);
    station.inputs.ethernetUp = false;
    station.wait(29000);
    TEST_ASSERT_FALSE(station.plan.hotspot);
    station.wait(1100);
    TEST_ASSERT_TRUE(station.plan.hotspot);
}

static void test_confirming_no_link_changes_nothing()
{
    NetworkSettings settings = configured();
    settings.ethernetConfirmed = false;
    settings.wifiConfirmed = false;
    Station station(kBoth, settings);
    station.policy.confirm(PlantLink::kNone);
    station.wait(60000);
    TEST_ASSERT_TRUE(station.plan.hotspot);
}

// Opening, Wi-Fi tries and closing, each across the wrap of the counter.
static void test_the_clock_may_wrap()
{
    for (uint32_t before : {10000u, 30000u + 20000u, 30000u + 200000u}) {
        Station station(kWifiOnly, configured());
        station.now = 0xFFFFFFFFu - before;
        station.policy.configure(configured());
        station.look();
        station.wait(29999);
        TEST_ASSERT_FALSE(station.plan.hotspot);
        station.wait(1);
        TEST_ASSERT_TRUE(station.plan.hotspot);
        station.wait(plc::kJoinAttemptMs);
        for (int i = 0; i < 4; ++i) {
            TEST_ASSERT_FALSE(station.plan.wifi);
            station.wait(60000);
            TEST_ASSERT_TRUE(station.plan.wifi);
            station.wait(plc::kJoinAttemptMs);
        }
        station.inputs.wifiUp = true;
        station.wait(100);
        station.wait(plc::kPlantStableMs - 1);
        TEST_ASSERT_TRUE(station.plan.hotspot);
        station.wait(1);
        TEST_ASSERT_FALSE(station.plan.hotspot);
    }
}

static void test_random_histories_keep_the_rules()
{
    Rng rng(seed);
    for (int round = 0; round < 300; ++round) {
        const NetworkHardware hardware = {rng.below(4) != 0, rng.below(4) != 0};
        NetworkSettings settings = configured();
        settings.configured = rng.below(4) != 0;
        settings.ethernetConfirmed = rng.below(4) != 0;
        settings.wifiConfirmed = rng.below(4) != 0;
        settings.ethernet.enabled = rng.below(3) != 0;
        settings.wifi.enabled = rng.below(3) != 0;
        settings.web = rng.below(3) == 0 ? WebAccess::kHotspot : WebAccess::kPlant;
        settings.fallbackS = static_cast<uint16_t>(5 + rng.below(100));
        settings.retryS = static_cast<uint16_t>(10 + rng.below(100));
        LinkPolicy policy(hardware, settings);
        LinkInputs inputs;
        uint32_t now = rng.next();
        // Since the plant network was lost, until it is back for long enough.
        bool lost = false, up = false;
        uint32_t lostMs = 0, upMs = 0;
        for (int step = 0; step < 3000; ++step) {
            if (rng.below(40) == 0) inputs.ethernetUp = rng.below(2) != 0;
            if (rng.below(40) == 0) inputs.wifiUp = rng.below(2) != 0;
            if (rng.below(60) == 0) inputs.hotspotClients = static_cast<uint8_t>(rng.below(3));
            const uint32_t passed = 1 + rng.below(2000);
            now += passed;
            const LinkPlan plan = policy.update(inputs, now);
            char message[48];
            std::snprintf(message, sizeof(message), "seed 0x%08lX round %d step %d",
                          static_cast<unsigned long>(seed), round, step);

            const bool counts = settings.configured || !hardware.wifi;
            const bool wired = hardware.ethernet &&
                               (!hardware.wifi || (settings.ethernet.enabled && counts));
            const bool radio = hardware.wifi && settings.wifi.enabled && counts;
            const PlantLink plant = wired && inputs.ethernetUp ? PlantLink::kEthernet
                                    : radio && inputs.wifiUp   ? PlantLink::kWifi
                                                               : PlantLink::kNone;
            TEST_ASSERT_TRUE_MESSAGE(plan.plant == plant, message);
            TEST_ASSERT_EQUAL_MESSAGE(wired, plan.ethernet, message);
            if (plan.wifi) {
                TEST_ASSERT_TRUE_MESSAGE(radio && plant != PlantLink::kEthernet, message);
            }
            if (plant == PlantLink::kWifi) TEST_ASSERT_TRUE_MESSAGE(plan.wifi, message);
            TEST_ASSERT_EQUAL_MESSAGE(plan.hotspot, plan.webOnHotspot, message);
            if (!hardware.wifi) TEST_ASSERT_FALSE_MESSAGE(plan.hotspot, message);
            const bool webOnPlant =
                plant != PlantLink::kNone &&
                (!hardware.wifi || (settings.configured && settings.web == WebAccess::kPlant));
            TEST_ASSERT_EQUAL_MESSAGE(webOnPlant, plan.webOnPlant, message);
            const bool trusted =
                plant == PlantLink::kEthernet ? settings.ethernetConfirmed
                : plant == PlantLink::kWifi
                    ? settings.wifiConfirmed
                    : settings.ethernetConfirmed || settings.wifiConfirmed;
            if (hardware.wifi && (!settings.configured || !trusted ||
                                  settings.web == WebAccess::kHotspot || (!wired && !radio))) {
                TEST_ASSERT_TRUE_MESSAGE(plan.hotspot, message);
            }
            // Never out of reach for long, even with a network that comes and goes.
            if (plant == PlantLink::kNone) {
                up = false;
                if (!lost) lostMs = now;
                lost = true;
                if (hardware.wifi && now - lostMs >= settings.fallbackS * 1000u) {
                    TEST_ASSERT_TRUE_MESSAGE(plan.hotspot, message);
                }
            } else {
                if (!up) upMs = now;
                up = true;
                if (now - upMs >= plc::kPlantStableMs) lost = false;
            }
        }
    }
}

int main()
{
    seed = testSeed(0x00C011C5u);
    UNITY_BEGIN();
    RUN_TEST(test_new_board_has_only_its_hotspot);
    RUN_TEST(test_wifi_settings_count_only_once_configured);
    RUN_TEST(test_plant_network_found_in_time_keeps_the_hotspot_closed);
    RUN_TEST(test_hotspot_opens_after_the_delay);
    RUN_TEST(test_a_short_loss_does_not_open_the_hotspot);
    RUN_TEST(test_a_flapping_plant_network_opens_the_hotspot);
    RUN_TEST(test_hotspot_never_opens_while_the_plant_network_is_there);
    RUN_TEST(test_hotspot_closes_once_the_plant_network_is_stable);
    RUN_TEST(test_a_visitor_of_the_hotspot_delays_its_closing);
    RUN_TEST(test_hotspot_closes_when_the_visitor_leaves);
    RUN_TEST(test_web_on_the_hotspot_only);
    RUN_TEST(test_no_plant_interface_opens_the_hotspot_at_once);
    RUN_TEST(test_disabled_interfaces_are_ignored);
    RUN_TEST(test_ethernet_comes_before_wifi);
    RUN_TEST(test_wifi_is_tried_all_the_time_without_a_hotspot);
    RUN_TEST(test_wifi_is_tried_regularly_while_the_hotspot_is_open);
    RUN_TEST(test_a_visitor_of_the_hotspot_spaces_the_attempts);
    RUN_TEST(test_a_long_pause_chosen_by_the_user_is_kept);
    RUN_TEST(test_wifi_found_again_is_kept);
    RUN_TEST(test_wifi_with_web_on_the_hotspot_is_tried_from_the_start);
    RUN_TEST(test_board_without_ethernet);
    RUN_TEST(test_board_without_wifi_serves_the_web_on_ethernet);
    RUN_TEST(test_first_configuration_keeps_the_hotspot_until_the_plant_answers);
    RUN_TEST(test_new_settings_try_wifi_at_once);
    RUN_TEST(test_back_to_factory_opens_the_hotspot);
    RUN_TEST(test_unconfirmed_settings_keep_the_hotspot);
    RUN_TEST(test_a_change_opens_the_hotspot_again);
    RUN_TEST(test_confirmation_changes_nothing_for_a_new_board);
    RUN_TEST(test_each_link_is_confirmed_apart);
    RUN_TEST(test_a_confirmed_link_lost_waits_for_the_delay);
    RUN_TEST(test_confirming_no_link_changes_nothing);
    RUN_TEST(test_the_clock_may_wrap);
    RUN_TEST(test_random_histories_keep_the_rules);
    return UNITY_END();
}
