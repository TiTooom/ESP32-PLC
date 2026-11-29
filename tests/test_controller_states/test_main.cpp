// Controller: states, transitions, requests and automatic start.
#include <plc/controller.h>
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <type_traits>

#include "../common/controller_fixture.h"

using ct::bench;

void setUp() { ct::reset(); }
void tearDown() { ct::slot().reset(); }

// Ports are interfaces that the engine never destroys.
static_assert(std::has_virtual_destructor<plc::Clock>::value, "Clock");
static_assert(std::has_virtual_destructor<plc::IoDriver>::value, "IoDriver");
static_assert(std::has_virtual_destructor<plc::Watchdog>::value, "Watchdog");
static_assert(!std::is_destructible<plc::Clock>::value, "Clock destructor must be protected");
static_assert(!std::is_destructible<plc::IoDriver>::value, "IoDriver destructor");
static_assert(!std::is_destructible<plc::Watchdog>::value, "Watchdog destructor");

// ---- construction and first cycle

static void test_new_controller()
{
    EXPECT_STATE(kStarting);
    EXPECT_NO_FAULT();
    const plc::ScanStats stats = bench().stats();
    TEST_ASSERT_EQUAL_UINT32(0, stats.scans);
    TEST_ASSERT_EQUAL_UINT32(0, stats.overruns);
    TEST_ASSERT_EQUAL_UINT32(0, stats.lastUs);
    TEST_ASSERT_EQUAL_UINT32(0, stats.minUs);
    TEST_ASSERT_EQUAL_UINT32(0, stats.maxUs);
    TEST_ASSERT_EQUAL_UINT32(0, stats.maxIntervalUs);
    TEST_ASSERT_EQUAL_UINT32(0, stats.lateScans);
    TEST_ASSERT_FALSE(bench().plc().hasProgram());
    TEST_ASSERT_EQUAL_UINT32(0, bench().plc().worstCaseUs());
}

static void test_default_configuration()
{
    const plc::ControllerConfig config;
    TEST_ASSERT_EQUAL_UINT32(10, config.periodMs);
    TEST_ASSERT_EQUAL_UINT8(3, config.overrunLimit);
    TEST_ASSERT_EQUAL_UINT8(3, config.ioFailureLimit);
    TEST_ASSERT_FALSE(config.autoStart);
    TEST_ASSERT_EQUAL_UINT16(240, config.cpuMhz);
    TEST_ASSERT_EQUAL_UINT8(50, config.maxLoadPercent);
    TEST_ASSERT_TRUE(ct::sameImage(config.safeOutputs, plc::OutputImage{}));
}

static void test_requests_do_nothing_before_a_cycle()
{
    ct::loadPlant(1, __LINE__);
    const uint32_t reads = bench().io.reads;
    const uint32_t writes = bench().io.writes;
    const uint32_t feeds = bench().watchdog.feeds;
    bench().plc().requestRun();
    bench().plc().requestStop();
    bench().plc().requestAcknowledge();
    EXPECT_STATE(kStarting);
    TEST_ASSERT_EQUAL_UINT32(reads, bench().io.reads);
    TEST_ASSERT_EQUAL_UINT32(writes, bench().io.writes);
    TEST_ASSERT_EQUAL_UINT32(feeds, bench().watchdog.feeds);
}

static void test_state_changes_only_in_a_cycle()
{
    ct::bootPlant(__LINE__);
    bench().plc().requestRun();
    EXPECT_STATE(kStop);
    bench().scan();
    EXPECT_STATE(kRun);
    bench().plc().requestStop();
    EXPECT_STATE(kRun);
    bench().scan();
    EXPECT_STATE(kStop);
}

static void test_first_cycle_without_program()
{
    bench().scan();
    EXPECT_STATE(kStop);
    EXPECT_NO_FAULT();
    EXPECT_SAFE_SCAN();
}

static void test_first_cycle_with_program()
{
    ct::loadPlant(1, __LINE__);
    bench().scan();
    EXPECT_STATE(kStop);
    EXPECT_SAFE_SCAN();
    TEST_ASSERT_EQUAL_INT32(0, bench().data(0));
}

// ---- automatic start

// The first cycle only puts the outputs at rest; the program runs from the next one.
static void test_auto_start()
{
    ct::reset(ct::autoStartConfig());
    ct::loadPlant(4, __LINE__);
    bench().scan();
    EXPECT_STATE(kRun);
    EXPECT_SAFE_SCAN();
    TEST_ASSERT_EQUAL_INT32(0, bench().data(0));
    bench().scan();
    EXPECT_STATE(kRun);
    EXPECT_PLANT_OUTPUTS(4);
    TEST_ASSERT_EQUAL_INT32(1, bench().data(0));
    TEST_ASSERT_EQUAL_INT32(1001, bench().data(1));
}

static void test_auto_start_without_program()
{
    ct::reset(ct::autoStartConfig());
    bench().scan();
    EXPECT_STATE(kStop);
    EXPECT_SAFE_SCAN();
    ct::loadPlant(1, __LINE__);
    bench().scans(3);
    EXPECT_STATE(kStop);  // automatic start happens at boot only
    EXPECT_SAFE_SCAN();
}

static void test_auto_start_with_a_refused_program()
{
    ct::reset(ct::autoStartConfig());
    std::vector<uint8_t> bytes = ct::plant().build().bytes;
    bytes.back() = static_cast<uint8_t>(bytes.back() ^ 1);
    TEST_ASSERT_FALSE(bench().load(bytes).ok());
    bench().scans(3);
    EXPECT_STATE(kStop);
    EXPECT_NO_FAULT();
}

static void test_no_second_auto_start_after_a_stop()
{
    ct::reset(ct::autoStartConfig());
    ct::loadPlant(1, __LINE__);
    bench().scans(2);
    bench().plc().requestStop();
    bench().scans(5);
    EXPECT_STATE(kStop);
    EXPECT_SAFE_SCAN();
}

static void test_no_auto_start_after_an_acknowledge()
{
    ct::reset(ct::autoStartConfig());
    ct::loadPlant(1, __LINE__);
    bench().scans(2);
    ct::provokeDivisionFault(__LINE__);
    bench().plc().requestAcknowledge();
    bench().scans(5);
    EXPECT_STATE(kStop);
}

// ---- every state with every combination of requests

enum : int { kReqRun = 1, kReqStop = 2, kReqAck = 4 };

static void request(int combination, bool reverse)
{
    const int order[3] = {kReqRun, kReqStop, kReqAck};
    for (int i = 0; i < 3; ++i) {
        const int bit = order[reverse ? 2 - i : i];
        if ((combination & bit) == 0) continue;
        if (bit == kReqRun) bench().plc().requestRun();
        if (bit == kReqStop) bench().plc().requestStop();
        if (bit == kReqAck) bench().plc().requestAcknowledge();
    }
}

using Prepare = void (*)();
using Expected = plc::State (*)(int);

// boot: the cycle under test is the first one, which never runs the program.
static void checkTransitions(const plc::ControllerConfig& config, Prepare prepare,
                             Expected expected, int line, bool boot = false)
{
    for (int combination = 0; combination < 8; ++combination) {
        for (bool reverse : {false, true}) {
            ct::reset(config);
            prepare();
            request(combination, reverse);
            bench().scan();
            char what[96];
            std::snprintf(what, sizeof(what), "requests run=%d stop=%d ack=%d reverse=%d",
                          combination & 1, (combination >> 1) & 1, (combination >> 2) & 1,
                          reverse ? 1 : 0);
            const plc::State state = expected(combination);
            ct::expectState(state, what, line);
            if (state == plc::State::kRun && !boot) {
                UNITY_TEST_ASSERT(bench().io.outputs.bits[1] == 1,
                                  static_cast<UNITY_LINE_TYPE>(line), what);
            } else {
                ct::expectLastWriteSafe(line);
            }
            if (state != plc::State::kFault) ct::expectNoFault(line);
            // Nothing is remembered.
            bench().scans(2);
            ct::expectState(state, what, line);
        }
    }
}

static void test_transitions_from_starting()
{
    checkTransitions(
        ct::defaultConfig(), [] { ct::loadPlant(1, __LINE__); },
        [](int) { return plc::State::kStop; }, __LINE__, true);
}

// A stop request pending at boot prevents the automatic start.
static void test_transitions_from_starting_with_auto_start()
{
    checkTransitions(
        ct::autoStartConfig(),
        [] { ct::loadPlant(1, __LINE__); },
        [](int c) {
            return (c & kReqStop) != 0 ? plc::State::kStop : plc::State::kRun;
        },
        __LINE__, true);
}

static void test_transitions_from_stop()
{
    checkTransitions(
        ct::defaultConfig(), [] { ct::bootPlant(__LINE__); },
        [](int c) {
            return (c & kReqRun) != 0 && (c & kReqStop) == 0 ? plc::State::kRun
                                                             : plc::State::kStop;
        },
        __LINE__);
}

static void test_transitions_from_run()
{
    checkTransitions(
        ct::defaultConfig(), [] { ct::bootRun(__LINE__); },
        [](int c) {
            return (c & kReqStop) != 0 ? plc::State::kStop : plc::State::kRun;
        },
        __LINE__);
}

// Only an acknowledge leaves FAULT, and it leads to STOP.
static void test_transitions_from_fault()
{
    checkTransitions(
        ct::defaultConfig(),
        [] {
            ct::bootRun(__LINE__);
            ct::provokeDivisionFault(__LINE__);
        },
        [](int c) {
            return (c & kReqAck) != 0 ? plc::State::kStop : plc::State::kFault;
        },
        __LINE__);
}

// ---- requests that do not apply are dropped

static void test_run_without_program_is_dropped()
{
    bench().scan();
    bench().plc().requestRun();
    bench().scan();
    EXPECT_STATE(kStop);
    EXPECT_NO_FAULT();
    ct::loadPlant(1, __LINE__);
    bench().scans(3);
    EXPECT_STATE(kStop);
}

static void test_run_during_a_fault_is_dropped()
{
    ct::bootRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    bench().plc().requestRun();
    bench().scan();
    bench().plc().requestAcknowledge();
    bench().scans(3);
    EXPECT_STATE(kStop);
}

static void test_acknowledge_before_a_fault_is_dropped()
{
    ct::bootPlant(__LINE__);
    bench().plc().requestAcknowledge();
    bench().scan();
    ct::startRun(__LINE__);
    bench().plc().requestAcknowledge();
    bench().scan();
    ct::provokeDivisionFault(__LINE__);
    bench().scans(3);
    EXPECT_FAULT(kDivisionByZero);
}

static void test_repeated_requests()
{
    ct::bootPlant(__LINE__);
    for (int i = 0; i < 1000; ++i) bench().plc().requestRun();
    bench().scan();
    EXPECT_STATE(kRun);
    for (int i = 0; i < 1000; ++i) bench().plc().requestStop();
    bench().scan();
    EXPECT_STATE(kStop);
    bench().scans(3);
    EXPECT_STATE(kStop);
}

// ---- what a transition does in its own cycle

static void test_run_executes_in_the_same_cycle()
{
    ct::bootPlant(__LINE__);
    ct::startRun(__LINE__);
    EXPECT_PLANT_OUTPUTS(1);
    TEST_ASSERT_EQUAL_INT32(1, bench().data(0));
}

static void test_stop_rests_in_the_same_cycle()
{
    ct::bootRun(__LINE__);
    bench().scans(4);
    bench().plc().requestStop();
    bench().scan();
    EXPECT_STATE(kStop);
    EXPECT_SAFE_SCAN();
    TEST_ASSERT_EQUAL_INT32(5, bench().data(0));
}

static void test_memory_is_kept_in_stop_and_reset_on_run()
{
    ct::bootRun(__LINE__);
    for (int i = 0; i < 4; ++i) {
        bench().io.inputs.bits[3] = 1;
        bench().scan();
        bench().io.inputs.bits[3] = 0;
        bench().scan();
    }
    TEST_ASSERT_EQUAL_INT32(9, bench().data(0));
    TEST_ASSERT_EQUAL_INT32(4, bench().data(2));
    bench().plc().requestStop();
    bench().scans(5);
    TEST_ASSERT_EQUAL_INT32(9, bench().data(0));
    TEST_ASSERT_EQUAL_INT32(4, bench().data(2));
    ct::startRun(__LINE__);
    TEST_ASSERT_EQUAL_INT32(1, bench().data(0));
    TEST_ASSERT_EQUAL_INT32(1001, bench().data(1));
    TEST_ASSERT_EQUAL_INT32(0, bench().data(2));  // block state too
}

static void test_run_request_while_running_does_not_restart()
{
    ct::bootRun(__LINE__);
    bench().scans(3);
    bench().plc().requestRun();
    bench().scan();
    TEST_ASSERT_EQUAL_INT32(5, bench().data(0));
    TEST_ASSERT_EQUAL_UINT32(5, bench().stats().scans);
}

static void test_run_again_after_a_fault()
{
    ct::bootRun(__LINE__);
    bench().scans(3);
    ct::provokeDivisionFault(__LINE__);
    bench().plc().requestAcknowledge();
    bench().scan();
    EXPECT_STATE(kStop);
    EXPECT_NO_FAULT();
    EXPECT_SAFE_SCAN();
    ct::startRun(__LINE__);
    EXPECT_PLANT_OUTPUTS(1);
    TEST_ASSERT_EQUAL_INT32(1, bench().data(0));
}

// ---- requests arriving while a cycle runs are not lost

static void once(std::function<void()>& hook, std::function<void()> action)
{
    auto done = std::make_shared<bool>(false);
    hook = [done, action] {
        if (!*done) {
            *done = true;
            action();
        }
    };
}

static void test_stop_requested_while_writing()
{
    ct::bootRun(__LINE__);
    once(bench().io.onWrite, [] { bench().plc().requestStop(); });
    bench().scan();
    bench().scan();
    EXPECT_STATE(kStop);
    EXPECT_SAFE_SCAN();
}

static void test_run_requested_while_writing()
{
    ct::bootPlant(__LINE__);
    once(bench().io.onWrite, [] { bench().plc().requestRun(); });
    bench().scan();
    bench().scan();
    EXPECT_STATE(kRun);
}

static void test_stop_requested_while_reading()
{
    ct::bootRun(__LINE__);
    once(bench().io.onRead, [] { bench().plc().requestStop(); });
    bench().scans(2);
    EXPECT_STATE(kStop);
}

static void test_acknowledge_requested_while_writing_a_fault()
{
    ct::bootRun(__LINE__);
    once(bench().io.onWrite, [] { bench().plc().requestAcknowledge(); });
    ct::provokeDivisionFault(__LINE__);
    bench().scan();
    EXPECT_STATE(kStop);
}

// ---- configuration and texts

static void test_configuration_is_copied()
{
    ct::loadPlant(1, __LINE__);
    const plc::OutputImage safe = bench().config.safeOutputs;
    bench().config.safeOutputs = plc::OutputImage{};
    bench().config.autoStart = true;
    bench().scan();
    EXPECT_STATE(kStop);
    TEST_ASSERT_TRUE(ct::sameImage(safe, bench().io.outputs));
}

static void test_fault_texts()
{
    const plc::FaultCode codes[] = {
        plc::FaultCode::kNone,          plc::FaultCode::kScanOverrun,
        plc::FaultCode::kDivisionByZero, plc::FaultCode::kInvalidReal,
        plc::FaultCode::kInputFailure,  plc::FaultCode::kOutputFailure,
        plc::FaultCode::kInternal,      plc::FaultCode::kComponentCritical,
        plc::FaultCode::kWatchdog,      plc::FaultCode::kCrash,
        plc::FaultCode::kLoopLimit};
    for (size_t i = 0; i < 11; ++i) {
        const char* text = plc::toString(codes[i]);
        TEST_ASSERT_NOT_NULL(text);
        TEST_ASSERT_TRUE(std::strlen(text) > 0);
        for (size_t j = 0; j < i; ++j) {
            TEST_ASSERT_TRUE_MESSAGE(std::strcmp(text, plc::toString(codes[j])) != 0, text);
        }
    }
    TEST_ASSERT_NOT_NULL(plc::toString(static_cast<plc::FaultCode>(200)));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_new_controller);
    RUN_TEST(test_default_configuration);
    RUN_TEST(test_requests_do_nothing_before_a_cycle);
    RUN_TEST(test_state_changes_only_in_a_cycle);
    RUN_TEST(test_first_cycle_without_program);
    RUN_TEST(test_first_cycle_with_program);
    RUN_TEST(test_auto_start);
    RUN_TEST(test_auto_start_without_program);
    RUN_TEST(test_auto_start_with_a_refused_program);
    RUN_TEST(test_no_second_auto_start_after_a_stop);
    RUN_TEST(test_no_auto_start_after_an_acknowledge);
    RUN_TEST(test_transitions_from_starting);
    RUN_TEST(test_transitions_from_starting_with_auto_start);
    RUN_TEST(test_transitions_from_stop);
    RUN_TEST(test_transitions_from_run);
    RUN_TEST(test_transitions_from_fault);
    RUN_TEST(test_run_without_program_is_dropped);
    RUN_TEST(test_run_during_a_fault_is_dropped);
    RUN_TEST(test_acknowledge_before_a_fault_is_dropped);
    RUN_TEST(test_repeated_requests);
    RUN_TEST(test_run_executes_in_the_same_cycle);
    RUN_TEST(test_stop_rests_in_the_same_cycle);
    RUN_TEST(test_memory_is_kept_in_stop_and_reset_on_run);
    RUN_TEST(test_run_request_while_running_does_not_restart);
    RUN_TEST(test_run_again_after_a_fault);
    RUN_TEST(test_stop_requested_while_writing);
    RUN_TEST(test_run_requested_while_writing);
    RUN_TEST(test_stop_requested_while_reading);
    RUN_TEST(test_acknowledge_requested_while_writing_a_fault);
    RUN_TEST(test_configuration_is_copied);
    RUN_TEST(test_fault_texts);
    return UNITY_END();
}
