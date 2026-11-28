// Share of the network connections between the web and the services.
#include <plc/connection_budget.h>
#include <unity.h>

#include <cstdio>
#include <initializer_list>

#include "../common/random.h"

using plc::BudgetStatus;
using plc::ConnectionPlan;
using plc::ConnectionRequest;
using plc::kMaxNetworkServices;
using plc::kNoService;
using plc::planConnections;

static uint32_t seed = 0;

void setUp() {}
void tearDown() {}

// 16 connections, 3 kept for the system, 3 for the web.
static ConnectionRequest request(std::initializer_list<uint8_t> services)
{
    ConnectionRequest result;
    result.totalSockets = 16;
    result.reservedSockets = 3;
    result.webSockets = 3;
    for (uint8_t sockets : services) {
        if (result.serviceCount < kMaxNetworkServices) {
            result.serviceSockets[result.serviceCount] = sockets;
        }
        ++result.serviceCount;
    }
    return result;
}

static void assertServed(const ConnectionPlan& plan, std::initializer_list<bool> expected)
{
    size_t i = 0;
    for (bool served : expected) {
        TEST_ASSERT_EQUAL(served, plan.served[i]);
        ++i;
    }
    for (; i < kMaxNetworkServices; ++i) TEST_ASSERT_FALSE(plan.served[i]);
}

static void test_web_alone()
{
    const ConnectionPlan plan = planConnections(request({}));
    TEST_ASSERT_TRUE(plan.status == BudgetStatus::kFits);
    TEST_ASSERT_TRUE(plan.webServed);
    TEST_ASSERT_EQUAL(13, plan.available);
    TEST_ASSERT_EQUAL(3, plan.requested);
    TEST_ASSERT_EQUAL(3, plan.used);
    TEST_ASSERT_EQUAL(kNoService, plan.firstRefused);
    assertServed(plan, {});
}

static void test_every_service_fits_exactly()
{
    const ConnectionPlan plan = planConnections(request({5, 3, 2}));
    TEST_ASSERT_TRUE(plan.status == BudgetStatus::kFits);
    TEST_ASSERT_EQUAL(13, plan.requested);
    TEST_ASSERT_EQUAL(13, plan.used);
    TEST_ASSERT_EQUAL(kNoService, plan.firstRefused);
    assertServed(plan, {true, true, true});
}

static void test_one_connection_too_many_refuses_the_last_service()
{
    const ConnectionPlan plan = planConnections(request({5, 3, 3}));
    TEST_ASSERT_TRUE(plan.status == BudgetStatus::kOverBudget);
    TEST_ASSERT_TRUE(plan.webServed);
    TEST_ASSERT_EQUAL(13, plan.available);
    TEST_ASSERT_EQUAL(14, plan.requested);
    TEST_ASSERT_EQUAL(11, plan.used);
    TEST_ASSERT_EQUAL(2, plan.firstRefused);
    assertServed(plan, {true, true, false});
}

static void test_service_is_served_whole_or_not_at_all()
{
    const ConnectionPlan plan = planConnections(request({11}));
    TEST_ASSERT_TRUE(plan.status == BudgetStatus::kOverBudget);
    TEST_ASSERT_EQUAL(3, plan.used);
    assertServed(plan, {false});
}

static void test_a_smaller_service_after_a_refused_one_is_served()
{
    const ConnectionPlan plan = planConnections(request({5, 8, 4, 2}));
    TEST_ASSERT_TRUE(plan.status == BudgetStatus::kOverBudget);
    TEST_ASSERT_EQUAL(1, plan.firstRefused);
    TEST_ASSERT_EQUAL(22, plan.requested);
    TEST_ASSERT_EQUAL(12, plan.used);
    assertServed(plan, {true, false, true, false});
}

static void test_priority_is_the_order_of_the_list()
{
    const ConnectionPlan first = planConnections(request({6, 7}));
    assertServed(first, {true, false});
    const ConnectionPlan second = planConnections(request({7, 6}));
    assertServed(second, {true, false});
    TEST_ASSERT_EQUAL(10, second.used);
}

static void test_a_disabled_service_is_neither_served_nor_refused()
{
    const ConnectionPlan plan = planConnections(request({0, 10, 0}));
    TEST_ASSERT_TRUE(plan.status == BudgetStatus::kFits);
    TEST_ASSERT_EQUAL(kNoService, plan.firstRefused);
    assertServed(plan, {false, true, false});
}

static void test_the_web_is_served_before_a_large_service()
{
    const ConnectionPlan plan = planConnections(request({13}));
    TEST_ASSERT_TRUE(plan.webServed);
    assertServed(plan, {false});
}

static void test_largest_values_do_not_wrap()
{
    ConnectionRequest wanted = request({});
    wanted.serviceCount = kMaxNetworkServices;
    for (uint8_t& sockets : wanted.serviceSockets) sockets = 255;
    const ConnectionPlan plan = planConnections(wanted);
    TEST_ASSERT_TRUE(plan.status == BudgetStatus::kOverBudget);
    TEST_ASSERT_EQUAL(3 + 255 * static_cast<int>(kMaxNetworkServices), plan.requested);
    TEST_ASSERT_EQUAL(3, plan.used);
}

static void test_web_that_does_not_fit_serves_nothing()
{
    ConnectionRequest wanted = request({1});
    wanted.totalSockets = 5;
    const ConnectionPlan plan = planConnections(wanted);
    TEST_ASSERT_TRUE(plan.status == BudgetStatus::kNoRoomForWeb);
    TEST_ASSERT_FALSE(plan.webServed);
    TEST_ASSERT_EQUAL(2, plan.available);
    TEST_ASSERT_EQUAL(4, plan.requested);
    TEST_ASSERT_EQUAL(0, plan.used);
    assertServed(plan, {false});
}

static void test_reserve_above_the_total_leaves_nothing()
{
    ConnectionRequest wanted = request({});
    wanted.totalSockets = 2;
    wanted.reservedSockets = 9;
    const ConnectionPlan plan = planConnections(wanted);
    TEST_ASSERT_TRUE(plan.status == BudgetStatus::kNoRoomForWeb);
    TEST_ASSERT_EQUAL(0, plan.available);
}

static void test_the_web_cannot_be_disabled()
{
    ConnectionRequest wanted = request({2});
    wanted.webSockets = 0;
    const ConnectionPlan plan = planConnections(wanted);
    TEST_ASSERT_TRUE(plan.status == BudgetStatus::kInvalidRequest);
    TEST_ASSERT_FALSE(plan.webServed);
    assertServed(plan, {false});
}

static void test_too_many_services_still_serve_the_web()
{
    ConnectionRequest wanted = request({1});
    wanted.serviceCount = kMaxNetworkServices + 1;
    const ConnectionPlan plan = planConnections(wanted);
    TEST_ASSERT_TRUE(plan.status == BudgetStatus::kInvalidRequest);
    TEST_ASSERT_TRUE(plan.webServed);
    TEST_ASSERT_EQUAL(3, plan.used);
    assertServed(plan, {});
}

static void test_entries_beyond_the_count_are_ignored()
{
    ConnectionRequest wanted = request({2});
    wanted.serviceSockets[1] = 200;
    const ConnectionPlan plan = planConnections(wanted);
    TEST_ASSERT_TRUE(plan.status == BudgetStatus::kFits);
    TEST_ASSERT_EQUAL(5, plan.requested);
    assertServed(plan, {true});
}

static void test_random_requests_keep_the_rules()
{
    Rng rng(seed);
    for (int round = 0; round < 20000; ++round) {
        ConnectionRequest wanted;
        wanted.totalSockets = static_cast<uint8_t>(rng.below(40));
        wanted.reservedSockets = static_cast<uint8_t>(rng.below(8));
        wanted.webSockets = static_cast<uint8_t>(1 + rng.below(6));
        wanted.serviceCount = static_cast<uint8_t>(rng.below(kMaxNetworkServices + 1));
        for (uint8_t& sockets : wanted.serviceSockets) {
            sockets = static_cast<uint8_t>(rng.below(12));
        }
        char message[48];
        std::snprintf(message, sizeof(message), "seed 0x%08lX round %d",
                      static_cast<unsigned long>(seed), round);

        const ConnectionPlan plan = planConnections(wanted);
        const int available = wanted.totalSockets > wanted.reservedSockets
                                  ? wanted.totalSockets - wanted.reservedSockets
                                  : 0;
        const bool web = wanted.webSockets <= available;
        int requested = wanted.webSockets;
        int used = web ? wanted.webSockets : 0;
        int refused = kNoService;
        for (size_t i = 0; i < kMaxNetworkServices; ++i) {
            const int sockets = i < wanted.serviceCount ? wanted.serviceSockets[i] : 0;
            requested += sockets;
            const bool served = web && sockets != 0 && used + sockets <= available;
            TEST_ASSERT_EQUAL_MESSAGE(served, plan.served[i], message);
            if (served) used += sockets;
            if (web && sockets != 0 && !served && refused == kNoService) {
                refused = static_cast<int>(i);
            }
        }
        TEST_ASSERT_EQUAL_MESSAGE(web, plan.webServed, message);
        TEST_ASSERT_EQUAL_MESSAGE(available, plan.available, message);
        TEST_ASSERT_EQUAL_MESSAGE(requested, plan.requested, message);
        TEST_ASSERT_EQUAL_MESSAGE(used, plan.used, message);
        TEST_ASSERT_EQUAL_MESSAGE(refused, plan.firstRefused, message);
        const BudgetStatus status = !web ? BudgetStatus::kNoRoomForWeb
                                    : requested <= available ? BudgetStatus::kFits
                                                             : BudgetStatus::kOverBudget;
        TEST_ASSERT_TRUE_MESSAGE(status == plan.status, message);
    }
}

int main()
{
    seed = testSeed(0x00C0447Bu);
    UNITY_BEGIN();
    RUN_TEST(test_web_alone);
    RUN_TEST(test_every_service_fits_exactly);
    RUN_TEST(test_one_connection_too_many_refuses_the_last_service);
    RUN_TEST(test_service_is_served_whole_or_not_at_all);
    RUN_TEST(test_a_smaller_service_after_a_refused_one_is_served);
    RUN_TEST(test_priority_is_the_order_of_the_list);
    RUN_TEST(test_a_disabled_service_is_neither_served_nor_refused);
    RUN_TEST(test_the_web_is_served_before_a_large_service);
    RUN_TEST(test_largest_values_do_not_wrap);
    RUN_TEST(test_web_that_does_not_fit_serves_nothing);
    RUN_TEST(test_reserve_above_the_total_leaves_nothing);
    RUN_TEST(test_the_web_cannot_be_disabled);
    RUN_TEST(test_too_many_services_still_serve_the_web);
    RUN_TEST(test_entries_beyond_the_count_are_ignored);
    RUN_TEST(test_random_requests_keep_the_rules);
    return UNITY_END();
}
