// ComponentHost command timeout: a running component is put at rest when the cycle stops
// giving orders, and the cycle learns of it when it comes back.
#include <plc/component_host.h>
#include <unity.h>

#include <cstdio>
#include <memory>

#include "../common/component_fixture.h"

using cf::Rig;
using cf::Spec;
using sim::Call;
using sim::SimComponent;
using Status = plc::UpdateStatus;

static std::unique_ptr<Rig> bench;
static Rig& rig() { return *bench; }

void setUp() { bench.reset(new Rig); }
void tearDown() { bench.reset(); }

static Spec actuator(uint32_t timeoutMs = 50, uint32_t periodMs = 10)
{
    Spec spec = cf::motorSpec();
    spec.commandTimeoutMs = timeoutMs;
    spec.periodMs = periodMs;
    return spec;
}

// Running, prepared and updated; the latest cycle is now.
static SimComponent& running(const Spec& spec)
{
    SimComponent& part = rig().add("m", spec);
    rig().bind();
    rig().input(0, 0, 100);
    rig().scan(true);
    rig().service();
    rig().clock.advanceMs(rig().period(0));
    rig().scan(true);
    rig().service();
    EXPECT_CALLS(part, 1, 1);
    EXPECT_SAFE_STATES(0, part);
    part.clearLog();
    return part;
}

// Services every millisecond for this long, without any cycle.
static void serviceFor(uint32_t ms)
{
    for (uint32_t i = 0; i < ms; ++i) rig().serviceAfter(1);
}

static void test_regular_cycles_keep_the_component_running()
{
    SimComponent& part = running(actuator(50));
    for (int i = 1; i <= 500; ++i) {
        rig().clock.advanceMs(1);
        if (i % 40 == 0) rig().scan(true);
        rig().service();
    }
    EXPECT_SAFE_STATES(0, part);
    EXPECT_CALLS(part, 0, 50);
}

static void test_a_silent_cycle_puts_the_component_at_rest_once()
{
    SimComponent& part = running(actuator(50));
    serviceFor(49);
    EXPECT_SAFE_STATES(0, part);
    serviceFor(2);
    EXPECT_SAFE_STATES(1, part);
    const size_t updates = part.updates();
    serviceFor(5000);
    EXPECT_SAFE_STATES(1, part);
    TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(updates), static_cast<int>(part.updates()),
                                  "no update until the cycle comes back");
    TEST_ASSERT_TRUE(part.log.back().call == Call::kSafeState);
}

static void test_the_timeout_does_not_wait_for_the_period()
{
    SimComponent& part = running(actuator(50, 60000));
    serviceFor(49);
    TEST_ASSERT_TRUE(part.log.empty());
    serviceFor(2);
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(part.log.size()));
    TEST_ASSERT_TRUE(part.log[0].call == Call::kSafeState);
}

static void test_updates_resume_with_the_cycle()
{
    SimComponent& part = running(actuator(50));
    serviceFor(200);
    for (int round = 1; round <= 3; ++round) {
        part.clearLog();
        rig().input(0, 0, 200 + round);
        rig().scan(true);
        rig().step();
        EXPECT_CALLS(part, 0, 1);
        EXPECT_SAFE_STATES(0, part);
        TEST_ASSERT_EQUAL_INT32(200 + round, part.lastUpdate().inputs[0]);
        // Silent again: at rest again.
        serviceFor(200);
        EXPECT_SAFE_STATES(1, part);
    }
}

// The age of the orders counts from the cycle that gave them, not from the first service
// call that finds them.
static void test_orders_already_old_are_not_applied()
{
    SimComponent& part = running(actuator(50));
    rig().input(0, 0, 999);
    rig().scan(true);
    rig().serviceAfter(500);
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(part.log.size()));
    TEST_ASSERT_TRUE(part.log[0].call == Call::kSafeState);
}

static void test_no_watch_when_the_timeout_is_zero()
{
    SimComponent& part = running(actuator(0));
    serviceFor(1000);
    rig().serviceAfter(100000000);
    EXPECT_SAFE_STATES(0, part);
    EXPECT_CALLS(part, 0, 101);
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
}

static void test_no_watch_when_stopped()
{
    for (bool updates : {false, true}) {
        setUp();
        Spec spec = actuator(50);
        spec.updatesWhenStopped = updates;
        SimComponent& part = running(spec);
        rig().scan(false);
        serviceFor(500);
        EXPECT_SAFE_STATES(1, part);  // leaving run, nothing more
        EXPECT_CALLS(part, 0, updates ? 50 : 0);
    }
}

static void test_no_watch_before_the_first_run()
{
    Spec spec = actuator(50);
    spec.updatesWhenStopped = true;
    SimComponent& part = rig().add("m", spec);
    rig().bind();
    rig().service();
    serviceFor(500);
    EXPECT_SAFE_STATES(1, part);  // after begin
    EXPECT_CALLS(part, 1, 50);
}

static void test_updates_when_stopped_does_not_exempt_a_running_component()
{
    Spec spec = actuator(50);
    spec.updatesWhenStopped = true;
    SimComponent& part = running(spec);
    serviceFor(60);
    EXPECT_SAFE_STATES(1, part);
    const size_t updates = part.updates();
    serviceFor(500);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(updates), static_cast<int>(part.updates()));
}

static void test_a_stop_after_a_silence()
{
    SimComponent& part = running(actuator(50));
    serviceFor(100);
    rig().scan(false);
    serviceFor(100);
    TEST_ASSERT_TRUE(part.safeStates() >= 1 && part.safeStates() <= 2);
    TEST_ASSERT_TRUE(part.updates() <= 5);
    part.clearLog();
    rig().scan(true);
    rig().step();
    EXPECT_CALLS(part, 0, 1);
}

static void expectWatchAcross(uint64_t startUs)
{
    rig().clock.setUs(startUs);
    SimComponent& part = running(actuator(50));
    for (int i = 0; i < 100; ++i) rig().runStep();
    EXPECT_SAFE_STATES(0, part);
    serviceFor(49);
    EXPECT_SAFE_STATES(0, part);
    serviceFor(2);
    EXPECT_SAFE_STATES(1, part);
}

static void test_watch_across_the_millisecond_wrap()
{
    // The latest cycle falls before the wrap, the timeout after it.
    expectWatchAcross((0x100000000ull - 1030) * 1000u);
}
static void test_watch_across_the_microsecond_wrap()
{
    expectWatchAcross(0x100000000ull - 1030000u);
}

static void test_a_huge_timeout()
{
    SimComponent& part = running(actuator(0xFFFFFFFFu));
    rig().serviceAfter(30u * 24u * 3600u * 1000u);
    EXPECT_SAFE_STATES(0, part);
    EXPECT_CALLS(part, 0, 1);
}

// The cycle runs on the other core right after the service has read the time: orders newer
// than that time are not old.
static void test_a_cycle_between_two_readings_of_the_service()
{
    for (int reading = 1; reading <= 6; ++reading) {
        setUp();
        SimComponent& part = running(actuator(50));
        rig().clock.advanceMs(10);
        rig().clock.arm(reading, [] {
            rig().clock.advanceMs(5);
            rig().scan(true);
        });
        rig().service();
        rig().clock.arm(0, nullptr);
        char message[48];
        std::snprintf(message, sizeof(message), "cycle during reading %d", reading);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, static_cast<int>(part.safeStates()), message);
        rig().runStep();
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, static_cast<int>(part.safeStates()), message);
        TEST_ASSERT_TRUE_MESSAGE(part.updates() >= 1, message);
    }
}

static void test_a_cycle_during_an_update_longer_than_the_timeout()
{
    SimComponent& part = running(actuator(50));
    part.updateUs = 80000;
    for (int i = 0; i < 10; ++i) {
        rig().clock.advanceMs(10);
        rig().scan(true);
        part.onUpdate = [](const int32_t*, int32_t*, bool) {
            rig().clock.advanceMs(1);
            rig().scan(true);
        };
        rig().service();
        part.onUpdate = nullptr;
    }
    // The cycle was silent during the last 80 ms of each call, and came back in time.
    rig().scan(true);
    part.updateUs = 0;
    rig().step();
    TEST_ASSERT_TRUE(part.updates() >= 11);
}

// ---- commands

static void test_a_silence_abandons_the_command()
{
    SimComponent& part = running(actuator(50));
    part.status = Status::kBusy;
    rig().execute(0, true);
    rig().scan(true);
    rig().runStep();
    TEST_ASSERT_TRUE(part.lastUpdate().start);
    rig().scan(true);
    EXPECT_COMMAND(rig(), 0, 1, 0);
    serviceFor(100);
    part.status = Status::kOk;
    part.clearLog();
    for (int i = 0; i < 5; ++i) rig().runStep();  // execute stays high: no new edge
    rig().scan(true);
    EXPECT_COMMAND(rig(), 0, 0, 0);
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(part.starts()));
    TEST_ASSERT_TRUE(part.updates() >= 4);
    // A new edge works.
    rig().execute(0, false);
    rig().scan(true);
    rig().execute(0, true);
    rig().scan(true);
    rig().runStep();
    rig().scan(true);
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(part.starts()));
    EXPECT_COMMAND(rig(), 0, 0, 1);
}

static void test_a_silence_drops_a_pending_command()
{
    SimComponent& part = running(actuator(50));
    rig().execute(0, true);
    rig().scan(true);  // the edge, then silence before the service takes it
    rig().serviceAfter(500);
    serviceFor(100);
    for (int i = 0; i < 5; ++i) rig().runStep();
    rig().scan(true);
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(part.starts()));
    EXPECT_COMMAND(rig(), 0, 0, 0);
}

// ---- what the cycle sees of its own silence

static Spec guarded(bool updatesWhenStopped = false)
{
    Spec spec = actuator(50);
    spec.critical = true;
    spec.updatesWhenStopped = updatesWhenStopped;
    return spec;
}

static void test_the_silence_shows_after_the_timeout_exactly()
{
    SimComponent& part = running(actuator(50));
    part.outputs = {5, 6};
    rig().runStep();
    serviceFor(50);
    EXPECT_SAFE_STATES(0, part);
    rig().look();
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    serviceFor(1);
    EXPECT_SAFE_STATES(1, part);
    rig().look();
    EXPECT_STATUS(rig(), 0, 0, cf::kNoCommand);
    EXPECT_COMMAND(rig(), 0, 0, 0);
    TEST_ASSERT_EQUAL_INT32(5, rig().out(0, 0));  // kept
    TEST_ASSERT_EQUAL_INT32(6, rig().out(0, 1));
    // It stays as long as the cycle does not come back.
    serviceFor(500);
    rig().look();
    EXPECT_STATUS(rig(), 0, 0, cf::kNoCommand);
    EXPECT_SAFE_STATES(1, part);
}

static void test_the_component_goes_on_without_a_new_begin()
{
    for (Status result : {Status::kOk, Status::kBusy}) {
        setUp();
        SimComponent& part = running(actuator(50));
        serviceFor(200);
        part.clearLog();
        part.status = result;
        part.outputs = {7, 8};
        rig().scan(true);  // the first cycle after the silence still sees it
        EXPECT_STATUS(rig(), 0, 0, cf::kNoCommand);
        rig().step();
        EXPECT_CALLS(part, 0, 1);
        EXPECT_SAFE_STATES(0, part);
        rig().scan(true);
        EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
        TEST_ASSERT_EQUAL_INT32(7, rig().out(0, 0));
    }
}

static void test_the_error_stays_until_an_update_succeeds()
{
    SimComponent& part = running(actuator(50, 100));
    serviceFor(60);
    EXPECT_SAFE_STATES(1, part);
    part.clearLog();
    rig().scan(true);
    rig().service();  // the cycle is back, the update is not due yet
    EXPECT_CALLS(part, 0, 0);
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 0, cf::kNoCommand);
    for (int i = 0; i < 10; ++i) {
        rig().clock.advanceMs(10);
        rig().scan(true);
        rig().service();
    }
    EXPECT_CALLS(part, 0, 1);
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
}

static void test_a_failed_update_after_a_silence()
{
    for (bool slow : {false, true}) {
        setUp();
        SimComponent& part = running(actuator(50));
        serviceFor(100);
        part.clearLog();
        if (slow) {
            part.updateUs = 200000;
        } else {
            part.next = {Status::kError};
        }
        rig().runStep();
        EXPECT_CALLS(part, 0, 1);
        EXPECT_SAFE_STATES(1, part);
        part.updateUs = 0;
        rig().scan(true);
        EXPECT_STATUS(rig(), 0, 0, slow ? cf::kTimeout : cf::kUpdateFailed);
        rig().serviceAfter(1000);
        EXPECT_CALLS(part, 1, 1);
    }
}

static void test_the_silence_of_a_critical_component_is_a_failure()
{
    SimComponent& part = running(guarded());
    rig().look();
    TEST_ASSERT_FALSE(rig().host->criticalFailure());
    rig().end(true);
    serviceFor(51);
    EXPECT_SAFE_STATES(1, part);
    rig().scan(true);
    TEST_ASSERT_TRUE(rig().host->criticalFailure());
    EXPECT_STATUS(rig(), 0, 0, cf::kNoCommand);
}

static void test_a_silence_is_not_a_failure_of_a_component_without_watch()
{
    Spec spec = guarded();
    spec.commandTimeoutMs = 0;
    running(spec);
    serviceFor(500);
    rig().scan(true);
    TEST_ASSERT_FALSE(rig().host->criticalFailure());
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
}

// The component recovers before the cycle looks: the failure still counts.
static void test_a_recovered_silence_is_not_lost()
{
    SimComponent& part = running(guarded());
    serviceFor(100);
    EXPECT_SAFE_STATES(1, part);
    rig().end(true);  // the cycle comes back without having looked
    rig().step();
    rig().look();
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    TEST_ASSERT_TRUE(rig().host->criticalFailure());
    // Forgotten by a new run.
    rig().end(false);
    rig().look();
    TEST_ASSERT_FALSE(rig().host->criticalFailure());
}

// Stopped, a component which does not update then cannot clear its error by an update; it
// must not keep a critical component in failure for ever.
static void test_a_stop_ends_the_error_of_a_silence()
{
    for (bool updates : {false, true}) {
        setUp();
        SimComponent& part = running(guarded(updates));
        serviceFor(100);
        rig().scan(true);
        TEST_ASSERT_TRUE(rig().host->criticalFailure());
        part.clearLog();
        for (int i = 0; i < 5; ++i) {
            rig().scan(false);
            rig().step();
        }
        rig().scan(false);
        TEST_ASSERT_EQUAL_INT32_MESSAGE(cf::kNoError, rig().error(0), "error in STOP");
        TEST_ASSERT_FALSE(rig().host->criticalFailure());
        EXPECT_CALLS(part, 0, updates ? 5 : 0);
        for (int i = 0; i < 5; ++i) {
            rig().runStep();
            TEST_ASSERT_FALSE_MESSAGE(rig().host->criticalFailure(), "in the new run");
        }
        TEST_ASSERT_TRUE(part.updates() >= 4);
        EXPECT_CALLS(part, 0, static_cast<int>(part.updates()));  // never prepared again
    }
}

// A component which is not prepared when the cycle falls silent is prepared at rest, and
// is not updated before the cycle comes back.
static void test_a_component_prepared_during_a_silence()
{
    Spec spec = guarded(true);
    SimComponent& part = rig().add("m", spec);
    rig().bind();
    part.beginOk = false;
    rig().scan(true);
    rig().service();
    part.beginOk = true;
    part.clearLog();
    serviceFor(999);
    EXPECT_CALLS(part, 0, 0);
    serviceFor(1);
    EXPECT_CALLS(part, 1, 0);
    TEST_ASSERT_TRUE_MESSAGE(part.log.back().call == Call::kSafeState, "at rest after begin");
    serviceFor(200);
    EXPECT_CALLS(part, 1, 0);
    rig().runStep();
    EXPECT_CALLS(part, 1, 1);
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
}

static void test_only_a_new_cycle_ends_a_silence_after_a_full_wrap()
{
    SimComponent& part = running(actuator(50));
    serviceFor(100);
    EXPECT_SAFE_STATES(1, part);
    part.clearLog();
    // The age of the orders, in 32 bits, is small again.
    rig().clock.advanceMs(0x100000000ull - 95);
    serviceFor(10);
    TEST_ASSERT_TRUE(part.log.empty());
    rig().look();
    EXPECT_STATUS(rig(), 0, 0, cf::kNoCommand);
}

static void expectSilenceShownAcross(uint64_t startUs)
{
    rig().clock.setUs(startUs);
    running(actuator(50));
    for (int i = 0; i < 100; ++i) rig().runStep();
    serviceFor(50);
    rig().look();
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    serviceFor(1);
    rig().look();
    EXPECT_STATUS(rig(), 0, 0, cf::kNoCommand);
}

static void test_the_shown_silence_across_the_millisecond_wrap()
{
    // The latest cycle falls before the wrap, the timeout after it.
    expectSilenceShownAcross((0x100000000ull - 1040) * 1000u);
}
static void test_the_shown_silence_across_the_microsecond_wrap()
{
    expectSilenceShownAcross(0x100000000ull - 1040000u);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_regular_cycles_keep_the_component_running);
    RUN_TEST(test_a_silent_cycle_puts_the_component_at_rest_once);
    RUN_TEST(test_the_timeout_does_not_wait_for_the_period);
    RUN_TEST(test_updates_resume_with_the_cycle);
    RUN_TEST(test_orders_already_old_are_not_applied);
    RUN_TEST(test_no_watch_when_the_timeout_is_zero);
    RUN_TEST(test_no_watch_when_stopped);
    RUN_TEST(test_no_watch_before_the_first_run);
    RUN_TEST(test_updates_when_stopped_does_not_exempt_a_running_component);
    RUN_TEST(test_a_stop_after_a_silence);
    RUN_TEST(test_watch_across_the_millisecond_wrap);
    RUN_TEST(test_watch_across_the_microsecond_wrap);
    RUN_TEST(test_a_huge_timeout);
    RUN_TEST(test_a_cycle_between_two_readings_of_the_service);
    RUN_TEST(test_a_cycle_during_an_update_longer_than_the_timeout);
    RUN_TEST(test_a_silence_abandons_the_command);
    RUN_TEST(test_a_silence_drops_a_pending_command);
    RUN_TEST(test_the_silence_shows_after_the_timeout_exactly);
    RUN_TEST(test_the_component_goes_on_without_a_new_begin);
    RUN_TEST(test_the_error_stays_until_an_update_succeeds);
    RUN_TEST(test_a_failed_update_after_a_silence);
    RUN_TEST(test_the_silence_of_a_critical_component_is_a_failure);
    RUN_TEST(test_a_silence_is_not_a_failure_of_a_component_without_watch);
    RUN_TEST(test_a_recovered_silence_is_not_lost);
    RUN_TEST(test_a_stop_ends_the_error_of_a_silence);
    RUN_TEST(test_a_component_prepared_during_a_silence);
    RUN_TEST(test_only_a_new_cycle_ends_a_silence_after_a_full_wrap);
    RUN_TEST(test_the_shown_silence_across_the_millisecond_wrap);
    RUN_TEST(test_the_shown_silence_across_the_microsecond_wrap);
    return UNITY_END();
}
