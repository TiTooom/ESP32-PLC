// Controller: time between the starts of two cycles.
#include <plc/controller.h>
#include <unity.h>

#include <cstdint>

#include "../common/controller_fixture.h"

using ct::bench;

constexpr uint32_t kPeriodUs = 10000;
constexpr uint32_t kOnTime = 2 * kPeriodUs;  // the longest interval that is not late

void setUp() { ct::reset(); }
void tearDown() { ct::slot().reset(); }

static void expectIntervals(uint32_t maximum, uint32_t late, int line)
{
    const plc::ScanStats stats = bench().stats();
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT_EQUAL_UINT32(maximum, stats.maxIntervalUs, at, "maxIntervalUs");
    UNITY_TEST_ASSERT_EQUAL_UINT32(late, stats.lateScans, at, "lateScans");
}

#define EXPECT_INTERVALS(maximum, late) expectIntervals((maximum), (late), __LINE__)

// A cycle which starts `us` after the end of the previous one. Cycles take no time
// unless a test says so.
static void after(uint32_t us)
{
    bench().clock.advanceUs(us);
    bench().scan();
}

static void test_the_first_cycle_has_no_interval()
{
    EXPECT_INTERVALS(0, 0);
    bench().clock.setMs(123456);
    bench().scan();
    EXPECT_INTERVALS(0, 0);
}

static void test_largest_interval()
{
    bench().scan();
    after(10000);
    EXPECT_INTERVALS(10000, 0);
    after(12000);
    EXPECT_INTERVALS(12000, 0);
    after(11000);
    EXPECT_INTERVALS(12000, 0);
    after(0);
    EXPECT_INTERVALS(12000, 0);
}

static void test_late_above_two_periods()
{
    bench().scan();
    after(kOnTime);
    EXPECT_INTERVALS(kOnTime, 0);
    after(kOnTime + 1);
    EXPECT_INTERVALS(kOnTime + 1, 1);
    after(kOnTime);
    EXPECT_INTERVALS(kOnTime + 1, 1);
    after(500000);
    after(kOnTime + 1);
    EXPECT_INTERVALS(500000, 3);
}

// From start to start: the duration of the previous cycle is part of the interval.
static void test_measured_between_starts()
{
    bench().scan();
    bench().io.readUs = 7000;
    bench().io.writeUs = 5000;
    after(0);
    EXPECT_INTERVALS(0, 0);
    bench().io.readUs = bench().io.writeUs = 0;
    after(100);
    EXPECT_INTERVALS(12100, 0);
    bench().io.readUs = 90000;
    after(100);
    EXPECT_INTERVALS(12100, 0);  // this duration counts for the next interval
    bench().io.readUs = 0;
    after(0);
    EXPECT_INTERVALS(90000, 1);
}

static void test_measured_in_every_state()
{
    ct::loadPlant(1, __LINE__);
    bench().scan();
    after(15000);  // STOP
    EXPECT_INTERVALS(15000, 0);
    after(30000);
    EXPECT_INTERVALS(30000, 1);
    ct::startRun(__LINE__);
    after(25000);  // RUN
    EXPECT_INTERVALS(25000, 1);
    ct::provokeDivisionFault(__LINE__);
    after(40000);  // FAULT
    EXPECT_INTERVALS(40000, 2);
    after(41000);
    EXPECT_INTERVALS(41000, 3);
}

// A late cycle is only counted: no fault, no overrun.
static void test_late_cycles_do_not_fault()
{
    ct::bootRun(__LINE__);
    for (int i = 0; i < 100; ++i) after(1000000);
    EXPECT_STATE(kRun);
    EXPECT_NO_FAULT();
    EXPECT_INTERVALS(1000000, 100);
    TEST_ASSERT_EQUAL_UINT32(0, bench().stats().overruns);
}

static void test_restart_when_entering_run()
{
    ct::bootPlant(__LINE__);
    after(80000);
    EXPECT_INTERVALS(80000, 1);
    bench().plc().requestRun();
    after(90000);
    EXPECT_STATE(kRun);
    EXPECT_INTERVALS(0, 0);  // the first cycle of the new statistics
    after(13000);
    EXPECT_INTERVALS(13000, 0);
    bench().plc().requestStop();
    after(50000);
    EXPECT_INTERVALS(50000, 1);
    bench().plc().requestRun();
    after(60000);
    EXPECT_INTERVALS(0, 0);
}

// The interval after the entering cycle is measured from its start.
static void test_interval_after_the_entering_cycle()
{
    ct::bootPlant(__LINE__);
    bench().plc().requestRun();
    bench().io.readUs = 4000;
    after(50000);
    bench().io.readUs = 0;
    after(1000);
    EXPECT_INTERVALS(5000, 0);
}

static void test_automatic_start()
{
    ct::reset(ct::autoStartConfig());
    ct::loadPlant(1, __LINE__);
    bench().clock.setMs(1000);
    bench().scan();
    EXPECT_INTERVALS(0, 0);
    after(21000);
    EXPECT_INTERVALS(21000, 1);
}

static void test_kept_by_stop_fault_acknowledge_and_load()
{
    ct::bootRun(__LINE__);
    after(70000);
    bench().plc().requestStop();
    after(0);
    ct::loadPlant(2, __LINE__);
    after(0);
    EXPECT_INTERVALS(70000, 1);
    bench().io.failReads = 3;
    for (int i = 0; i < 3; ++i) after(0);
    bench().plc().requestAcknowledge();
    after(0);
    EXPECT_STATE(kStop);
    EXPECT_INTERVALS(70000, 1);
}

static void test_other_periods()
{
    // Configured and effective period in milliseconds.
    const uint32_t periods[][2] = {{0, 1}, {1, 1}, {7, 7}, {1000, 1000}, {5000, 1000}};
    for (const auto& item : periods) {
        plc::ControllerConfig config = ct::defaultConfig();
        config.periodMs = item[0];
        ct::reset(config);
        const uint32_t limit = 2000 * item[1];
        bench().scan();
        after(limit);
        EXPECT_INTERVALS(limit, 0);
        after(limit + 1);
        EXPECT_INTERVALS(limit + 1, 1);
    }
}

static void test_across_the_wrap_of_the_counter()
{
    bench().clock.setUs(0x100000000ull - 5000);
    bench().scan();
    after(8000);
    EXPECT_INTERVALS(8000, 0);
    // The longest gap: almost the whole range of the counter.
    const uint64_t previousStart = bench().clock.timeUs;
    bench().clock.setUs(previousStart + 0xFFFFFFFFull);
    bench().scan();
    EXPECT_INTERVALS(0xFFFFFFFFu, 1);
    after(20001);
    EXPECT_INTERVALS(0xFFFFFFFFu, 2);
}

static void test_late_across_the_wrap()
{
    bench().clock.setUs(0x100000000ull - 1);
    bench().scan();
    after(kOnTime + 1);
    EXPECT_INTERVALS(kOnTime + 1, 1);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_the_first_cycle_has_no_interval);
    RUN_TEST(test_largest_interval);
    RUN_TEST(test_late_above_two_periods);
    RUN_TEST(test_measured_between_starts);
    RUN_TEST(test_measured_in_every_state);
    RUN_TEST(test_late_cycles_do_not_fault);
    RUN_TEST(test_restart_when_entering_run);
    RUN_TEST(test_interval_after_the_entering_cycle);
    RUN_TEST(test_automatic_start);
    RUN_TEST(test_kept_by_stop_fault_acknowledge_and_load);
    RUN_TEST(test_other_periods);
    RUN_TEST(test_across_the_wrap_of_the_counter);
    RUN_TEST(test_late_across_the_wrap);
    return UNITY_END();
}
