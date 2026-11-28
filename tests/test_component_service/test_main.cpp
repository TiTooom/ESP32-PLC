// ComponentHost::service: preparation, retries, periods, clock wraps, failures, rest after
// a failed begin, maximum call time (declared or default), kept outputs, and the
// independence of the two sides.
#include <plc/component_host.h>
#include <unity.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>

#include "../common/component_fixture.h"

using cf::Rig;
using cf::Spec;
using sim::Call;
using sim::SimComponent;
using Status = plc::UpdateStatus;

// Counts the allocations of the whole test program.
static size_t allocations = 0;
void* operator new(std::size_t size)
{
    ++allocations;
    void* memory = std::malloc(size != 0 ? size : 1);
    if (memory == nullptr) std::abort();
    return memory;
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

static std::unique_ptr<Rig> bench;
static Rig& rig() { return *bench; }

void setUp() { bench.reset(new Rig); }
void tearDown() { bench.reset(); }

static Spec sensor(uint32_t periodMs = 10, uint32_t maxCallMs = 0)
{
    Spec spec = cf::sensorSpec();
    spec.periodMs = periodMs;
    spec.maxCallMs = maxCallMs;
    return spec;
}

// A running sensor with the given values, bound as component 0.
static SimComponent& runningSensor(const Spec& spec, int32_t value = 41, int32_t high = 1)
{
    SimComponent& part = rig().add("s", spec);
    part.outputs = {value, high};
    rig().bind();
    rig().scan(true);
    return part;
}

static void expectOutputs(int32_t value, int32_t high, int line)
{
    rig().scan(true);
    UNITY_TEST_ASSERT_EQUAL_INT32(value, rig().out(0, 0), static_cast<UNITY_LINE_TYPE>(line),
                                  "first output");
    UNITY_TEST_ASSERT_EQUAL_INT32(high, rig().out(0, 1), static_cast<UNITY_LINE_TYPE>(line),
                                  "second output");
}

// No begin until `delayMs` after now, exactly one at that time.
static void expectRetryAfter(SimComponent& part, uint32_t delayMs, int line)
{
    const size_t before = part.begins();
    rig().service();
    rig().serviceAfter(delayMs - 1);
    UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(before), static_cast<int>(part.begins()),
                                static_cast<UNITY_LINE_TYPE>(line), "begin retried too early");
    rig().serviceAfter(1);
    UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(before + 1), static_cast<int>(part.begins()),
                                static_cast<UNITY_LINE_TYPE>(line), "begin not retried");
}

// ---- preparation

static void test_the_cycle_side_calls_no_component()
{
    SimComponent& motor = rig().add("m", cf::motorSpec());
    rig().bind();
    TEST_ASSERT_NOT_NULL(rig().host->find(cf::keyOf("Motor"), "m", 1));
    for (int i = 0; i < 100; ++i) {
        rig().clock.advanceMs(37);
        rig().execute(0, i % 2 == 0);
        rig().scan(i % 3 != 0);
        TEST_ASSERT_FALSE(rig().host->criticalFailure());
    }
    TEST_ASSERT_TRUE(motor.log.empty());
    // Seconds without any service: the cycle shows it, still without a call.
    EXPECT_STATUS(rig(), 0, 0, cf::kTimeout);
}

static void test_before_any_service_every_output_is_zero()
{
    rig().add("m", cf::motorSpec());
    rig().bind();
    for (int32_t& pin : rig().memory->pins[0]) pin = 0x7777;
    rig().look();
    TEST_ASSERT_EQUAL_INT32(0, rig().out(0, 0));
    TEST_ASSERT_EQUAL_INT32(0, rig().out(0, 1));
    EXPECT_COMMAND(rig(), 0, 0, 0);
    EXPECT_STATUS(rig(), 0, 0, cf::kNoError);
    TEST_ASSERT_FALSE(rig().host->criticalFailure());
}

static void test_first_service_calls_begin_only()
{
    rig().clock.setMs(0);
    SimComponent& part = runningSensor(sensor());
    rig().service();
    EXPECT_CALLS(part, 1, 0);
    EXPECT_SAFE_STATES(0, part);
}

static void test_begin_alone_does_not_make_the_component_valid()
{
    runningSensor(sensor());
    rig().service();
    expectOutputs(0, 0, __LINE__);
    EXPECT_STATUS(rig(), 0, 0, cf::kNoError);
}

static void test_one_call_at_most_per_service()
{
    SimComponent& part = runningSensor(sensor());
    for (int i = 0; i < 10; ++i) rig().service();
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(part.begins()));
    TEST_ASSERT_TRUE(part.updates() <= 1);
    for (int i = 0; i < 20; ++i) {
        rig().clock.advanceMs(1000);
        const size_t before = part.log.size();
        rig().service();
        TEST_ASSERT_EQUAL_INT(static_cast<int>(before + 1), static_cast<int>(part.log.size()));
    }
}

static void test_first_update_publishes()
{
    SimComponent& part = runningSensor(sensor());
    rig().ready();
    EXPECT_CALLS(part, 1, 1);
    expectOutputs(41, 1, __LINE__);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    part.outputs = {-7, 0};
    expectOutputs(41, 1, __LINE__);  // not before the next update
    rig().step();
    expectOutputs(-7, 0, __LINE__);
}

static void test_outputs_appear_at_the_next_beginscan()
{
    SimComponent& part = runningSensor(sensor());
    rig().ready();
    rig().look();
    TEST_ASSERT_EQUAL_INT32(41, rig().out(0, 0));
    part.outputs = {5, 0};
    rig().step();
    TEST_ASSERT_EQUAL_INT32_MESSAGE(41, rig().out(0, 0), "pins change in beginScan only");
    rig().end(true);
    TEST_ASSERT_EQUAL_INT32(41, rig().out(0, 0));
    rig().look();
    TEST_ASSERT_EQUAL_INT32(5, rig().out(0, 0));
}

static void test_busy_without_a_command_is_valid()
{
    SimComponent& part = runningSensor(sensor());
    part.status = Status::kBusy;
    rig().ready();
    expectOutputs(41, 1, __LINE__);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    TEST_ASSERT_FALSE(part.lastUpdate().start);
}

static void test_a_component_without_command_is_never_started()
{
    SimComponent& part = runningSensor(sensor());
    rig().ready();
    for (int i = 0; i < 20; ++i) {
        // Every pin of the instance, whatever it means.
        for (int32_t& pin : rig().memory->pins[0]) pin = i % 2;
        rig().end(true);
        rig().step();
    }
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(part.starts()));
}

// ---- period

static void test_updates_follow_the_period()
{
    SimComponent& part = runningSensor(sensor(25));
    rig().ready();
    for (int round = 0; round < 40; ++round) {
        const size_t before = part.updates();
        for (int ms = 1; ms < 25; ++ms) rig().serviceAfter(1);
        TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(before),
                                      static_cast<int>(part.updates()), "too early");
        rig().serviceAfter(1);
        TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(before + 1),
                                      static_cast<int>(part.updates()), "too late");
    }
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(part.begins()));
}

static void test_first_update_comes_within_one_period()
{
    SimComponent& part = runningSensor(sensor(100));
    rig().service();
    for (int ms = 0; ms < 100; ++ms) rig().serviceAfter(1);
    EXPECT_CALLS(part, 1, 1);
}

static void test_a_period_of_zero_is_one_millisecond()
{
    SimComponent& part = runningSensor(sensor(0));
    rig().ready();
    for (int i = 1; i <= 50; ++i) {
        rig().service();
        rig().service();
        TEST_ASSERT_EQUAL_INT(i, static_cast<int>(part.updates()));
        rig().clock.advanceMs(1);
        rig().service();
    }
}

static void test_a_late_service_does_not_catch_up()
{
    SimComponent& part = runningSensor(sensor(10));
    rig().ready();
    rig().clock.advanceMs(1005);
    for (int i = 0; i < 20; ++i) rig().service();
    TEST_ASSERT_EQUAL_INT(2, static_cast<int>(part.updates()));
    for (int ms = 0; ms < 10; ++ms) rig().serviceAfter(1);
    TEST_ASSERT_TRUE(part.updates() >= 3 && part.updates() <= 4);
}

static void expectPeriodAcross(uint64_t startUs)
{
    rig().clock.setUs(startUs);
    SimComponent& part = runningSensor(sensor(7, 3));
    rig().ready();
    part.updateUs = 2000;  // within the limit
    for (int i = 0; i < 60; ++i) {
        const size_t before = part.updates();
        rig().serviceAfter(4);  // 2 ms in the call and 4 here
        TEST_ASSERT_EQUAL_INT(static_cast<int>(before), static_cast<int>(part.updates()));
        rig().serviceAfter(3);
        TEST_ASSERT_EQUAL_INT(static_cast<int>(before + 1), static_cast<int>(part.updates()));
        rig().scan(true);
        EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    }
}

static void test_periods_across_the_millisecond_wrap()
{
    expectPeriodAcross((0x100000000ull - 150) * 1000u);
}
static void test_periods_across_the_microsecond_wrap()
{
    expectPeriodAcross(0x100000000ull - 150000u);
}

static void test_a_huge_period_does_not_repeat()
{
    SimComponent& part = runningSensor(sensor(0xFFFFFFFFu));
    rig().service();
    rig().service();
    for (int i = 0; i < 1000; ++i) rig().serviceAfter(3600u * 1000u);
    TEST_ASSERT_TRUE(part.updates() <= 1);
}

// ---- failed preparation

static void test_a_failed_begin_is_reported()
{
    SimComponent& part = runningSensor(sensor());
    part.beginOk = false;
    rig().service();
    expectOutputs(0, 0, __LINE__);
    EXPECT_STATUS(rig(), 0, 0, cf::kBeginFailed);
}

static void test_begin_is_retried_every_second()
{
    SimComponent& part = runningSensor(sensor());
    part.beginOk = false;
    rig().service();
    for (int round = 2; round <= 6; ++round) {
        for (int ms = 1; ms < 1000; ++ms) {
            if (ms % 25 == 0) rig().scan(true);
            rig().serviceAfter(1);
        }
        EXPECT_CALLS(part, round - 1, 0);
        rig().serviceAfter(1);
        EXPECT_CALLS(part, round, 0);
        rig().scan(true);
        EXPECT_STATUS(rig(), 0, 0, cf::kBeginFailed);
    }
}

static void expectRetryAcross(uint64_t startUs)
{
    rig().clock.setUs(startUs);
    SimComponent& part = runningSensor(sensor());
    part.beginOk = false;
    rig().service();
    for (int i = 0; i < 4; ++i) expectRetryAfter(part, 1000, __LINE__);
}

static void test_retry_across_the_millisecond_wrap()
{
    expectRetryAcross((0x100000000ull - 1500) * 1000u);
}
static void test_retry_across_the_microsecond_wrap()
{
    expectRetryAcross(0x100000000ull - 1500000u);
}

static void test_a_slow_failing_begin_is_not_retried_early()
{
    // Within its declared limit: a failure, not a timeout.
    SimComponent& part = runningSensor(sensor(10, 500));
    part.beginOk = false;
    part.beginUs = 300000;
    rig().service();  // returns 300 ms after its start
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 0, cf::kBeginFailed);
    rig().serviceAfter(699);
    EXPECT_CALLS(part, 1, 0);
    rig().serviceAfter(301);
    EXPECT_CALLS(part, 2, 0);
}

// A begin which fails may have left the hardware half prepared.
static void expectBeginThenRest(SimComponent& part, int line)
{
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT_EQUAL_INT(2, static_cast<int>(part.log.size()), at, "two calls");
    UNITY_TEST_ASSERT(part.log[0].call == Call::kBegin, at, "begin first");
    UNITY_TEST_ASSERT(part.log[1].call == Call::kSafeState, at, "safeState after it");
}

static void test_every_failed_begin_is_followed_by_safe_state()
{
    for (int mode = 0; mode < 3; ++mode) {  // running, stopped, no cycle yet
        setUp();
        Spec spec = sensor();
        spec.critical = mode == 0;
        SimComponent& part = rig().add("s", spec);
        rig().bind();
        if (mode != 2) rig().scan(mode == 0);
        part.beginOk = false;
        for (int round = 0; round < 5; ++round) {
            part.clearLog();
            rig().serviceAfter(round == 0 ? 0 : 1000);
            expectBeginThenRest(part, __LINE__);
            // Nothing more while it waits for the retry.
            part.clearLog();
            for (int i = 0; i < 9; ++i) rig().serviceAfter(100);
            TEST_ASSERT_TRUE(part.log.empty());
            rig().serviceAfter(100);
            expectBeginThenRest(part, __LINE__);
            rig().look();
            EXPECT_STATUS(rig(), 0, 0, cf::kBeginFailed);
        }
    }
}

static void test_a_failed_begin_after_a_failed_update()
{
    SimComponent& part = runningSensor(sensor());
    rig().ready();
    part.next = {Status::kError};
    rig().step();
    part.beginOk = false;
    part.clearLog();
    rig().serviceAfter(1000);
    expectBeginThenRest(part, __LINE__);
}

// Failed and too long at once: one safeState.
static void test_a_failed_and_slow_begin_rests_once()
{
    for (uint32_t limit : {0u, 5u}) {
        setUp();
        SimComponent& part = runningSensor(sensor(10, limit));
        part.beginOk = false;
        part.beginUs = 200000;
        rig().service();
        expectBeginThenRest(part, __LINE__);
        rig().scan(true);
        EXPECT_STATUS(rig(), 0, 0, cf::kTimeout);
    }
}

static void test_recovery_after_a_failed_begin()
{
    SimComponent& part = runningSensor(sensor());
    part.beginOk = false;
    rig().service();
    part.beginOk = true;
    rig().serviceAfter(1000);
    EXPECT_CALLS(part, 2, 0);
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 0, cf::kNoError);  // else a critical component could never recover
    rig().step();
    expectOutputs(41, 1, __LINE__);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
}

// ---- failed update

static void test_a_failed_update()
{
    SimComponent& part = runningSensor(sensor());
    rig().ready();
    part.clearLog();
    part.outputs = {999, 0};  // must be ignored
    part.status = Status::kError;
    rig().step();
    TEST_ASSERT_EQUAL_INT(2, static_cast<int>(part.log.size()));
    TEST_ASSERT_TRUE(part.log[0].call == Call::kUpdate);
    TEST_ASSERT_TRUE(part.log[1].call == Call::kSafeState);
    expectOutputs(41, 1, __LINE__);
    EXPECT_STATUS(rig(), 0, 0, cf::kUpdateFailed);
}

static void test_a_failed_component_waits_before_begin()
{
    SimComponent& part = runningSensor(sensor());
    rig().ready();
    part.next = {Status::kError};
    rig().step();
    part.clearLog();
    // The error stays visible long enough for any scan period.
    expectRetryAfter(part, 1000, __LINE__);
    EXPECT_CALLS(part, 1, 0);
    EXPECT_SAFE_STATES(0, part);
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 0, cf::kNoError);
    expectOutputs(41, 1, __LINE__);  // kept
    rig().step();
    expectOutputs(41, 1, __LINE__);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    EXPECT_CALLS(part, 1, 1);
}

static void test_failures_in_a_row()
{
    SimComponent& part = runningSensor(sensor());
    rig().ready();
    part.status = Status::kError;
    rig().step();
    for (int i = 0; i < 10; ++i) {
        expectRetryAfter(part, 1000, __LINE__);
        rig().step();
        rig().scan(true);
        EXPECT_STATUS(rig(), 0, 0, cf::kUpdateFailed);
    }
    EXPECT_CALLS(part, 11, 12);
    EXPECT_SAFE_STATES(11, part);
}

// What a refused call wrote never comes out, even if the next one writes nothing.
static void test_refused_outputs_do_not_leak()
{
    SimComponent& part = runningSensor(sensor());
    rig().ready();
    part.outputs = {999, 0};
    part.next = {Status::kError};
    rig().step();
    part.writes = false;
    rig().serviceAfter(1000);
    rig().step();
    EXPECT_CALLS(part, 2, 3);
    expectOutputs(41, 1, __LINE__);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
}

static void test_unwritten_outputs_keep_their_values()
{
    SimComponent& part = runningSensor(sensor());
    rig().ready();
    part.writes = false;
    for (int i = 0; i < 10; ++i) {
        rig().step();
        expectOutputs(41, 1, __LINE__);
    }
}

// ---- maximum call time

static void test_a_call_of_exactly_the_maximum_is_accepted()
{
    SimComponent& part = runningSensor(sensor(10, 5));
    part.beginUs = part.updateUs = 5000;
    rig().ready();
    expectOutputs(41, 1, __LINE__);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    EXPECT_SAFE_STATES(0, part);
}

static void test_a_slow_begin_is_a_timeout()
{
    for (bool result : {true, false}) {
        setUp();
        SimComponent& part = runningSensor(sensor(10, 5));
        part.beginOk = result;
        part.beginUs = 6000;
        rig().service();
        EXPECT_CALLS(part, 1, 0);
        EXPECT_SAFE_STATES(1, part);
        expectOutputs(0, 0, __LINE__);
        EXPECT_STATUS(rig(), 0, 0, cf::kTimeout);
        rig().step();
        EXPECT_CALLS(part, 1, 0);  // not prepared
        part.beginUs = 0;
        part.beginOk = true;
        rig().serviceAfter(1000);
        EXPECT_CALLS(part, 2, 0);
        rig().scan(true);
        rig().step();
        EXPECT_CALLS(part, 2, 1);
        expectOutputs(41, 1, __LINE__);
    }
}

static void test_a_slow_update_is_a_timeout()
{
    for (Status result : {Status::kOk, Status::kBusy, Status::kError}) {
        setUp();
        SimComponent& part = runningSensor(sensor(10, 5));
        rig().ready();
        part.clearLog();
        part.outputs = {999, 0};
        part.status = result;
        part.updateUs = 6000;
        rig().step();
        TEST_ASSERT_EQUAL_INT(2, static_cast<int>(part.log.size()));
        TEST_ASSERT_TRUE(part.log[1].call == Call::kSafeState);
        expectOutputs(41, 1, __LINE__);
        EXPECT_STATUS(rig(), 0, 0, cf::kTimeout);
        rig().step();
        EXPECT_CALLS(part, 0, 1);
        part.updateUs = 0;
        part.status = Status::kOk;
        rig().serviceAfter(1000);
        EXPECT_CALLS(part, 1, 1);
        rig().scan(true);
        EXPECT_STATUS(rig(), 0, 0, cf::kNoError);
        rig().step();
        expectOutputs(999, 0, __LINE__);
    }
}

static void test_a_slow_call_is_not_retried_early()
{
    SimComponent& part = runningSensor(sensor(10, 5));
    rig().ready();
    part.updateUs = 400000;
    rig().step();
    part.updateUs = 0;
    rig().serviceAfter(599);  // 999 ms after the start of the call
    EXPECT_CALLS(part, 1, 2);
    rig().serviceAfter(401);
    EXPECT_CALLS(part, 2, 2);
}

// No call is without a limit: a maximum of 0 stands for 100 ms.
static void test_a_maximum_of_zero_is_a_hundred_milliseconds()
{
    SimComponent& part = runningSensor(sensor(10, 0));
    part.beginUs = part.updateUs = 100000;
    rig().ready();
    expectOutputs(41, 1, __LINE__);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    EXPECT_SAFE_STATES(0, part);
}

static void test_a_begin_beyond_the_default_maximum()
{
    for (uint64_t durationUs : {100001ull, 101000ull, 3600ull * 1000000u}) {
        for (bool result : {true, false}) {
            setUp();
            SimComponent& part = runningSensor(sensor(10, 0));
            part.beginOk = result;
            part.beginUs = durationUs;
            rig().service();
            EXPECT_CALLS(part, 1, 0);
            EXPECT_SAFE_STATES(1, part);
            rig().scan(true);
            EXPECT_STATUS(rig(), 0, 0, cf::kTimeout);
            rig().step();
            EXPECT_CALLS(part, 1, 0);  // not prepared
        }
    }
}

static void test_an_update_beyond_the_default_maximum()
{
    for (uint64_t durationUs : {100001ull, 3600ull * 1000000u}) {
        for (Status result : {Status::kOk, Status::kBusy, Status::kError}) {
            setUp();
            SimComponent& part = runningSensor(sensor(10, 0));
            rig().ready();
            part.clearLog();
            part.outputs = {999, 0};
            part.status = result;
            part.updateUs = durationUs;
            rig().step();
            TEST_ASSERT_EQUAL_INT(2, static_cast<int>(part.log.size()));
            TEST_ASSERT_TRUE(part.log[1].call == Call::kSafeState);
            expectOutputs(41, 1, __LINE__);
            EXPECT_STATUS(rig(), 0, 0, cf::kTimeout);
        }
    }
}

// The default does not cap a declared maximum, nor replace a shorter one.
static void test_a_declared_maximum_replaces_the_default()
{
    SimComponent& slow = runningSensor(sensor(10, 200));
    slow.beginUs = slow.updateUs = 200000;
    rig().ready();
    expectOutputs(41, 1, __LINE__);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    slow.updateUs = 200001;
    rig().step();
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 0, cf::kTimeout);

    setUp();
    SimComponent& quick = runningSensor(sensor(10, 1));
    quick.beginUs = 1001;
    rig().service();
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 0, cf::kTimeout);
    EXPECT_SAFE_STATES(1, quick);
}

// A limit whose value in microseconds does not fit in 32 bits.
static void test_a_huge_maximum()
{
    for (uint32_t limit : {4294968u, 10000000u, 0xFFFFFFFFu}) {
        setUp();
        SimComponent& part = runningSensor(sensor(10, limit));
        part.beginUs = part.updateUs = 20000;
        rig().ready();
        expectOutputs(41, 1, __LINE__);
        EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
        EXPECT_SAFE_STATES(0, part);
    }
}

static void expectTimingAcross(uint64_t startUs)
{
    for (uint64_t durationUs : {2000u, 9000u}) {
        setUp();
        SimComponent& part = runningSensor(sensor(10, 5));
        rig().ready();
        part.updateUs = durationUs;
        rig().clock.setUs(startUs - 1000);  // the call crosses the wrap
        rig().scan(true);
        rig().service();
        EXPECT_CALLS(part, 1, 2);
        rig().scan(true);
        EXPECT_STATUS(rig(), 0, durationUs == 2000u ? 1 : 0,
                      durationUs == 2000u ? cf::kNoError : cf::kTimeout);
    }
}

static void test_call_time_across_the_wraps()
{
    expectTimingAcross(0x100000000ull);          // microseconds
    expectTimingAcross(0x100000000ull * 1000u);  // milliseconds
}

static void test_the_default_maximum_across_the_wraps()
{
    for (uint64_t wrapUs : {0x100000000ull, 0x100000000ull * 1000u}) {
        for (uint64_t durationUs : {100000u, 100001u}) {
            setUp();
            SimComponent& part = runningSensor(sensor(10, 0));
            rig().ready();
            part.updateUs = durationUs;
            rig().clock.setUs(wrapUs - 50000);  // the call crosses the wrap
            rig().scan(true);
            rig().service();
            EXPECT_CALLS(part, 1, 2);
            rig().scan(true);
            EXPECT_STATUS(rig(), 0, durationUs == 100000u ? 1 : 0,
                          durationUs == 100000u ? cf::kNoError : cf::kTimeout);
        }
    }
}

// ---- several components

static void test_service_all_and_independence()
{
    SimComponent& broken = rig().add("broken", sensor(10, 5));
    SimComponent& slow = rig().add("slow", sensor(10, 0));
    SimComponent& good = rig().add("good", sensor(10, 5));
    broken.beginOk = false;
    slow.updateUs = 50000;
    good.outputs = {3, 1};
    rig().bind();
    rig().scan(true);
    rig().host->serviceAll();
    EXPECT_CALLS(broken, 1, 0);
    EXPECT_CALLS(slow, 1, 0);
    EXPECT_CALLS(good, 1, 0);
    rig().clock.advanceMs(10);
    rig().host->serviceAll();
    EXPECT_CALLS(broken, 1, 0);
    EXPECT_CALLS(slow, 1, 1);
    EXPECT_CALLS(good, 1, 1);
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 0, cf::kBeginFailed);
    EXPECT_STATUS(rig(), 1, 1, cf::kNoError);
    EXPECT_STATUS(rig(), 2, 1, cf::kNoError);  // the time of the slow one is not its own
    TEST_ASSERT_EQUAL_INT32(3, rig().out(2, 0));
}

static void test_service_serves_one_component()
{
    SimComponent& a = rig().add("a", sensor());
    SimComponent& b = rig().add("b", sensor());
    rig().service(1);
    EXPECT_CALLS(a, 0, 0);
    EXPECT_CALLS(b, 1, 0);
}

static void test_service_out_of_range()
{
    SimComponent& part = runningSensor(sensor());
    for (size_t index : {static_cast<size_t>(1), static_cast<size_t>(15),
                         static_cast<size_t>(16), static_cast<size_t>(1000), SIZE_MAX}) {
        rig().service(index);
    }
    TEST_ASSERT_TRUE(part.log.empty());
}

static void test_two_instances_of_one_type()
{
    SimComponent& a = rig().add("a", cf::motorSpec());
    SimComponent& b = rig().add("b", cf::motorSpec());
    a.outputs = {1, 2};
    b.outputs = {3, 4};
    rig().bind();
    rig().input(0, 0, 100);
    rig().input(1, 0, 200);
    rig().input(1, 1, 1);
    rig().scan(true);
    rig().host->serviceAll();
    rig().clock.advanceMs(10);
    rig().host->serviceAll();
    rig().scan(true);
    TEST_ASSERT_EQUAL_INT32(100, a.lastUpdate().inputs[0]);
    TEST_ASSERT_EQUAL_INT32(0, a.lastUpdate().inputs[1]);
    TEST_ASSERT_EQUAL_INT32(200, b.lastUpdate().inputs[0]);
    TEST_ASSERT_EQUAL_INT32(1, b.lastUpdate().inputs[1]);
    TEST_ASSERT_EQUAL_INT32(2, rig().out(0, 1));
    TEST_ASSERT_EQUAL_INT32(3, rig().out(1, 0));
}

// ---- both sides at once

static void test_inputs_follow_the_cycle()
{
    SimComponent& part = rig().add("m", cf::motorSpec());
    rig().bind();
    rig().scan(true);
    rig().ready();
    for (int i = 1; i <= 50; ++i) {
        rig().input(0, 0, i);
        rig().scan(true);
        rig().input(0, 0, -i);  // not published
        rig().step();
        TEST_ASSERT_EQUAL_INT32(i, part.lastUpdate().inputs[0]);
    }
    // Without a new cycle the latest inputs remain.
    rig().step();
    TEST_ASSERT_EQUAL_INT32(50, part.lastUpdate().inputs[0]);
}

static void test_inputs_do_not_change_during_a_call()
{
    SimComponent& part = rig().add("m", cf::motorSpec());
    rig().bind();
    rig().input(0, 0, 111);
    rig().input(0, 1, 1);
    rig().scan(true);
    rig().ready();
    int calls = 0;
    part.onUpdate = [&](const int32_t* inputs, int32_t*, bool) {
        ++calls;
        for (int i = 1; i <= 5; ++i) {
            rig().input(0, 0, 200 + i);
            rig().input(0, 1, 0);
            rig().scan(true);
            TEST_ASSERT_EQUAL_INT32(111, inputs[0]);
            TEST_ASSERT_EQUAL_INT32(1, inputs[1]);
        }
    };
    rig().step();
    TEST_ASSERT_EQUAL_INT(1, calls);
    part.onUpdate = nullptr;
    rig().step();
    TEST_ASSERT_EQUAL_INT32(205, part.lastUpdate().inputs[0]);
}

// A cycle in the middle of a call neither waits nor sees a part of its result.
static void test_a_cycle_during_a_call()
{
    SimComponent& part = runningSensor(sensor(10, 0));
    rig().ready();
    part.outputs = {77, 0};
    int seen = 0;
    part.onUpdate = [&](const int32_t*, int32_t* outputs, bool) {
        outputs[0] = 66;
        outputs[1] = 66;
        rig().scan(true);
        TEST_ASSERT_EQUAL_INT32(41, rig().out(0, 0));
        TEST_ASSERT_EQUAL_INT32(1, rig().out(0, 1));
        EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
        TEST_ASSERT_FALSE(rig().host->criticalFailure());
        TEST_ASSERT_NOT_NULL(rig().host->find(cf::keyOf("Sensor"), "s", 1));
        ++seen;
    };
    rig().step();
    TEST_ASSERT_EQUAL_INT(1, seen);
    expectOutputs(77, 0, __LINE__);
}

static void test_a_cycle_during_begin()
{
    SimComponent& part = runningSensor(sensor());
    part.onBegin = [&] {
        rig().scan(true);
        EXPECT_STATUS(rig(), 0, 0, cf::kNoError);
    };
    rig().ready();
    expectOutputs(41, 1, __LINE__);
}

static void test_no_allocation()
{
    // Without own inputs the log of the simulated component does not allocate either.
    Spec spec = cf::motorSpec();
    spec.inputs.clear();
    SimComponent& part = rig().add("m", spec);
    part.log.reserve(1000);
    rig().bind();
    const size_t before = allocations;
    for (int i = 0; i < 200; ++i) {
        rig().execute(0, i % 4 == 0);
        rig().scan(i % 17 != 0);
        TEST_ASSERT_FALSE(rig().host->criticalFailure());
        rig().host->serviceAll();
        rig().clock.advanceMs(10);
    }
    rig().host->bind(*rig().program);
    TEST_ASSERT_TRUE(part.updates() > 100 && part.starts() > 0);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, allocations - before, "the engine allocates");
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_the_cycle_side_calls_no_component);
    RUN_TEST(test_before_any_service_every_output_is_zero);
    RUN_TEST(test_first_service_calls_begin_only);
    RUN_TEST(test_begin_alone_does_not_make_the_component_valid);
    RUN_TEST(test_one_call_at_most_per_service);
    RUN_TEST(test_first_update_publishes);
    RUN_TEST(test_outputs_appear_at_the_next_beginscan);
    RUN_TEST(test_busy_without_a_command_is_valid);
    RUN_TEST(test_a_component_without_command_is_never_started);
    RUN_TEST(test_updates_follow_the_period);
    RUN_TEST(test_first_update_comes_within_one_period);
    RUN_TEST(test_a_period_of_zero_is_one_millisecond);
    RUN_TEST(test_a_late_service_does_not_catch_up);
    RUN_TEST(test_periods_across_the_millisecond_wrap);
    RUN_TEST(test_periods_across_the_microsecond_wrap);
    RUN_TEST(test_a_huge_period_does_not_repeat);
    RUN_TEST(test_a_failed_begin_is_reported);
    RUN_TEST(test_begin_is_retried_every_second);
    RUN_TEST(test_retry_across_the_millisecond_wrap);
    RUN_TEST(test_retry_across_the_microsecond_wrap);
    RUN_TEST(test_a_slow_failing_begin_is_not_retried_early);
    RUN_TEST(test_every_failed_begin_is_followed_by_safe_state);
    RUN_TEST(test_a_failed_begin_after_a_failed_update);
    RUN_TEST(test_a_failed_and_slow_begin_rests_once);
    RUN_TEST(test_recovery_after_a_failed_begin);
    RUN_TEST(test_a_failed_update);
    RUN_TEST(test_a_failed_component_waits_before_begin);
    RUN_TEST(test_failures_in_a_row);
    RUN_TEST(test_refused_outputs_do_not_leak);
    RUN_TEST(test_unwritten_outputs_keep_their_values);
    RUN_TEST(test_a_call_of_exactly_the_maximum_is_accepted);
    RUN_TEST(test_a_slow_begin_is_a_timeout);
    RUN_TEST(test_a_slow_update_is_a_timeout);
    RUN_TEST(test_a_slow_call_is_not_retried_early);
    RUN_TEST(test_a_maximum_of_zero_is_a_hundred_milliseconds);
    RUN_TEST(test_a_begin_beyond_the_default_maximum);
    RUN_TEST(test_an_update_beyond_the_default_maximum);
    RUN_TEST(test_a_declared_maximum_replaces_the_default);
    RUN_TEST(test_a_huge_maximum);
    RUN_TEST(test_call_time_across_the_wraps);
    RUN_TEST(test_the_default_maximum_across_the_wraps);
    RUN_TEST(test_service_all_and_independence);
    RUN_TEST(test_service_serves_one_component);
    RUN_TEST(test_service_out_of_range);
    RUN_TEST(test_two_instances_of_one_type);
    RUN_TEST(test_inputs_follow_the_cycle);
    RUN_TEST(test_inputs_do_not_change_during_a_call);
    RUN_TEST(test_a_cycle_during_a_call);
    RUN_TEST(test_a_cycle_during_begin);
    RUN_TEST(test_no_allocation);
    return UNITY_END();
}
