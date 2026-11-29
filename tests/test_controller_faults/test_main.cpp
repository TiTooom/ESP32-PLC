// Controller: I/O failures, execution faults, the first fault and its acknowledge.
#include <plc/controller.h>
#include <unity.h>

#include <cstdint>
#include <vector>

#include "../common/controller_fixture.h"

using ct::bench;
namespace op = pb::op;

constexpr uint32_t kForever = FakeIo::kForever;

void setUp() { ct::reset(); }
void tearDown() { ct::slot().reset(); }

static uint32_t& failures(bool input)
{
    return input ? bench().io.failReads : bench().io.failWrites;
}

static plc::FaultCode ioCode(bool input)
{
    return input ? plc::FaultCode::kInputFailure : plc::FaultCode::kOutputFailure;
}

// The fault cycle of an I/O failure: code, no instruction, safe values last.
static void expectIoFault(bool input, int line)
{
    ct::expectFault(ioCode(input), line);
    UNITY_TEST_ASSERT_EQUAL_UINT16(0, bench().plc().fault().instruction,
                                   static_cast<UNITY_LINE_TYPE>(line), "no instruction");
    ct::expectLastWriteSafe(line);
    if (input) ct::expectSafeScan(line);
}

#define EXPECT_IO_FAULT(input) expectIoFault((input), __LINE__)

// ---- consecutive failures

static void checkLimitInRun(bool input)
{
    ct::reset();
    ct::bootRun(__LINE__);
    failures(input) = kForever;
    for (int i = 0; i < 2; ++i) {
        bench().scan();
        EXPECT_STATE(kRun);
        TEST_ASSERT_EQUAL_INT(1, static_cast<int>(bench().io.log.size()));
    }
    bench().scan();
    EXPECT_IO_FAULT(input);
}

static void test_input_failures_in_run() { checkLimitInRun(true); }
static void test_output_failures_in_run() { checkLimitInRun(false); }

// A read failure that faults stops the program before it runs.
static void test_no_execution_in_the_input_fault_cycle()
{
    ct::bootRun(__LINE__);
    bench().io.failReads = 3;
    bench().scans(3);
    EXPECT_IO_FAULT(true);
    TEST_ASSERT_EQUAL_INT32(3, bench().data(0));
}

// The write that reaches the limit failed: the safe values follow in the same cycle.
static void test_safe_values_after_the_failed_write()
{
    ct::bootRun(__LINE__);
    bench().io.failWrites = 3;  // the next write after these succeeds
    bench().scans(3);
    EXPECT_IO_FAULT(false);
    TEST_ASSERT_TRUE(ct::sameImage(bench().io.outputs, bench().config.safeOutputs));
}

static void test_safe_values_retried_until_written()
{
    ct::bootRun(__LINE__);
    bench().io.failWrites = 20;
    bench().scans(3);
    for (int i = 0; i < 30; ++i) {
        bench().scan();
        EXPECT_FAULT(kOutputFailure);
        EXPECT_LAST_WRITE_SAFE();
    }
    TEST_ASSERT_TRUE(ct::sameImage(bench().io.outputs, bench().config.safeOutputs));
}

static void test_a_success_restarts_the_count()
{
    for (bool input : {true, false}) {
        ct::reset();
        ct::bootRun(__LINE__);
        for (int i = 0; i < 20; ++i) {
            failures(input) = 2;
            bench().scans(2);
            bench().scan();  // succeeds
        }
        EXPECT_STATE(kRun);
        EXPECT_NO_FAULT();
        failures(input) = 3;
        bench().scans(3);
        EXPECT_IO_FAULT(input);
    }
}

static void test_alternate_failures_never_fault()
{
    ct::bootRun(__LINE__);
    for (int i = 0; i < 50; ++i) {
        bench().io.failReads = (i % 2 == 0) ? 1 : 0;
        bench().io.failWrites = (i % 2 == 0) ? 0 : 1;
        bench().scan();
    }
    EXPECT_STATE(kRun);
}

// Reads and writes are counted apart, and a success of one does not clear the other.
static void test_reads_and_writes_are_counted_apart()
{
    ct::bootRun(__LINE__);
    bench().io.failReads = kForever;
    bench().io.failWrites = kForever;
    bench().scans(2);
    EXPECT_STATE(kRun);
    bench().scan();
    EXPECT_FAULT(kInputFailure);  // the read comes first in the cycle
}

static void checkFaultInStop(bool input)
{
    ct::reset();
    ct::bootPlant(__LINE__);
    failures(input) = kForever;
    bench().scans(2);
    EXPECT_STATE(kStop);
    bench().scan();
    EXPECT_IO_FAULT(input);
}

static void test_input_failures_in_stop() { checkFaultInStop(true); }
static void test_output_failures_in_stop() { checkFaultInStop(false); }

static void test_io_failures_without_a_program()
{
    bench().scan();
    bench().io.failReads = kForever;
    bench().scans(3);
    EXPECT_FAULT(kInputFailure);
}

// The count goes on from STOP into RUN.
static void test_count_kept_when_run_is_requested()
{
    for (bool input : {true, false}) {
        ct::reset();
        ct::bootPlant(__LINE__);
        failures(input) = 3;
        bench().scans(2);
        bench().plc().requestRun();
        bench().scan();
        EXPECT_IO_FAULT(input);
        // A read fault comes before the request: nothing runs.
        if (input) TEST_ASSERT_EQUAL_INT32(0, bench().data(0));
        bench().scans(3);
        EXPECT_IO_FAULT(input);
    }
}

static void test_failures_during_the_first_cycle()
{
    for (bool input : {true, false}) {
        for (bool autoStart : {false, true}) {
            plc::ControllerConfig config =
                autoStart ? ct::autoStartConfig() : ct::defaultConfig();
            config.ioFailureLimit = 1;
            ct::reset(config);
            ct::loadPlant(1, __LINE__);
            failures(input) = 1;
            bench().scan();
            EXPECT_IO_FAULT(input);
            bench().scans(3);
            EXPECT_IO_FAULT(input);
            TEST_ASSERT_EQUAL_INT32(0, bench().data(0));
        }
    }
}

static void test_limits()
{
    for (bool input : {true, false}) {
        for (int limit : {0, 1, 2, 255}) {  // 0 is read as 1
            plc::ControllerConfig config = ct::defaultConfig();
            config.ioFailureLimit = static_cast<uint8_t>(limit);
            ct::reset(config);
            ct::bootRun(__LINE__);
            bench().scans(3);
            EXPECT_STATE(kRun);
            const int needed = limit == 0 ? 1 : limit;
            failures(input) = kForever;
            for (int i = 1; i < needed; ++i) {
                bench().scan();
                EXPECT_STATE(kRun);
            }
            bench().scan();
            EXPECT_IO_FAULT(input);
        }
    }
}

// More failures than any counter of 8 or 16 bits holds.
static void test_endless_failures()
{
    ct::bootRun(__LINE__);
    bench().io.failReads = kForever;
    bench().io.failWrites = kForever;
    for (int i = 0; i < 70000; ++i) bench().scan();
    EXPECT_FAULT(kInputFailure);
    EXPECT_LAST_WRITE_SAFE();
}

// ---- execution faults

struct ExecCase {
    const char* name;
    std::vector<pb::Instruction> code;
    plc::FaultCode expected;
};

static void test_execution_faults()
{
    using pb::ins;
    using pb::push;
    using pb::pushReal;
    const ExecCase cases[] = {
        {"DIV", {push(1), push(0), ins(op::DIV)}, plc::FaultCode::kDivisionByZero},
        {"MOD", {push(1), push(0), ins(op::MOD)}, plc::FaultCode::kDivisionByZero},
        {"FDIV", {pushReal(1.0f), pushReal(0.0f), ins(op::FDIV)},
         plc::FaultCode::kDivisionByZero},
        {"FMUL", {pushReal(3.0e38f), pushReal(10.0f), ins(op::FMUL)},
         plc::FaultCode::kInvalidReal},
        {"FTOI", {pushReal(3.0e9f), ins(op::FTOI)}, plc::FaultCode::kInvalidReal},
    };
    for (const ExecCase& item : cases) {
        ct::reset();
        // Some outputs are set before the fault: they must never be written.
        std::vector<pb::Instruction> code = {push(1), pb::store(pb::kQ, 0), push(99),
                                             pb::store(pb::kQW, 0)};
        code.insert(code.end(), item.code.begin(), item.code.end());
        const uint16_t faulting = static_cast<uint16_t>(code.size() - 1);
        code.push_back(ins(op::DROP));
        code.push_back(pb::end());
        pb::ProgramBuilder builder = pb::programWith(code);
        builder.outputBits = 1;
        builder.outputWords = 1;
        TEST_ASSERT_TRUE_MESSAGE(bench().load(builder).ok(), item.name);
        bench().scan();
        bench().plc().requestRun();
        bench().scan();
        ct::expectFault(item.expected, __LINE__);
        TEST_ASSERT_EQUAL_UINT16_MESSAGE(faulting, bench().plc().fault().instruction, item.name);
        EXPECT_SAFE_SCAN();
    }
}

// A loop that goes on past its limit stops the controller, outputs at rest.
static void test_loop_limit_fault()
{
    using pb::push;
    ct::reset();
    pb::ProgramBuilder builder = pb::programWith(
        {push(1), pb::store(pb::kQ, 0), push(1), pb::jz(5), pb::loop(0, 100, 2), pb::end()});
    builder.outputBits = 1;
    TEST_ASSERT_TRUE(bench().load(builder).ok());
    bench().scan();
    bench().plc().requestRun();
    bench().scan();
    ct::expectFault(plc::FaultCode::kLoopLimit, __LINE__);
    TEST_ASSERT_EQUAL_UINT16(4, bench().plc().fault().instruction);
    TEST_ASSERT_EQUAL_STRING("loop limit exceeded",
                             plc::toString(plc::FaultCode::kLoopLimit));
    EXPECT_SAFE_SCAN();
}

static void test_fault_while_running()
{
    for (bool real : {false, true}) {
        ct::reset();
        ct::bootRun(__LINE__);
        bench().scans(3);
        bench().io.inputs.bits[real ? 2 : 1] = 1;
        bench().scan();
        ct::expectFault(real ? plc::FaultCode::kInvalidReal : plc::FaultCode::kDivisionByZero,
                        __LINE__);
        TEST_ASSERT_EQUAL_UINT16(
            ct::indexOf(ct::plant(), real ? op::FMUL : op::DIV),
            bench().plc().fault().instruction);
        EXPECT_SAFE_SCAN();
        // The cause disappears, the fault stays.
        bench().io.inputs.bits[real ? 2 : 1] = 0;
        bench().scans(10);
        EXPECT_STATE(kFault);
        EXPECT_SAFE_SCAN();
    }
}

static void test_internal_fault()
{
    pb::ProgramBuilder builder = pb::programWith(
        {pb::push(1), pb::store(pb::kQ, 0), pb::call(0), pb::end()});
    builder.outputBits = 1;
    builder.blocks = {{ct::kFragileKey, 1, ""}};
    TEST_ASSERT_TRUE(bench().load(builder).ok());
    bench().scan();
    ct::startRun(__LINE__);
    ct::fragileType().step = nullptr;  // the engine is now inconsistent
    bench().scan();
    ct::fragileType().step = &ct::fragileStep;
    EXPECT_FAULT(kInternal);
    TEST_ASSERT_EQUAL_UINT16(2, bench().plc().fault().instruction);
    EXPECT_SAFE_SCAN();
}

// ---- the first fault is kept

static void test_first_fault_kept_over_io_failures()
{
    ct::bootRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    const plc::Fault first = bench().plc().fault();
    bench().io.failReads = 10;
    bench().io.failWrites = 20;
    for (int i = 0; i < 30; ++i) {
        bench().scan();
        EXPECT_FAULT(kDivisionByZero);
        TEST_ASSERT_EQUAL_UINT16(first.instruction, bench().plc().fault().instruction);
        EXPECT_LAST_WRITE_SAFE();
    }
}

static void test_first_fault_kept_over_a_failed_safe_write()
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.ioFailureLimit = 1;
    ct::reset(config);
    ct::bootRun(__LINE__);
    bench().io.failWrites = 5;
    ct::provokeDivisionFault(__LINE__);
    EXPECT_LAST_WRITE_SAFE();
    bench().scans(6);
    EXPECT_FAULT(kDivisionByZero);
    TEST_ASSERT_TRUE(ct::sameImage(bench().io.outputs, bench().config.safeOutputs));
}

static void test_first_io_fault_kept()
{
    ct::bootRun(__LINE__);
    bench().io.failWrites = 3;
    bench().scans(3);
    bench().io.failReads = 10;
    bench().io.inputs.bits[1] = 1;
    bench().scans(20);
    EXPECT_FAULT(kOutputFailure);
}

// ---- acknowledge

static void test_acknowledge_clears_the_fault()
{
    ct::bootRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    bench().plc().requestAcknowledge();
    EXPECT_FAULT(kDivisionByZero);  // not before the cycle
    bench().scan();
    EXPECT_STATE(kStop);
    EXPECT_NO_FAULT();
    EXPECT_SAFE_SCAN();
}

static void test_acknowledge_pending_when_an_input_fault_appears()
{
    ct::bootRun(__LINE__);
    bench().io.failReads = 3;
    bench().scans(2);
    bench().plc().requestAcknowledge();
    bench().scan();
    EXPECT_FAULT(kInputFailure);
    bench().scans(3);
    EXPECT_FAULT(kInputFailure);
}

static void test_acknowledge_pending_when_an_output_fault_appears()
{
    ct::bootRun(__LINE__);
    bench().io.failWrites = 3;
    bench().scans(2);
    bench().plc().requestAcknowledge();
    bench().scan();
    EXPECT_FAULT(kOutputFailure);
    bench().scans(3);
    EXPECT_FAULT(kOutputFailure);
}

static void test_acknowledge_pending_when_an_execution_fault_appears()
{
    ct::bootRun(__LINE__);
    bench().plc().requestAcknowledge();
    ct::provokeDivisionFault(__LINE__);
    bench().scans(3);
    EXPECT_FAULT(kDivisionByZero);
}

// Acknowledged while the I/O still fails: back to FAULT, never to RUN.
static void test_acknowledge_with_failing_io()
{
    for (bool input : {true, false}) {
        ct::reset();
        ct::bootRun(__LINE__);
        failures(input) = kForever;
        bench().scans(10);
        EXPECT_STATE(kFault);
        for (int round = 0; round < 3; ++round) {
            bench().plc().requestAcknowledge();
            // At most one cycle for the acknowledge and three more failures.
            for (int i = 0; i < 4; ++i) {
                bench().scan();
                EXPECT_LAST_WRITE_SAFE();
                TEST_ASSERT_TRUE(bench().state() != plc::State::kRun);
            }
            ct::expectFault(ioCode(input), __LINE__);
        }
    }
}

// Old failures are forgotten once the I/O works again.
static void test_stop_stays_after_recovery()
{
    for (bool input : {true, false}) {
        ct::reset();
        ct::bootRun(__LINE__);
        failures(input) = 50;
        bench().scans(60);
        failures(input) = 0;
        bench().scan();
        EXPECT_STATE(kFault);  // recovery alone does not clear the fault
        bench().plc().requestAcknowledge();
        bench().scan();
        EXPECT_STATE(kStop);
        failures(input) = 2;
        bench().scans(20);
        EXPECT_STATE(kStop);
        ct::startRun(__LINE__);
        EXPECT_PLANT_OUTPUTS(1);
        TEST_ASSERT_EQUAL_INT32(1, bench().data(0));
    }
}

static void test_the_next_fault_has_its_own_code()
{
    ct::bootRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    bench().plc().requestAcknowledge();
    bench().scan();
    ct::startRun(__LINE__);
    bench().io.inputs.bits[2] = 1;
    bench().scan();
    EXPECT_FAULT(kInvalidReal);
    TEST_ASSERT_EQUAL_UINT16(ct::indexOf(ct::plant(), op::FMUL),
                             bench().plc().fault().instruction);
    bench().io.inputs.bits[2] = 0;
    bench().plc().requestAcknowledge();
    bench().scan();
    bench().io.failReads = 3;
    bench().scans(3);
    EXPECT_IO_FAULT(true);
}

static void test_inputs_still_read_in_fault()
{
    ct::bootRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    bench().io.inputs.words[0] = 4242;
    bench().scan();
    TEST_ASSERT_EQUAL_INT16(4242, bench().memory().input.words[0]);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_input_failures_in_run);
    RUN_TEST(test_output_failures_in_run);
    RUN_TEST(test_no_execution_in_the_input_fault_cycle);
    RUN_TEST(test_safe_values_after_the_failed_write);
    RUN_TEST(test_safe_values_retried_until_written);
    RUN_TEST(test_a_success_restarts_the_count);
    RUN_TEST(test_alternate_failures_never_fault);
    RUN_TEST(test_reads_and_writes_are_counted_apart);
    RUN_TEST(test_input_failures_in_stop);
    RUN_TEST(test_output_failures_in_stop);
    RUN_TEST(test_io_failures_without_a_program);
    RUN_TEST(test_count_kept_when_run_is_requested);
    RUN_TEST(test_failures_during_the_first_cycle);
    RUN_TEST(test_limits);
    RUN_TEST(test_endless_failures);
    RUN_TEST(test_execution_faults);
    RUN_TEST(test_loop_limit_fault);
    RUN_TEST(test_fault_while_running);
    RUN_TEST(test_internal_fault);
    RUN_TEST(test_first_fault_kept_over_io_failures);
    RUN_TEST(test_first_fault_kept_over_a_failed_safe_write);
    RUN_TEST(test_first_io_fault_kept);
    RUN_TEST(test_acknowledge_clears_the_fault);
    RUN_TEST(test_acknowledge_pending_when_an_input_fault_appears);
    RUN_TEST(test_acknowledge_pending_when_an_output_fault_appears);
    RUN_TEST(test_acknowledge_pending_when_an_execution_fault_appears);
    RUN_TEST(test_acknowledge_with_failing_io);
    RUN_TEST(test_stop_stays_after_recovery);
    RUN_TEST(test_the_next_fault_has_its_own_code);
    RUN_TEST(test_inputs_still_read_in_fault);
    return UNITY_END();
}
