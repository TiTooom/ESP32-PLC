// Controller: scan time, overruns and statistics. A cycle lasts from its start to the end
// of the output write: read + execution + write.
#include <plc/controller.h>
#include <unity.h>

#include <cstdint>

#include "../common/controller_fixture.h"

using ct::bench;

void setUp() { ct::reset(); }
void tearDown() { ct::slot().reset(); }

constexpr uint32_t kPeriodUs = 10000;
constexpr uint32_t kLate = kPeriodUs + 1;
constexpr uint32_t kTooLate = 2 * kPeriodUs + 1;

// One cycle whose read, execution and write take the given times.
static void cycle(uint32_t readUs, uint32_t execUs = 0, uint32_t writeUs = 0)
{
    bench().io.readUs = readUs;
    bench().io.writeUs = writeUs;
    bench().io.inputs.words[1] = static_cast<int16_t>(execUs);
    bench().scan();
    bench().io.readUs = 0;
    bench().io.writeUs = 0;
    bench().io.inputs.words[1] = 0;
}

static void restart(const plc::ControllerConfig& config)
{
    ct::reset(config);
    ct::bootRun(__LINE__);
}

static void expectOverrunFault(int line)
{
    ct::expectFault(plc::FaultCode::kScanOverrun, line);
    UNITY_TEST_ASSERT_EQUAL_UINT16(0, bench().plc().fault().instruction,
                                   static_cast<UNITY_LINE_TYPE>(line), "no instruction");
    ct::expectLastWriteSafe(line);
    UNITY_TEST_ASSERT(ct::sameImage(bench().io.outputs, bench().config.safeOutputs),
                      static_cast<UNITY_LINE_TYPE>(line), "the physical outputs are not safe");
}

#define EXPECT_OVERRUN_FAULT() expectOverrunFault(__LINE__)
#define EXPECT_OVERRUNS(n) TEST_ASSERT_EQUAL_UINT32((n), bench().stats().overruns)

// ---- the limit

static void test_a_cycle_of_one_period_is_on_time()
{
    ct::bootRun(__LINE__);
    for (int i = 0; i < 10; ++i) {
        cycle(kPeriodUs);
        cycle(0, kPeriodUs);
        cycle(0, 0, kPeriodUs);
        cycle(4000, 3000, 3000);
    }
    EXPECT_STATE(kRun);
    EXPECT_OVERRUNS(0);
}

static void test_one_microsecond_late_is_an_overrun()
{
    ct::bootRun(__LINE__);
    cycle(kLate);
    EXPECT_STATE(kRun);
    EXPECT_OVERRUNS(1);
    EXPECT_PLANT_OUTPUTS(1);
}

static void test_three_overruns_in_a_row()
{
    ct::bootRun(__LINE__);
    cycle(kLate);
    cycle(kLate);
    EXPECT_STATE(kRun);
    cycle(kLate);
    EXPECT_OVERRUN_FAULT();
    EXPECT_OVERRUNS(3);
}

static void test_a_cycle_on_time_restarts_the_count()
{
    ct::bootRun(__LINE__);
    for (int i = 0; i < 20; ++i) {
        cycle(kLate);
        cycle(kLate);
        cycle(kPeriodUs);
    }
    EXPECT_STATE(kRun);
    EXPECT_OVERRUNS(40);
}

static void test_more_than_two_periods_faults_at_once()
{
    ct::bootRun(__LINE__);
    cycle(kTooLate);
    EXPECT_OVERRUN_FAULT();
    EXPECT_OVERRUNS(1);
}

static void test_exactly_two_periods_counts_once()
{
    ct::bootRun(__LINE__);
    cycle(2 * kPeriodUs);
    EXPECT_STATE(kRun);
    cycle(2 * kPeriodUs);
    EXPECT_STATE(kRun);
    cycle(2 * kPeriodUs);
    EXPECT_OVERRUN_FAULT();
    EXPECT_OVERRUNS(3);
}

// ---- every part of the cycle counts

static void test_slow_read()
{
    ct::bootRun(__LINE__);
    cycle(kTooLate);
    EXPECT_OVERRUN_FAULT();
}

static void test_slow_execution()
{
    ct::bootRun(__LINE__);
    cycle(0, kTooLate);
    EXPECT_OVERRUN_FAULT();
}

// The program outputs went out slowly: the safe ones follow in the same cycle.
static void test_slow_write()
{
    ct::bootRun(__LINE__);
    cycle(0, 0, kTooLate);
    EXPECT_OVERRUN_FAULT();
}

static void test_the_parts_add_up()
{
    ct::bootRun(__LINE__);
    cycle(4000, 4000, 2001);
    EXPECT_OVERRUNS(1);
    cycle(7000, 7000, 6001);
    EXPECT_OVERRUN_FAULT();
}

// ---- only in RUN

static void test_stop_never_overruns()
{
    ct::bootPlant(__LINE__);
    for (int i = 0; i < 10; ++i) cycle(100000, 0, 100000);
    EXPECT_STATE(kStop);
    EXPECT_NO_FAULT();
    EXPECT_OVERRUNS(0);
}

static void test_the_first_cycle_never_overruns_without_auto_start()
{
    ct::loadPlant(1, __LINE__);
    cycle(1000000);
    EXPECT_STATE(kStop);
    EXPECT_NO_FAULT();
}

static void test_the_cycle_entering_run_is_checked()
{
    ct::bootPlant(__LINE__);
    bench().plc().requestRun();
    cycle(0, kTooLate);
    EXPECT_OVERRUN_FAULT();
}

static void test_the_cycle_entering_run_counts_in_the_row()
{
    ct::bootPlant(__LINE__);
    bench().plc().requestRun();
    cycle(kLate);
    cycle(kLate);
    EXPECT_STATE(kRun);
    cycle(kLate);
    EXPECT_OVERRUN_FAULT();
}

static void test_the_count_restarts_with_a_new_run()
{
    ct::bootRun(__LINE__);
    cycle(kLate);
    cycle(kLate);
    bench().plc().requestStop();
    cycle(0);
    bench().plc().requestRun();
    cycle(kLate);
    cycle(kLate);
    EXPECT_STATE(kRun);
    EXPECT_OVERRUNS(2);
    cycle(kLate);
    EXPECT_OVERRUN_FAULT();
}

static void test_the_count_restarts_after_a_fault()
{
    ct::bootRun(__LINE__);
    for (int i = 0; i < 3; ++i) cycle(kLate);
    EXPECT_OVERRUN_FAULT();
    bench().plc().requestAcknowledge();
    cycle(0);
    EXPECT_STATE(kStop);
    bench().plc().requestRun();
    cycle(kLate);
    cycle(kLate);
    EXPECT_STATE(kRun);
    EXPECT_NO_FAULT();
}

// ---- configuration

static void test_limit_of_one()
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.overrunLimit = 1;
    restart(config);
    cycle(kPeriodUs);
    EXPECT_STATE(kRun);
    cycle(kLate);
    EXPECT_OVERRUN_FAULT();
}

// A limit of 0 is read as 1, never as "ignore overruns".
static void test_limit_of_zero()
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.overrunLimit = 0;
    restart(config);
    for (int i = 0; i < 5; ++i) cycle(kPeriodUs);
    EXPECT_STATE(kRun);
    cycle(kLate);
    EXPECT_OVERRUN_FAULT();
}

static void test_largest_limit()
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.overrunLimit = 255;
    restart(config);
    for (int i = 0; i < 254; ++i) cycle(kLate);
    EXPECT_STATE(kRun);
    cycle(kLate);
    EXPECT_OVERRUN_FAULT();
    EXPECT_OVERRUNS(255);
}

static void test_shortest_and_longest_periods()
{
    for (uint32_t periodMs : {1u, 2u, 1000u}) {
        plc::ControllerConfig config = ct::defaultConfig();
        config.periodMs = periodMs;
        restart(config);
        const uint32_t period = periodMs * 1000;
        cycle(period);
        EXPECT_OVERRUNS(0);
        cycle(period + 1);
        EXPECT_OVERRUNS(1);
        cycle(2 * period);
        EXPECT_STATE(kRun);
        cycle(0);
        cycle(2 * period + 1);
        EXPECT_OVERRUN_FAULT();
    }
}

// ---- the microsecond counter wraps

static void test_short_cycles_across_the_wrap()
{
    ct::bootRun(__LINE__);
    for (uint32_t before : {1u, 100u, 4999u, 5000u}) {
        bench().clock.setUs(0x100000000ull * 3 - before);
        cycle(5000);
        EXPECT_STATE(kRun);
        TEST_ASSERT_EQUAL_UINT32(5000, bench().stats().lastUs);
    }
    EXPECT_OVERRUNS(0);
    TEST_ASSERT_EQUAL_UINT32(5000, bench().stats().maxUs);
}

static void test_overrun_across_the_wrap()
{
    ct::bootRun(__LINE__);
    bench().clock.setUs(0x100000000ull - 100);
    cycle(kLate);
    EXPECT_OVERRUNS(1);
    TEST_ASSERT_EQUAL_UINT32(kLate, bench().stats().lastUs);
    bench().clock.setUs(0x100000000ull * 2 - 100);
    cycle(kTooLate);
    EXPECT_OVERRUN_FAULT();
    TEST_ASSERT_EQUAL_UINT32(kTooLate, bench().stats().maxUs);
}

// Time spent between two cycles is not part of a cycle.
static void test_time_between_cycles_is_not_counted()
{
    ct::bootRun(__LINE__);
    for (int i = 0; i < 10; ++i) {
        bench().clock.advanceMs(500);
        cycle(100);
        TEST_ASSERT_EQUAL_UINT32(100, bench().stats().lastUs);
    }
    EXPECT_STATE(kRun);
    EXPECT_OVERRUNS(0);
}

// ---- the first fault is kept

static void test_execution_fault_before_the_overrun()
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.overrunLimit = 1;
    restart(config);
    bench().io.inputs.bits[1] = 1;
    cycle(0, kTooLate);
    EXPECT_FAULT(kDivisionByZero);
    EXPECT_SAFE_SCAN();
    for (int i = 0; i < 5; ++i) cycle(kTooLate);
    EXPECT_FAULT(kDivisionByZero);
}

static void test_input_failure_before_the_overrun()
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.overrunLimit = 1;
    config.ioFailureLimit = 1;
    restart(config);
    bench().io.failReads = 1;
    cycle(kTooLate);
    EXPECT_FAULT(kInputFailure);
}

static void test_output_failure_before_the_overrun()
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.overrunLimit = 1;
    config.ioFailureLimit = 1;
    restart(config);
    bench().io.failWrites = 1;
    cycle(0, 0, kTooLate);
    EXPECT_FAULT(kOutputFailure);
}

static void test_overrun_fault_is_kept()
{
    ct::bootRun(__LINE__);
    cycle(kTooLate);
    bench().io.failReads = 10;
    bench().io.failWrites = 10;
    for (int i = 0; i < 10; ++i) cycle(kTooLate);
    EXPECT_FAULT(kScanOverrun);
    EXPECT_OVERRUNS(1);
}

// ---- which values are written

// One write, with the safe values: the program outputs never leave.
static void expectOnlySafeWrite(int line)
{
    expectOverrunFault(line);
    UNITY_TEST_ASSERT_EQUAL_INT(1, static_cast<int>(bench().io.log.size()),
                                static_cast<UNITY_LINE_TYPE>(line), "one write expected");
    ct::expectSafeScan(line);
}

// The overrun is only known after the write: program outputs, then safe values.
static void expectProgramThenSafe(int line)
{
    expectOverrunFault(line);
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT_EQUAL_INT(2, static_cast<int>(bench().io.log.size()), at,
                                "two writes expected");
    UNITY_TEST_ASSERT_EQUAL_INT(1, bench().io.log.front().image.words[2], at,
                                "the program image first");
}

#define EXPECT_ONLY_SAFE_WRITE() expectOnlySafeWrite(__LINE__)
#define EXPECT_PROGRAM_THEN_SAFE() expectProgramThenSafe(__LINE__)

static void test_more_than_two_periods_before_the_write()
{
    const uint32_t parts[][2] = {{kTooLate, 0}, {0, kTooLate}, {kPeriodUs, kPeriodUs + 1},
                                 {100000, 0}};
    for (const auto& part : parts) {
        restart(ct::defaultConfig());
        cycle(part[0], part[1], 300);
        EXPECT_ONLY_SAFE_WRITE();
        EXPECT_OVERRUNS(1);
        TEST_ASSERT_EQUAL_UINT32(part[0] + part[1] + 300, bench().stats().lastUs);
        TEST_ASSERT_EQUAL_UINT32(2, bench().stats().scans);
        TEST_ASSERT_EQUAL_UINT32(1, bench().plc().faultCount());
    }
}

static void test_two_periods_before_the_write_are_not_enough()
{
    ct::bootRun(__LINE__);
    cycle(kPeriodUs, kPeriodUs);
    EXPECT_STATE(kRun);
    EXPECT_PLANT_OUTPUTS(1);
}

static void test_the_limit_reached_before_the_write()
{
    ct::bootRun(__LINE__);
    for (int i = 0; i < 2; ++i) {
        cycle(kLate);
        EXPECT_STATE(kRun);
        EXPECT_PLANT_OUTPUTS(1);
    }
    cycle(4000, kPeriodUs - 3999);
    EXPECT_ONLY_SAFE_WRITE();
    EXPECT_OVERRUNS(3);
}

// Cycles made late by their write count towards the limit.
static void test_the_limit_reached_after_slow_writes()
{
    ct::bootRun(__LINE__);
    cycle(0, 0, kLate);
    cycle(0, 0, kLate);
    EXPECT_STATE(kRun);
    cycle(0, kLate);
    EXPECT_ONLY_SAFE_WRITE();
}

static void test_limit_of_one_before_the_write()
{
    for (uint8_t limit : {0, 1}) {
        plc::ControllerConfig config = ct::defaultConfig();
        config.overrunLimit = limit;
        restart(config);
        cycle(kPeriodUs);
        EXPECT_PLANT_OUTPUTS(1);
        cycle(kLate);
        EXPECT_ONLY_SAFE_WRITE();
    }
}

// On time before the write, late with it: the program outputs have left.
static void test_the_limit_reached_by_the_write()
{
    ct::bootRun(__LINE__);
    cycle(kLate);
    cycle(kLate);
    cycle(4000, kPeriodUs - 4000, 1);
    EXPECT_PROGRAM_THEN_SAFE();
    EXPECT_OVERRUNS(3);
}

static void test_two_periods_exceeded_by_the_write()
{
    ct::bootRun(__LINE__);
    cycle(kLate, 0, kPeriodUs);
    EXPECT_PROGRAM_THEN_SAFE();
    EXPECT_OVERRUNS(1);
}

static void test_a_cycle_on_time_before_the_limit_is_written()
{
    ct::bootRun(__LINE__);
    cycle(kLate);
    cycle(kLate);
    cycle(kPeriodUs);
    EXPECT_STATE(kRun);
    EXPECT_PLANT_OUTPUTS(1);
    cycle(kLate);
    EXPECT_PLANT_OUTPUTS(1);
}

static void test_the_entering_cycle_writes_only_safe_values()
{
    ct::bootPlant(__LINE__);
    bench().plc().requestRun();
    cycle(0, kTooLate);
    EXPECT_ONLY_SAFE_WRITE();
}

static void test_automatic_start_writes_only_safe_values()
{
    ct::reset(ct::autoStartConfig());
    ct::loadPlant(1, __LINE__);
    cycle(0);
    cycle(kTooLate);
    EXPECT_ONLY_SAFE_WRITE();
}

// The only write fails: the overrun stays the fault, and the next cycle writes again.
static void test_the_only_write_fails()
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.ioFailureLimit = 1;
    restart(config);
    bench().io.failWrites = 1;
    cycle(kTooLate);
    EXPECT_FAULT(kScanOverrun);
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(bench().io.log.size()));
    EXPECT_LAST_WRITE_SAFE();
    TEST_ASSERT_EQUAL_UINT32(1, bench().plc().ioStats().writeFailures);
    TEST_ASSERT_EQUAL_UINT32(1, bench().plc().faultCount());
    cycle(0);
    EXPECT_FAULT(kScanOverrun);
    EXPECT_SAFE_SCAN();
}

static void test_early_overrun_across_the_wrap()
{
    ct::bootRun(__LINE__);
    bench().clock.setUs(0x100000000ull - 100);
    cycle(0, kTooLate);
    EXPECT_ONLY_SAFE_WRITE();
}

// ---- statistics

static void expectStats(uint32_t scans, uint32_t last, uint32_t min, uint32_t max,
                        uint32_t overruns, int line)
{
    const plc::ScanStats stats = bench().stats();
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT_EQUAL_UINT32(scans, stats.scans, at, "scans");
    UNITY_TEST_ASSERT_EQUAL_UINT32(last, stats.lastUs, at, "lastUs");
    UNITY_TEST_ASSERT_EQUAL_UINT32(min, stats.minUs, at, "minUs");
    UNITY_TEST_ASSERT_EQUAL_UINT32(max, stats.maxUs, at, "maxUs");
    UNITY_TEST_ASSERT_EQUAL_UINT32(overruns, stats.overruns, at, "overruns");
}

#define EXPECT_STATS(scans, last, min, max, overruns) \
    expectStats((scans), (last), (min), (max), (overruns), __LINE__)

static void test_statistics_while_running()
{
    ct::bootPlant(__LINE__);
    bench().plc().requestRun();
    cycle(500);
    EXPECT_STATS(1, 500, 500, 500, 0);
    cycle(100, 60, 40);
    EXPECT_STATS(2, 200, 200, 500, 0);
    cycle(0, 900);
    EXPECT_STATS(3, 900, 200, 900, 0);
    cycle(0, 0, 400);
    EXPECT_STATS(4, 400, 200, 900, 0);
    cycle(0);
    EXPECT_STATS(5, 0, 0, 900, 0);
    cycle(12000);
    EXPECT_STATS(6, 12000, 0, 12000, 1);
}

static void test_statistics_restart_with_a_new_run()
{
    ct::bootRun(__LINE__);
    cycle(15000);
    cycle(0);
    bench().plc().requestStop();
    cycle(30000);
    bench().plc().requestRun();
    cycle(700);
    EXPECT_STATS(1, 700, 700, 700, 0);
}

// Every cycle is measured, whatever the state.
static void test_statistics_in_stop()
{
    ct::bootPlant(__LINE__);
    const uint32_t scans = bench().stats().scans;
    cycle(300);
    cycle(800);
    TEST_ASSERT_EQUAL_UINT32(scans + 2, bench().stats().scans);
    TEST_ASSERT_EQUAL_UINT32(800, bench().stats().lastUs);
    TEST_ASSERT_EQUAL_UINT32(800, bench().stats().maxUs);
}

static void test_statistics_of_the_fault_cycle_and_after()
{
    ct::bootRun(__LINE__);
    cycle(kLate);
    cycle(kLate);
    cycle(15000);
    EXPECT_OVERRUN_FAULT();
    TEST_ASSERT_EQUAL_UINT32(4, bench().stats().scans);
    TEST_ASSERT_EQUAL_UINT32(3, bench().stats().overruns);
    TEST_ASSERT_TRUE(bench().stats().maxUs >= 15000);
    cycle(50000);
    cycle(50000);
    TEST_ASSERT_EQUAL_UINT32(6, bench().stats().scans);
    EXPECT_OVERRUNS(3);
    TEST_ASSERT_EQUAL_UINT32(50000, bench().stats().lastUs);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_a_cycle_of_one_period_is_on_time);
    RUN_TEST(test_one_microsecond_late_is_an_overrun);
    RUN_TEST(test_three_overruns_in_a_row);
    RUN_TEST(test_a_cycle_on_time_restarts_the_count);
    RUN_TEST(test_more_than_two_periods_faults_at_once);
    RUN_TEST(test_exactly_two_periods_counts_once);
    RUN_TEST(test_slow_read);
    RUN_TEST(test_slow_execution);
    RUN_TEST(test_slow_write);
    RUN_TEST(test_the_parts_add_up);
    RUN_TEST(test_stop_never_overruns);
    RUN_TEST(test_the_first_cycle_never_overruns_without_auto_start);
    RUN_TEST(test_the_cycle_entering_run_is_checked);
    RUN_TEST(test_the_cycle_entering_run_counts_in_the_row);
    RUN_TEST(test_the_count_restarts_with_a_new_run);
    RUN_TEST(test_the_count_restarts_after_a_fault);
    RUN_TEST(test_limit_of_one);
    RUN_TEST(test_limit_of_zero);
    RUN_TEST(test_largest_limit);
    RUN_TEST(test_shortest_and_longest_periods);
    RUN_TEST(test_short_cycles_across_the_wrap);
    RUN_TEST(test_overrun_across_the_wrap);
    RUN_TEST(test_time_between_cycles_is_not_counted);
    RUN_TEST(test_execution_fault_before_the_overrun);
    RUN_TEST(test_input_failure_before_the_overrun);
    RUN_TEST(test_output_failure_before_the_overrun);
    RUN_TEST(test_overrun_fault_is_kept);
    RUN_TEST(test_more_than_two_periods_before_the_write);
    RUN_TEST(test_two_periods_before_the_write_are_not_enough);
    RUN_TEST(test_the_limit_reached_before_the_write);
    RUN_TEST(test_the_limit_reached_after_slow_writes);
    RUN_TEST(test_limit_of_one_before_the_write);
    RUN_TEST(test_the_limit_reached_by_the_write);
    RUN_TEST(test_two_periods_exceeded_by_the_write);
    RUN_TEST(test_a_cycle_on_time_before_the_limit_is_written);
    RUN_TEST(test_the_entering_cycle_writes_only_safe_values);
    RUN_TEST(test_automatic_start_writes_only_safe_values);
    RUN_TEST(test_the_only_write_fails);
    RUN_TEST(test_early_overrun_across_the_wrap);
    RUN_TEST(test_statistics_while_running);
    RUN_TEST(test_statistics_restart_with_a_new_run);
    RUN_TEST(test_statistics_in_stop);
    RUN_TEST(test_statistics_of_the_fault_cycle_and_after);
    return UNITY_END();
}
