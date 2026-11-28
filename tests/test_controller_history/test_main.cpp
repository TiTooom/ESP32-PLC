// Controller: fault numbers and history, which fault an acknowledge applies to, and the
// I/O failure totals.
#include <plc/controller.h>
#include <unity.h>

#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>

#include "../common/controller_fixture.h"

using ct::bench;
using plc::FaultCode;

static_assert(std::is_same<decltype(std::declval<const plc::Controller&>().faultCount()),
                           uint32_t>::value, "faultCount");
static_assert(std::is_same<decltype(std::declval<const plc::Controller&>().lastFault()),
                           plc::Fault>::value, "lastFault");
static_assert(std::is_same<decltype(std::declval<const plc::Controller&>().ioStats()),
                           const plc::IoStats&>::value, "ioStats");

constexpr uint32_t kTooLate = 20001;  // more than two periods

void setUp() { ct::reset(); }
void tearDown() { ct::slot().reset(); }

#define EXPECT_COUNT(n) TEST_ASSERT_EQUAL_UINT32((n), bench().plc().faultCount())

static void expectLast(FaultCode code, uint16_t instruction, int line)
{
    const plc::Fault last = bench().plc().lastFault();
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(code), static_cast<int>(last.code), at,
                                "code of the last fault");
    UNITY_TEST_ASSERT_EQUAL_UINT16(instruction, last.instruction, at,
                                   "instruction of the last fault");
}

#define EXPECT_LAST(code, instruction) expectLast(FaultCode::code, (instruction), __LINE__)

static void expectIo(uint32_t reads, uint32_t writes, int line)
{
    const plc::IoStats& io = bench().plc().ioStats();
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT_EQUAL_UINT32(reads, io.readFailures, at, "read failures");
    UNITY_TEST_ASSERT_EQUAL_UINT32(writes, io.writeFailures, at, "write failures");
}

#define EXPECT_IO(reads, writes) expectIo((reads), (writes), __LINE__)

static void acknowledge()
{
    bench().plc().requestAcknowledge();
    bench().scan();
}

// ---- causes of a fault, each raised by one cycle

enum class Cause { kExecution, kInput, kOutput, kSlowWrite, kEarlyOverrun };
constexpr Cause kCauses[] = {Cause::kExecution, Cause::kInput, Cause::kOutput,
                             Cause::kSlowWrite, Cause::kEarlyOverrun};

static const char* nameOf(Cause cause)
{
    switch (cause) {
        case Cause::kExecution: return "execution";
        case Cause::kInput: return "input";
        case Cause::kOutput: return "output";
        case Cause::kSlowWrite: return "slow write";
        case Cause::kEarlyOverrun: return "slow read";
    }
    return "?";
}

static FaultCode codeOf(Cause cause)
{
    switch (cause) {
        case Cause::kExecution: return FaultCode::kDivisionByZero;
        case Cause::kInput: return FaultCode::kInputFailure;
        case Cause::kOutput: return FaultCode::kOutputFailure;
        case Cause::kSlowWrite:
        case Cause::kEarlyOverrun: return FaultCode::kScanOverrun;
    }
    return FaultCode::kNone;
}

// The fault appears during or after the first write call: a second one follows.
static bool raisedByTheWrite(Cause cause)
{
    return cause == Cause::kOutput || cause == Cause::kSlowWrite;
}

static void arm(Cause cause)
{
    bench().io.inputs.bits[1] = cause == Cause::kExecution ? 1 : 0;
    bench().io.failReads = cause == Cause::kInput ? 1 : 0;
    bench().io.failWrites = cause == Cause::kOutput ? 1 : 0;
    bench().io.writeUs = cause == Cause::kSlowWrite ? kTooLate : 0;
    bench().io.readUs = cause == Cause::kEarlyOverrun ? kTooLate : 0;
}

static void disarm()
{
    bench().io.inputs.bits[1] = 0;
    bench().io.failReads = bench().io.failWrites = 0;
    bench().io.readUs = bench().io.writeUs = 0;
    bench().io.onRead = nullptr;
    bench().io.onWrite = nullptr;
    bench().watchdog.onFeed = nullptr;
}

// Running, with limits of one: a single bad cycle faults.
static void runWithLimitsOfOne()
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.ioFailureLimit = 1;
    config.overrunLimit = 1;
    ct::reset(config);
    ct::bootRun(__LINE__);
}

// The cycle that raises. The fault must still be there at its end.
static void faultCycle(Cause cause, int line)
{
    const uint32_t before = bench().plc().faultCount();
    bench().scan();
    disarm();
    ct::expectFault(codeOf(cause), line);
    UNITY_TEST_ASSERT_EQUAL_UINT32(before + 1, bench().plc().faultCount(),
                                   static_cast<UNITY_LINE_TYPE>(line), nameOf(cause));
    UNITY_TEST_ASSERT_EQUAL_INT(raisedByTheWrite(cause) ? 2 : 1,
                                static_cast<int>(bench().io.log.size()),
                                static_cast<UNITY_LINE_TYPE>(line), nameOf(cause));
    ct::expectLastWriteSafe(line);
}

// No pending acknowledge clears the fault; a new one does.
static void expectStillFaulted(Cause cause, int line)
{
    for (int i = 0; i < 3; ++i) {
        bench().scan();
        ct::expectFault(codeOf(cause), line);
    }
    acknowledge();
    ct::expectState(plc::State::kStop, nameOf(cause), line);
    ct::expectNoFault(line);
}

static void expectAcknowledgedByTheNextCycle(Cause cause, int line)
{
    bench().scan();
    ct::expectState(plc::State::kStop, nameOf(cause), line);
    ct::expectNoFault(line);
}

// Posts an acknowledge from the n-th write call of the coming cycles (1 is the first).
static void acknowledgeInWrite(int nth)
{
    auto calls = std::make_shared<int>(0);
    bench().io.onWrite = [calls, nth] {
        if (++*calls == nth) bench().plc().requestAcknowledge();
    };
}

// ---- history

static void test_new_controller_has_no_history()
{
    EXPECT_COUNT(0);
    EXPECT_LAST(kNone, 0);
    EXPECT_IO(0, 0);
    ct::bootRun(__LINE__);
    bench().scans(10);
    bench().plc().requestStop();
    bench().scan();
    EXPECT_COUNT(0);
    EXPECT_LAST(kNone, 0);
    EXPECT_IO(0, 0);
}

static void test_every_cause_is_numbered_and_kept()
{
    for (Cause cause : kCauses) {
        runWithLimitsOfOne();
        arm(cause);
        faultCycle(cause, __LINE__);
        const plc::Fault fault = bench().plc().fault();
        EXPECT_COUNT(1);
        expectLast(fault.code, fault.instruction, __LINE__);
        acknowledge();
        EXPECT_STATE(kStop);
        EXPECT_NO_FAULT();
        EXPECT_COUNT(1);
        expectLast(fault.code, fault.instruction, __LINE__);
    }
}

static void test_history_follows_the_successive_faults()
{
    ct::bootRun(__LINE__);
    const uint16_t division = ct::indexOf(ct::plant(), pb::op::DIV);
    const uint16_t multiplication = ct::indexOf(ct::plant(), pb::op::FMUL);
    ct::provokeDivisionFault(__LINE__);
    EXPECT_COUNT(1);
    EXPECT_LAST(kDivisionByZero, division);
    acknowledge();
    ct::startRun(__LINE__);
    EXPECT_COUNT(1);  // entering RUN keeps it
    EXPECT_LAST(kDivisionByZero, division);
    bench().io.inputs.bits[2] = 1;
    bench().scan();
    bench().io.inputs.bits[2] = 0;
    EXPECT_COUNT(2);
    EXPECT_LAST(kInvalidReal, multiplication);
    acknowledge();
    ct::loadPlant(2, __LINE__);
    EXPECT_COUNT(2);  // a load keeps it
    EXPECT_LAST(kInvalidReal, multiplication);
    bench().io.failReads = 3;
    bench().scans(2);
    EXPECT_COUNT(2);
    bench().scan();
    EXPECT_FAULT(kInputFailure);
    EXPECT_COUNT(3);
    EXPECT_LAST(kInputFailure, 0);
}

// Further causes while in FAULT are not faults of their own.
static void test_no_new_number_while_in_fault()
{
    ct::bootRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    const uint16_t division = bench().plc().fault().instruction;
    bench().io.failReads = 20;
    bench().io.failWrites = 20;
    bench().io.readUs = kTooLate;
    for (int i = 0; i < 30; ++i) {
        bench().scan();
        EXPECT_COUNT(1);
        EXPECT_LAST(kDivisionByZero, division);
    }
}

static void test_faults_outside_run_are_numbered()
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.ioFailureLimit = 1;
    ct::reset(config);
    bench().io.failReads = 1;
    bench().scan();  // first cycle
    EXPECT_FAULT(kInputFailure);
    EXPECT_COUNT(1);
    acknowledge();
    bench().io.failWrites = 1;
    bench().scan();  // STOP
    EXPECT_FAULT(kOutputFailure);
    EXPECT_COUNT(2);
    EXPECT_LAST(kOutputFailure, 0);
}

// An acknowledge with a dead input: a new fault, with a new number, each time.
static void test_a_fault_raised_again_gets_a_new_number()
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.ioFailureLimit = 1;
    ct::reset(config);
    bench().io.failReads = FakeIo::kForever;
    bench().scan();
    for (uint32_t round = 1; round <= 1000; ++round) {
        EXPECT_COUNT(round);
        acknowledge();  // applied after the read of this cycle
        EXPECT_STATE(kStop);
        bench().scan();
        EXPECT_FAULT(kInputFailure);
    }
    EXPECT_COUNT(1001);
}

// ---- acknowledge before the fault is raised

static void test_acknowledge_before_the_faulting_cycle()
{
    for (Cause cause : kCauses) {
        runWithLimitsOfOne();
        bench().plc().requestAcknowledge();
        arm(cause);
        faultCycle(cause, __LINE__);
        expectStillFaulted(cause, __LINE__);
    }
}

static void test_acknowledge_from_the_watchdog_before_the_fault()
{
    for (Cause cause : kCauses) {
        runWithLimitsOfOne();
        arm(cause);
        bench().watchdog.onFeed = [] { bench().plc().requestAcknowledge(); };
        faultCycle(cause, __LINE__);
        expectStillFaulted(cause, __LINE__);
    }
}

static void test_acknowledge_from_the_read_before_the_fault()
{
    for (Cause cause : kCauses) {
        runWithLimitsOfOne();
        arm(cause);
        bench().io.onRead = [] { bench().plc().requestAcknowledge(); };
        faultCycle(cause, __LINE__);
        expectStillFaulted(cause, __LINE__);
    }
}

// ---- acknowledge from the writes of the faulting cycle

// The write is about to fail, or to be too slow: the fault does not exist yet. The
// request is read by the next cycle and must be dropped.
static void test_acknowledge_from_the_write_that_raises_the_fault()
{
    for (Cause cause : kCauses) {
        if (!raisedByTheWrite(cause)) continue;
        runWithLimitsOfOne();
        arm(cause);
        acknowledgeInWrite(1);
        faultCycle(cause, __LINE__);
        expectStillFaulted(cause, __LINE__);
    }
}

// The fault is raised before the outputs are put at rest.
static void test_acknowledge_from_the_write_after_the_fault()
{
    for (Cause cause : kCauses) {
        if (raisedByTheWrite(cause)) continue;
        runWithLimitsOfOne();
        arm(cause);
        acknowledgeInWrite(1);
        faultCycle(cause, __LINE__);
        expectAcknowledgedByTheNextCycle(cause, __LINE__);
    }
}

static void test_acknowledge_from_the_second_write()
{
    for (Cause cause : kCauses) {
        if (!raisedByTheWrite(cause)) continue;
        runWithLimitsOfOne();
        arm(cause);
        acknowledgeInWrite(2);
        faultCycle(cause, __LINE__);
        expectAcknowledgedByTheNextCycle(cause, __LINE__);
    }
}

// Two requests are pending: the latest one is for the current fault.
static void test_a_later_acknowledge_replaces_a_stale_one()
{
    for (Cause cause : kCauses) {
        if (!raisedByTheWrite(cause)) continue;
        runWithLimitsOfOne();
        arm(cause);
        bench().io.onWrite = [] { bench().plc().requestAcknowledge(); };  // both writes
        faultCycle(cause, __LINE__);
        expectAcknowledgedByTheNextCycle(cause, __LINE__);
    }
    runWithLimitsOfOne();
    bench().plc().requestAcknowledge();  // stale
    arm(Cause::kEarlyOverrun);
    acknowledgeInWrite(1);
    faultCycle(Cause::kEarlyOverrun, __LINE__);
    expectAcknowledgedByTheNextCycle(Cause::kEarlyOverrun, __LINE__);
}

// ---- acknowledge after the fault

static void test_acknowledge_after_the_faulting_cycle()
{
    for (Cause cause : kCauses) {
        runWithLimitsOfOne();
        arm(cause);
        faultCycle(cause, __LINE__);
        bench().plc().requestAcknowledge();
        expectAcknowledgedByTheNextCycle(cause, __LINE__);
    }
}

static void test_acknowledge_much_later()
{
    ct::bootRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    bench().scans(1000);
    acknowledge();
    EXPECT_STATE(kStop);
}

// Posted while in FAULT: applied by the cycle that reads it.
static void test_acknowledge_from_a_hook_while_in_fault()
{
    for (bool fromRead : {false, true}) {
        ct::reset();
        ct::bootRun(__LINE__);
        ct::provokeDivisionFault(__LINE__);
        const auto post = [] { bench().plc().requestAcknowledge(); };
        if (fromRead) {
            bench().io.onRead = post;
        } else {
            bench().watchdog.onFeed = post;
        }
        bench().scan();
        EXPECT_STATE(kStop);
        EXPECT_NO_FAULT();
    }
}

// ---- an acknowledge never applies to another fault

// Posted once fault 1 is cleared; fault 2 appears before the request is read.
static void test_acknowledge_of_the_previous_fault()
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.ioFailureLimit = 1;
    ct::reset(config);
    ct::bootRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    bench().plc().requestAcknowledge();
    bench().io.failWrites = 1;
    acknowledgeInWrite(1);  // STOP by now; this very write fails
    bench().scan();
    disarm();
    EXPECT_FAULT(kOutputFailure);
    EXPECT_COUNT(2);
    expectStillFaulted(Cause::kOutput, __LINE__);
    EXPECT_COUNT(2);
}

static void test_acknowledge_in_stop_is_not_remembered()
{
    ct::bootRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    acknowledge();
    bench().plc().requestAcknowledge();
    bench().plc().requestAcknowledge();
    ct::startRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    bench().scans(3);
    EXPECT_FAULT(kDivisionByZero);
    EXPECT_COUNT(2);
}

// ---- I/O totals

static void test_io_totals_in_every_state()
{
    ct::loadPlant(1, __LINE__);
    bench().io.failReads = 1;
    bench().io.failWrites = 1;
    bench().scan();  // first cycle
    EXPECT_IO(1, 1);
    bench().scan();  // a success, below the limit
    bench().io.failReads = 2;
    bench().scans(2);  // STOP
    EXPECT_IO(3, 1);
    ct::startRun(__LINE__);
    EXPECT_IO(3, 1);  // entering RUN keeps them
    bench().io.failWrites = 2;
    bench().scans(2);
    EXPECT_IO(3, 3);
    ct::provokeDivisionFault(__LINE__);
    bench().io.failReads = 4;
    bench().io.failWrites = 5;
    bench().scans(10);  // FAULT
    EXPECT_IO(7, 8);
    acknowledge();
    EXPECT_IO(7, 8);
    ct::loadPlant(2, __LINE__);
    ct::startRun(__LINE__);
    bench().scans(10);
    EXPECT_IO(7, 8);  // successes and a load keep them
}

// The totals go far beyond the limit and any counter of 8 or 16 bits.
static void test_io_totals_do_not_stop_at_the_limit()
{
    ct::bootRun(__LINE__);
    bench().io.failReads = FakeIo::kForever;
    bench().scans(70000);
    EXPECT_IO(70000, 0);
    bench().io.failReads = 0;
    bench().io.failWrites = FakeIo::kForever;
    bench().scans(70000);
    EXPECT_IO(70000, 70000);
    EXPECT_COUNT(1);
}

// Both writes of a fault cycle are counted.
static void test_the_second_write_is_counted()
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.ioFailureLimit = 1;
    ct::reset(config);
    ct::bootRun(__LINE__);
    bench().io.failWrites = 2;
    bench().scan();
    TEST_ASSERT_EQUAL_INT(2, static_cast<int>(bench().io.log.size()));
    EXPECT_IO(0, 2);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_new_controller_has_no_history);
    RUN_TEST(test_every_cause_is_numbered_and_kept);
    RUN_TEST(test_history_follows_the_successive_faults);
    RUN_TEST(test_no_new_number_while_in_fault);
    RUN_TEST(test_faults_outside_run_are_numbered);
    RUN_TEST(test_a_fault_raised_again_gets_a_new_number);
    RUN_TEST(test_acknowledge_before_the_faulting_cycle);
    RUN_TEST(test_acknowledge_from_the_watchdog_before_the_fault);
    RUN_TEST(test_acknowledge_from_the_read_before_the_fault);
    RUN_TEST(test_acknowledge_from_the_write_that_raises_the_fault);
    RUN_TEST(test_acknowledge_from_the_write_after_the_fault);
    RUN_TEST(test_acknowledge_from_the_second_write);
    RUN_TEST(test_a_later_acknowledge_replaces_a_stale_one);
    RUN_TEST(test_acknowledge_after_the_faulting_cycle);
    RUN_TEST(test_acknowledge_much_later);
    RUN_TEST(test_acknowledge_from_a_hook_while_in_fault);
    RUN_TEST(test_acknowledge_of_the_previous_fault);
    RUN_TEST(test_acknowledge_in_stop_is_not_remembered);
    RUN_TEST(test_io_totals_in_every_state);
    RUN_TEST(test_io_totals_do_not_stop_at_the_limit);
    RUN_TEST(test_the_second_write_is_counted);
    return UNITY_END();
}
