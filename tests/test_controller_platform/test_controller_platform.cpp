// What the platform around the controller uses: faults found outside the cycle, the
// status for other tasks, retained values and the components at the end of a late cycle.
#include <unity.h>

#include <plc/component_host.h>
#include <plc/controller.h>
#include <plc/standard_blocks.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "../common/fake_ports.h"
#include "../common/program_builder.h"

using plc::FaultCode;
using plc::State;

namespace {

// Adds 1 to D0 and M-word D1, copies I0 to Q0. Divides by zero while I1 is true.
std::vector<uint8_t> counterProgram()
{
    namespace op = pb::op;
    std::vector<pb::Instruction> code = {
        pb::load(pb::kD, 0), pb::push(1), pb::ins(op::ADD), pb::store(pb::kD, 0),
        pb::load(pb::kI, 0), pb::store(pb::kQ, 0),
        pb::load(pb::kI, 1)};
    const int32_t end = static_cast<int32_t>(code.size()) + 5;
    code.insert(code.end(), {pb::jz(end), pb::push(1), pb::push(0), pb::ins(op::DIV),
                             pb::ins(op::DROP), pb::end()});
    pb::ProgramBuilder builder = pb::programWith(code);
    builder.inputBits = 2;
    builder.outputBits = 1;
    builder.data = {0};
    return builder.build().bytes;
}

// Records what the controller asks of the retained values.
struct FakeRetain : plc::RetainLink {
    std::vector<std::string> calls;
    int32_t kept = 0;
    bool hasValue = false;

    void restore(const plc::Program&, plc::Memory& memory) override
    {
        calls.push_back("restore");
        if (hasValue) memory.data[0] = kept;
    }
    void capture(const plc::Program&, const plc::Memory& memory) override
    {
        calls.push_back("capture");
        kept = memory.data[0];
        hasValue = true;
    }
    size_t count(const std::string& name) const
    {
        size_t total = 0;
        for (const std::string& call : calls) total += call == name ? 1u : 0u;
        return total;
    }
};

// Records the end of each cycle as the components hear it.
struct FakeLink : plc::ComponentLink {
    FakeClock* clock = nullptr;
    uint32_t endUs = 0;  // duration of endScan
    std::vector<bool> ends;

    const plc::BlockType* find(uint32_t, const char*, size_t) const override { return nullptr; }
    void bind(const plc::Program&) override {}
    void beginScan(plc::Memory&) override {}
    void endScan(const plc::Memory&, bool running) override
    {
        ends.push_back(running);
        clock->advanceUs(endUs);
    }
    bool criticalFailure() const override { return false; }
};

struct Bench {
    FakeClock clock;
    FakeIo io{clock};
    FakeWatchdog watchdog;
    plc::BlockRegistry blocks;
    FakeRetain retain;
    FakeLink link;
    plc::ControllerConfig config;
    std::vector<uint8_t> binary = counterProgram();
    std::unique_ptr<plc::Controller> controller;

    explicit Bench(bool autoStart = false)
    {
        plc::registerStandardBlocks(blocks);
        link.clock = &clock;
        config.autoStart = autoStart;
        config.safeOutputs.bits[3] = 1;
        controller.reset(
            new plc::Controller(clock, io, watchdog, blocks, config, &link, &retain));
    }
    void load() { TEST_ASSERT_TRUE(controller->load(binary.data(), binary.size()).ok()); }
    void scan()
    {
        controller->scan();
        clock.advanceMs(10);
    }
    void run()
    {
        load();
        scan();
        controller->requestRun();
        scan();
        TEST_ASSERT_TRUE(controller->state() == State::kRun);
    }
};

}  // namespace

void setUp() {}
void tearDown() {}

// ---- faults found outside the cycle

static void test_fault_reported_before_the_first_cycle()
{
    Bench bench(true);
    bench.load();
    bench.controller->reportFault(FaultCode::kWatchdog);
    TEST_ASSERT_TRUE(bench.controller->state() == State::kFault);
    bench.scan();
    bench.scan();
    TEST_ASSERT_TRUE(bench.controller->state() == State::kFault);
    TEST_ASSERT_TRUE(bench.controller->fault().code == FaultCode::kWatchdog);
    TEST_ASSERT_EQUAL_UINT32(1, bench.controller->faultCount());
    TEST_ASSERT_EQUAL_UINT8(1, bench.io.outputs.bits[3]);
    TEST_ASSERT_EQUAL_UINT8(0, bench.io.outputs.bits[0]);
}

static void test_first_cycle_after_a_report_counts_no_interval()
{
    Bench bench;
    bench.clock.setMs(5000);
    bench.controller->reportFault(FaultCode::kCrash);
    bench.scan();
    TEST_ASSERT_EQUAL_UINT32(0, bench.controller->stats().maxIntervalUs);
    TEST_ASSERT_EQUAL_UINT32(0, bench.controller->stats().lateScans);
}

static void test_acknowledge_leads_to_stop_and_the_program_stays()
{
    Bench bench(true);
    bench.load();
    bench.controller->reportFault(FaultCode::kCrash);
    bench.scan();
    bench.controller->requestAcknowledge();
    bench.scan();
    TEST_ASSERT_TRUE(bench.controller->state() == State::kStop);
    bench.controller->requestRun();
    bench.scan();
    TEST_ASSERT_TRUE(bench.controller->state() == State::kRun);
}

static void test_crash_has_a_text()
{
    TEST_ASSERT_EQUAL_STRING("crash restart", plc::toString(FaultCode::kCrash));
}

// ---- status for another task

static void test_status_before_the_first_cycle()
{
    Bench bench;
    const plc::ControllerStatus& status = bench.controller->status();
    TEST_ASSERT_TRUE(status.state == State::kStarting);
    TEST_ASSERT_TRUE(status.fault.code == FaultCode::kNone);
    TEST_ASSERT_FALSE(status.hasProgram);
}

static void test_status_follows_each_cycle()
{
    Bench bench;
    bench.run();
    bench.io.inputs.bits[0] = 1;
    bench.scan();
    const plc::ControllerStatus& status = bench.controller->status();
    TEST_ASSERT_TRUE(status.state == State::kRun);
    TEST_ASSERT_TRUE(status.hasProgram);
    TEST_ASSERT_EQUAL_UINT8(1, status.inputs[0]);
    TEST_ASSERT_EQUAL_UINT8(1, status.outputs[0]);
    TEST_ASSERT_EQUAL_UINT8(0, status.outputs[3]);
    TEST_ASSERT_EQUAL_UINT32(bench.controller->stats().scans, status.stats.scans);
}

static void test_status_shows_the_rest_values_written_by_a_fault()
{
    Bench bench;
    bench.run();
    bench.io.inputs.bits[0] = 1;
    bench.io.inputs.bits[1] = 1;
    bench.scan();
    const plc::ControllerStatus& status = bench.controller->status();
    TEST_ASSERT_TRUE(status.state == State::kFault);
    TEST_ASSERT_TRUE(status.fault.code == FaultCode::kDivisionByZero);
    TEST_ASSERT_EQUAL_UINT8(0, status.outputs[0]);
    TEST_ASSERT_EQUAL_UINT8(1, status.outputs[3]);
    TEST_ASSERT_EQUAL_UINT32(1, status.faultCount);
}

static void test_status_counts_io_failures()
{
    Bench bench;
    bench.scan();
    bench.io.failReads = 1;
    bench.scan();
    TEST_ASSERT_EQUAL_UINT32(1, bench.controller->status().io.readFailures);
}

// ---- retained values

static void test_values_are_restored_at_load_and_at_each_run()
{
    Bench bench;
    bench.retain.hasValue = true;
    bench.retain.kept = 100;
    bench.load();
    TEST_ASSERT_EQUAL_size_t(1, bench.retain.count("restore"));
    TEST_ASSERT_EQUAL_INT32(100, bench.controller->memory().data[0]);
    bench.scan();
    bench.controller->requestRun();
    bench.scan();
    TEST_ASSERT_EQUAL_size_t(2, bench.retain.count("restore"));
    TEST_ASSERT_EQUAL_INT32(101, bench.controller->memory().data[0]);
    TEST_ASSERT_EQUAL_INT32(101, bench.retain.kept);
}

static void test_values_are_captured_after_each_run_of_the_program_only()
{
    Bench bench;
    bench.load();
    for (int i = 0; i < 5; ++i) bench.scan();
    TEST_ASSERT_EQUAL_size_t(0, bench.retain.count("capture"));
    bench.controller->requestRun();
    for (int i = 0; i < 3; ++i) bench.scan();
    TEST_ASSERT_EQUAL_size_t(3, bench.retain.count("capture"));
    bench.controller->requestStop();
    for (int i = 0; i < 3; ++i) bench.scan();
    TEST_ASSERT_EQUAL_size_t(3, bench.retain.count("capture"));
}

static void test_values_of_a_faulty_run_are_not_captured()
{
    Bench bench;
    bench.run();
    const int32_t kept = bench.retain.kept;
    bench.io.inputs.bits[1] = 1;
    bench.scan();
    TEST_ASSERT_TRUE(bench.controller->state() == State::kFault);
    TEST_ASSERT_EQUAL_INT32(kept, bench.retain.kept);
}

static void test_values_survive_a_stop()
{
    Bench bench;
    bench.run();
    for (int i = 0; i < 4; ++i) bench.scan();
    const int32_t kept = bench.retain.kept;
    bench.controller->requestStop();
    bench.scan();
    bench.controller->requestRun();
    bench.scan();
    TEST_ASSERT_EQUAL_INT32(kept + 1, bench.controller->memory().data[0]);
}

// ---- the cost of the retained copy

static void test_retained_values_count_in_the_worst_case()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.memoryBits = 100;
    builder.data.assign(10, 0);
    const std::vector<uint8_t> plain = builder.build().bytes;
    builder.retainedBits = 100;
    builder.retainedCells = 10;
    const std::vector<uint8_t> kept = builder.build().bytes;
    Bench bench;
    TEST_ASSERT_TRUE(bench.controller->load(plain.data(), plain.size()).ok());
    const uint32_t without = bench.controller->worstCaseUs();
    TEST_ASSERT_TRUE(bench.controller->load(kept.data(), kept.size()).ok());
    // 500 cycles, and 24 for each of the 140 bytes, at 240 MHz.
    TEST_ASSERT_UINT32_WITHIN(1, without + (500 + 24 * 140) / 240,
                              bench.controller->worstCaseUs());
}

// ---- the load buffer

static void test_program_read_into_the_load_buffer()
{
    Bench bench(true);
    for (int round = 0; round < 3; ++round) {
        uint8_t* buffer = bench.controller->loadBuffer();
        TEST_ASSERT_NOT_NULL(buffer);
        std::copy(bench.binary.begin(), bench.binary.end(), buffer);
        TEST_ASSERT_TRUE(bench.controller->load(buffer, bench.binary.size()).ok());
        // The program in use is not the free buffer any more.
        TEST_ASSERT_TRUE(bench.controller->loadBuffer() != buffer);
    }
    // A refused program leaves the one in use alone.
    uint8_t* buffer = bench.controller->loadBuffer();
    std::fill(buffer, buffer + plc::kMaxProgramSize, 0xFF);
    TEST_ASSERT_FALSE(bench.controller->load(buffer, 100).ok());
    bench.scan();
    bench.scan();
    TEST_ASSERT_TRUE(bench.controller->state() == State::kRun);
    TEST_ASSERT_NULL(bench.controller->loadBuffer());
}

// ---- end of the cycle

static void test_end_of_scan_counts_in_the_duration()
{
    Bench bench;
    bench.run();
    bench.link.endUs = 3000;
    bench.scan();
    TEST_ASSERT_EQUAL_UINT32(3000, bench.controller->stats().lastUs);
}

static void test_slow_end_of_scan_faults_and_the_components_are_told()
{
    Bench bench;
    bench.run();
    bench.link.endUs = 25000;  // more than two periods
    bench.link.ends.clear();
    bench.scan();
    TEST_ASSERT_TRUE(bench.controller->state() == State::kFault);
    TEST_ASSERT_TRUE(bench.controller->fault().code == FaultCode::kScanOverrun);
    TEST_ASSERT_EQUAL_size_t(2, bench.link.ends.size());
    TEST_ASSERT_TRUE(bench.link.ends[0]);
    TEST_ASSERT_FALSE(bench.link.ends[1]);
    TEST_ASSERT_EQUAL_UINT8(1, bench.io.outputs.bits[3]);
}

static void test_one_end_of_scan_otherwise()
{
    Bench bench;
    bench.run();
    bench.link.ends.clear();
    bench.scan();
    bench.io.failWrites = FakeIo::kForever;
    for (int i = 0; i < 4; ++i) bench.scan();
    TEST_ASSERT_TRUE(bench.controller->state() == State::kFault);
    TEST_ASSERT_EQUAL_size_t(5, bench.link.ends.size());
    TEST_ASSERT_FALSE(bench.link.ends.back());
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_fault_reported_before_the_first_cycle);
    RUN_TEST(test_first_cycle_after_a_report_counts_no_interval);
    RUN_TEST(test_acknowledge_leads_to_stop_and_the_program_stays);
    RUN_TEST(test_crash_has_a_text);
    RUN_TEST(test_status_before_the_first_cycle);
    RUN_TEST(test_status_follows_each_cycle);
    RUN_TEST(test_status_shows_the_rest_values_written_by_a_fault);
    RUN_TEST(test_status_counts_io_failures);
    RUN_TEST(test_values_are_restored_at_load_and_at_each_run);
    RUN_TEST(test_values_are_captured_after_each_run_of_the_program_only);
    RUN_TEST(test_values_of_a_faulty_run_are_not_captured);
    RUN_TEST(test_values_survive_a_stop);
    RUN_TEST(test_retained_values_count_in_the_worst_case);
    RUN_TEST(test_program_read_into_the_load_buffer);
    RUN_TEST(test_end_of_scan_counts_in_the_duration);
    RUN_TEST(test_slow_end_of_scan_faults_and_the_components_are_told);
    RUN_TEST(test_one_end_of_scan_otherwise);
    return UNITY_END();
}
