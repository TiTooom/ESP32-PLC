// Controller and components: calls made by the cycle, loading, values and commands from
// end to end, critical components.
#include <plc/component_host.h>
#include <plc/controller.h>
#include <unity.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "../common/component_plant.h"
#include "../common/test_blocks.h"

using cp::Plant;
using plc::State;
using sim::Call;
using Status = plc::UpdateStatus;

static std::unique_ptr<Plant> bench;
static Plant& plant() { return *bench; }

static Plant& fresh(const plc::ControllerConfig& config = ct::defaultConfig(),
                    const cf::Spec& level = cp::levelSpec(),
                    const cf::Spec& pump = cp::pumpSpec(),
                    const cf::Spec& guard = cp::guardSpec())
{
    bench.reset();
    bench.reset(new Plant(config, level, pump, guard));
    return *bench;
}

void setUp() { fresh(); }
void tearDown() { bench.reset(); }

#define EXPECT_PLANT(state) plant().expect(State::state, __LINE__)

static void expectCriticalFault(int line)
{
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    plant().expect(State::kFault, line);
    UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(plc::FaultCode::kComponentCritical),
                                static_cast<int>(plant().plc().fault().code), at, "fault code");
    UNITY_TEST_ASSERT_EQUAL_UINT16(0, plant().plc().fault().instruction, at, "instruction");
}

static void expectSafeScan(int line)
{
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT_EQUAL_INT(1, static_cast<int>(plant().io.log.size()), at, "one write");
    UNITY_TEST_ASSERT(ct::sameImage(plant().io.log[0].image, plant().config.safeOutputs), at,
                      "outputs not safe");
}

// ---- values from end to end

static void test_the_program_reads_a_component()
{
    plant().bootRun();
    plant().cycle();
    TEST_ASSERT_EQUAL_INT16(1234, plant().qw(0));
    TEST_ASSERT_EQUAL_UINT8(1, plant().q(0));
    TEST_ASSERT_EQUAL_INT16(0, plant().qw(1));
    TEST_ASSERT_EQUAL_INT32(55, plant().data(1));
    for (int value : {-32768, 0, 32767}) {
        plant().level.outputs = {value, 0};
        plant().cycle(2);
        TEST_ASSERT_EQUAL_INT16(value, plant().qw(0));
    }
}

static void test_the_program_drives_a_component()
{
    plant().bootRun();
    for (int value : {-32768, -55, 0, 700, 32767}) {
        plant().io.inputs.words[0] = static_cast<int16_t>(value);
        plant().io.inputs.bits[1] = static_cast<uint8_t>(value & 1);
        plant().cycle();
        TEST_ASSERT_EQUAL_INT32(value, plant().pump.lastUpdate().inputs[0]);
        TEST_ASSERT_EQUAL_INT32(value & 1, plant().pump.lastUpdate().inputs[1]);
    }
}

static void test_the_first_cycle_of_a_run_sees_the_components()
{
    cf::Spec level = cp::levelSpec();
    level.updatesWhenStopped = true;
    Plant& p = fresh(ct::defaultConfig(), level);
    p.bootStop();
    p.plc().requestRun();
    p.scan();
    EXPECT_PLANT(kRun);
    TEST_ASSERT_EQUAL_INT16(1234, p.qw(0));
    TEST_ASSERT_EQUAL_UINT8(1, p.q(0));
}

static void test_a_command_from_end_to_end()
{
    plant().bootRun();
    plant().pump.status = Status::kBusy;
    plant().io.inputs.words[0] = 42;
    plant().io.inputs.bits[0] = 1;
    plant().cycle();
    TEST_ASSERT_TRUE(plant().pump.lastUpdate().start);
    TEST_ASSERT_EQUAL_INT32(42, plant().pump.lastUpdate().inputs[0]);
    for (int i = 0; i < 5; ++i) {
        plant().cycle();
        TEST_ASSERT_EQUAL_UINT8(1, plant().q(1));
        TEST_ASSERT_EQUAL_UINT8(0, plant().q(2));
    }
    plant().pump.status = Status::kOk;
    plant().cycle(2);
    TEST_ASSERT_EQUAL_UINT8(0, plant().q(1));
    TEST_ASSERT_EQUAL_UINT8(1, plant().q(2));
    // Again.
    plant().io.inputs.bits[0] = 0;
    plant().cycle();
    plant().io.inputs.bits[0] = 1;
    plant().scan();
    plant().scan();
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(0, plant().q(2), "done of the previous command");
    TEST_ASSERT_EQUAL_UINT8(1, plant().q(1));
    plant().cycle(2);
    TEST_ASSERT_EQUAL_UINT8(1, plant().q(2));
    TEST_ASSERT_EQUAL_INT(2, static_cast<int>(plant().pump.starts()));
}

// ---- who calls what

static void test_the_controller_never_calls_a_component()
{
    TEST_ASSERT_TRUE(plant().load(cp::program()).ok());
    for (int i = 0; i < 20; ++i) {
        plant().clock.advanceMs(10);
        if (i == 3) plant().plc().requestRun();
        if (i == 13) plant().plc().requestStop();
        plant().scan();
    }
    TEST_ASSERT_TRUE(plant().level.log.empty());
    TEST_ASSERT_TRUE(plant().pump.log.empty());
    TEST_ASSERT_TRUE(plant().guard.log.empty());
}

static void test_without_a_program()
{
    plant().cycle(3);
    EXPECT_PLANT(kStop);
    EXPECT_CALLS(plant().pump, 1, 0);
    EXPECT_SAFE_STATES(1, plant().pump);
    plant().plc().requestRun();
    plant().cycle();
    EXPECT_PLANT(kStop);
}

static void test_stop_puts_the_components_at_rest()
{
    plant().bootRun();
    plant().io.inputs.words[0] = 100;
    plant().cycle(3);
    plant().pump.clearLog();
    plant().plc().requestStop();
    plant().cycle(5);
    EXPECT_SAFE_STATES(1, plant().pump);
    EXPECT_CALLS(plant().pump, 0, 0);
    plant().plc().requestRun();
    plant().cycle(3);
    TEST_ASSERT_TRUE(plant().pump.updates() >= 2);
}

static void test_components_are_visible_in_stop()
{
    cf::Spec level = cp::levelSpec();
    level.updatesWhenStopped = true;
    Plant& p = fresh(ct::defaultConfig(), level);
    p.bootStop();
    const cf::Layout layout = cf::layoutOf(level);
    for (int value : {7, -8, 9}) {
        p.level.outputs = {value, 1};
        p.cycle(2);
        EXPECT_PLANT(kStop);
        TEST_ASSERT_EQUAL_INT32(value, p.pin(0, layout.out(0)));
        TEST_ASSERT_EQUAL_INT32(1, p.pin(0, layout.valid()));
    }
    expectSafeScan(__LINE__);
}

static void test_components_are_visible_in_fault()
{
    cf::Spec level = cp::levelSpec();
    level.updatesWhenStopped = true;
    Plant& p = fresh(ct::defaultConfig(), level);
    p.bootRun();
    p.io.inputs.bits[2] = 1;
    p.cycle();
    EXPECT_PLANT(kFault);
    p.level.outputs = {-300, 0};
    p.cycle(2);
    TEST_ASSERT_EQUAL_INT32(-300, p.pin(0, cf::layoutOf(level).out(0)));
}

static void test_an_execution_fault_puts_the_components_at_rest()
{
    plant().bootRun();
    plant().io.inputs.words[0] = 100;
    plant().cycle(3);
    plant().pump.clearLog();
    plant().io.inputs.words[0] = 200;
    plant().io.inputs.bits[2] = 1;
    plant().cycle(5);
    EXPECT_PLANT(kFault);
    EXPECT_SAFE_STATES(1, plant().pump);
    EXPECT_CALLS(plant().pump, 0, 0);
}

// The overrun is found after the write: the components must hear of it in the same cycle.
static void test_a_late_overrun_puts_the_components_at_rest()
{
    plant().bootRun();
    plant().pump.clearLog();
    plant().io.writeUs = 25000;
    plant().scan();
    EXPECT_PLANT(kFault);
    plant().io.writeUs = 0;
    plant().clock.advanceMs(10);
    plant().host->serviceAll();
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(plant().pump.log.size()));
    TEST_ASSERT_TRUE(plant().pump.log[0].call == Call::kSafeState);
}

static void test_an_output_failure_puts_the_components_at_rest()
{
    plant().bootRun();
    plant().io.failWrites = FakeIo::kForever;
    plant().cycle(2);
    EXPECT_PLANT(kRun);
    plant().pump.clearLog();
    plant().cycle(3);
    EXPECT_PLANT(kFault);
    EXPECT_SAFE_STATES(1, plant().pump);
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(plant().pump.updates()));
}

static int32_t guardError()
{
    return plant().pin(2, cf::layoutOf(cp::guardSpec()).error());
}

static void expectRunGoesOn(uint32_t faults, int line)
{
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    for (int i = 0; i < 4; ++i) {
        plant().cycle();
        plant().expect(State::kRun, line);
    }
    UNITY_TEST_ASSERT_EQUAL_UINT32(faults, plant().plc().faultCount(), at, "fault count");
}

static void test_a_controller_that_stops_cycling()
{
    cf::Spec pump = cp::pumpSpec();
    pump.commandTimeoutMs = 100;
    Plant& p = fresh(ct::defaultConfig(), cp::levelSpec(), pump);
    p.bootRun();
    p.cycle(30);
    p.pump.clearLog();
    for (int i = 0; i < 1000; ++i) {
        p.clock.advanceMs(1);
        p.host->serviceAll();
    }
    EXPECT_SAFE_STATES(1, p.pump);
    TEST_ASSERT_TRUE(p.pump.updates() <= 10);
    TEST_ASSERT_TRUE(p.pump.log.back().call == Call::kSafeState);
    // Back: the program learns of it, then the component goes on.
    const size_t begins = p.pump.begins();
    p.cycle();
    EXPECT_PLANT(kRun);
    TEST_ASSERT_EQUAL_UINT8(0, p.q(3));
    TEST_ASSERT_EQUAL_INT16(cf::kNoCommand, p.qw(2));
    TEST_ASSERT_EQUAL_INT32(55, p.data(1));  // kept
    p.cycle(2);
    EXPECT_PLANT(kRun);
    TEST_ASSERT_EQUAL_UINT8(1, p.q(3));
    TEST_ASSERT_EQUAL_INT16(cf::kNoError, p.qw(2));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(begins), static_cast<int>(p.pump.begins()));
    TEST_ASSERT_EQUAL_UINT32(0, p.plc().faultCount());
}

// ---- a cycle which stalls while the service goes on

static Plant& freshStalled(bool updatesWhenStopped)
{
    cf::Spec guard = cp::guardSpec();
    guard.commandTimeoutMs = 50;
    guard.updatesWhenStopped = updatesWhenStopped;
    return fresh(ct::defaultConfig(), cp::levelSpec(), cp::pumpSpec(), guard);
}

// No cycle for this long, the service running every 10 ms.
static void stall(uint32_t ms)
{
    for (uint32_t at = 0; at < ms; at += 10) {
        plant().clock.advanceMs(ms - at < 10 ? ms - at : 10);
        plant().host->serviceAll();
    }
}

static void test_a_stall_of_exactly_the_timeout_is_accepted()
{
    freshStalled(false).bootRun();
    plant().cycle(2);
    stall(50);
    plant().scan();
    EXPECT_PLANT(kRun);
    TEST_ASSERT_EQUAL_INT32(cf::kNoError, guardError());
}

static void test_a_stall_faults_a_critical_component()
{
    for (bool updates : {false, true}) {
        freshStalled(updates).bootRun();
        plant().cycle(2);
        const int32_t runs = plant().data(0);
        const size_t begins = plant().guard.begins();
        stall(51);
        plant().scan();
        expectCriticalFault(__LINE__);
        expectSafeScan(__LINE__);
        TEST_ASSERT_EQUAL_INT32(cf::kNoCommand, guardError());
        TEST_ASSERT_EQUAL_INT32_MESSAGE(runs, plant().data(0), "the program ran");
        // The board recovers: acknowledge, run again.
        plant().cycle(3);
        expectCriticalFault(__LINE__);
        plant().plc().requestAcknowledge();
        plant().cycle(2);
        EXPECT_PLANT(kStop);
        TEST_ASSERT_EQUAL_INT32(cf::kNoError, guardError());
        plant().plc().requestRun();
        expectRunGoesOn(1, __LINE__);
        TEST_ASSERT_EQUAL_INT(static_cast<int>(begins),
                              static_cast<int>(plant().guard.begins()));
    }
}

static void test_a_stall_which_ends_with_a_stop()
{
    for (bool updates : {false, true}) {
        freshStalled(updates).bootRun();
        stall(200);
        plant().plc().requestStop();
        plant().cycle(3);
        EXPECT_PLANT(kStop);
        TEST_ASSERT_EQUAL_UINT32(0, plant().plc().faultCount());
        plant().plc().requestRun();
        expectRunGoesOn(0, __LINE__);
    }
}

// A cycle late by far more than the service may be: the service is not to blame.
static void test_a_long_stall_blames_no_live_service()
{
    plant().bootRun();
    plant().cycle(2);
    stall(10000);
    plant().cycle();
    EXPECT_PLANT(kRun);
    TEST_ASSERT_EQUAL_INT32(cf::kNoError, guardError());
    TEST_ASSERT_EQUAL_INT16(cf::kNoError, plant().qw(2));
    TEST_ASSERT_EQUAL_UINT8(1, plant().q(0));
    expectRunGoesOn(0, __LINE__);
}

// After a fault every component is at rest before any component is updated again.
static void test_a_fault_rests_every_component_before_any_update()
{
    cf::Spec level = cp::levelSpec();
    level.updatesWhenStopped = true;  // first of the host, and updated in FAULT
    Plant& p = fresh(ct::defaultConfig(), level);
    p.bootRun();
    p.cycle(2);
    std::vector<Call> calls;
    p.level.onUpdate = [&calls](const int32_t*, int32_t*, bool) {
        calls.push_back(Call::kUpdate);
    };
    p.pump.onSafeState = [&calls] { calls.push_back(Call::kSafeState); };
    p.guard.onSafeState = [&calls] { calls.push_back(Call::kSafeState); };
    p.io.inputs.bits[2] = 1;
    p.cycle();
    EXPECT_PLANT(kFault);
    TEST_ASSERT_EQUAL_INT(3, static_cast<int>(calls.size()));
    TEST_ASSERT_TRUE(calls[0] == Call::kSafeState);
    TEST_ASSERT_TRUE(calls[1] == Call::kSafeState);
    TEST_ASSERT_TRUE(calls[2] == Call::kUpdate);
}

// ---- critical components

static void test_a_critical_failure_faults_before_the_program()
{
    plant().bootRun();
    plant().io.inputs.words[0] = 100;
    plant().cycle(2);
    plant().guard.status = Status::kError;
    plant().cycle();  // the cycle comes first: nothing known yet
    EXPECT_PLANT(kRun);
    const int32_t runs = plant().data(0);
    plant().pump.clearLog();
    plant().clock.advanceMs(10);
    plant().scan();
    expectCriticalFault(__LINE__);
    expectSafeScan(__LINE__);
    TEST_ASSERT_EQUAL_INT32_MESSAGE(runs, plant().data(0), "the program ran");
    TEST_ASSERT_EQUAL_UINT32(1, plant().plc().faultCount());
    plant().host->serviceAll();
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(plant().pump.log.size()));
    TEST_ASSERT_TRUE(plant().pump.log[0].call == Call::kSafeState);
}

static void test_every_kind_of_critical_failure()
{
    for (int kind = 0; kind < 3; ++kind) {
        cf::Spec guard = cp::guardSpec();
        guard.maxCallMs = 5;
        Plant& p = fresh(ct::defaultConfig(), cp::levelSpec(), cp::pumpSpec(), guard);
        if (kind == 0) p.guard.beginOk = false;
        TEST_ASSERT_TRUE(p.load(cp::program()).ok());
        p.scan();
        p.plc().requestRun();
        p.scan();
        EXPECT_PLANT(kRun);  // not ready yet is not a failure
        p.cycle(3);
        if (kind == 1) p.guard.status = Status::kError;
        if (kind == 2) p.guard.updateUs = 6000;
        p.cycle(2);
        expectCriticalFault(__LINE__);
    }
}

static void test_a_critical_component_not_yet_ready()
{
    TEST_ASSERT_TRUE(plant().load(cp::program()).ok());
    plant().scan();
    plant().plc().requestRun();
    for (int i = 0; i < 20; ++i) {
        plant().clock.advanceMs(10);
        plant().scan();
    }
    EXPECT_PLANT(kRun);
    // Prepared but not updated yet: not valid, but no failure either.
    plant().host->serviceAll();
    plant().scan();
    EXPECT_PLANT(kRun);
}

static void test_a_critical_failure_in_stop_blocks_the_run()
{
    plant().guard.beginOk = false;
    plant().bootStop();
    plant().cycle(5);
    EXPECT_PLANT(kStop);
    TEST_ASSERT_EQUAL_INT32(cf::kBeginFailed,
                            plant().pin(2, cf::layoutOf(cp::guardSpec()).error()));
    plant().plc().requestRun();
    plant().scan();
    expectCriticalFault(__LINE__);
    expectSafeScan(__LINE__);
    TEST_ASSERT_EQUAL_INT32(0, plant().data(0));
}

static void test_acknowledge_while_the_failure_remains()
{
    plant().guard.beginOk = false;
    plant().bootStop();
    for (uint32_t round = 1; round <= 3; ++round) {
        plant().plc().requestRun();
        plant().cycle();
        expectCriticalFault(__LINE__);
        TEST_ASSERT_EQUAL_UINT32(round, plant().plc().faultCount());
        plant().cycle(3);
        expectCriticalFault(__LINE__);
        plant().plc().requestAcknowledge();
        plant().cycle();
        EXPECT_PLANT(kStop);
    }
}

// The component does not update when stopped: preparing it again must be enough.
static void test_recovery_of_a_critical_component()
{
    plant().bootRun();
    plant().guard.next = {Status::kError};
    plant().cycle(2);
    expectCriticalFault(__LINE__);
    plant().clock.advanceMs(1000);
    plant().cycle(2);
    EXPECT_PLANT(kFault);  // waits for the acknowledge
    plant().plc().requestAcknowledge();
    plant().cycle();
    EXPECT_PLANT(kStop);
    plant().plc().requestRun();
    plant().cycle(5);
    EXPECT_PLANT(kRun);
}

static void test_a_failure_of_another_component_is_not_a_fault()
{
    plant().bootRun();
    plant().cycle(2);
    plant().level.next = {Status::kError};
    plant().level.beginOk = false;
    plant().cycle(2);
    EXPECT_PLANT(kRun);
    TEST_ASSERT_EQUAL_UINT8(0, plant().q(0));
    TEST_ASSERT_EQUAL_INT16(cf::kUpdateFailed, plant().qw(1));
    TEST_ASSERT_EQUAL_INT16(1234, plant().qw(0));  // kept
    plant().clock.advanceMs(1000);
    plant().cycle(2);
    EXPECT_PLANT(kRun);
    TEST_ASSERT_EQUAL_INT16(cf::kBeginFailed, plant().qw(1));
    TEST_ASSERT_EQUAL_INT16(1234, plant().qw(0));
    TEST_ASSERT_EQUAL_UINT32(0, plant().plc().faultCount());
}

// A critical component of the board counts even if the program does not use it. Not driven
// by the program, it is updated only if it updates when stopped.
static void test_an_unused_critical_component()
{
    cf::Spec guard = cp::guardSpec();
    guard.updatesWhenStopped = true;
    Plant& p = fresh(ct::defaultConfig(), cp::levelSpec(), cp::pumpSpec(), guard);
    p.bootRun(cp::program(1, false));
    p.guard.status = Status::kError;
    p.cycle(3);
    expectCriticalFault(__LINE__);
}

static void test_an_unused_critical_component_that_never_starts()
{
    plant().guard.beginOk = false;
    plant().bootStop(cp::program(1, false));
    plant().plc().requestRun();
    plant().cycle();
    expectCriticalFault(__LINE__);
}

static void test_a_stop_in_the_same_cycle_as_a_critical_failure()
{
    plant().bootRun();
    plant().guard.status = Status::kError;
    plant().cycle();
    plant().plc().requestStop();
    plant().cycle();
    EXPECT_PLANT(kStop);
    TEST_ASSERT_EQUAL_UINT32(0, plant().plc().faultCount());
}

static void test_the_first_fault_is_kept()
{
    plant().bootRun();
    plant().io.failReads = FakeIo::kForever;
    plant().cycle(2);
    EXPECT_PLANT(kRun);
    plant().guard.status = Status::kError;
    plant().cycle(1);
    plant().host->serviceAll();
    EXPECT_PLANT(kFault);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(plc::FaultCode::kInputFailure),
                          static_cast<int>(plant().plc().fault().code));
    plant().cycle(3);
    TEST_ASSERT_EQUAL_UINT32(1, plant().plc().faultCount());
}

// ---- critical failures recovered before a cycle sees them

static cf::Spec watchedGuardSpec()
{
    cf::Spec spec = cp::guardSpec();
    spec.maxCallMs = 5;
    spec.updatesWhenStopped = true;
    return spec;
}

static Plant& freshWatched()
{
    return fresh(ct::defaultConfig(), cp::levelSpec(), cp::pumpSpec(), watchedGuardSpec());
}

// Service passes only: the prepared component fails one update, then is prepared again.
static void failAndRecover(sim::SimComponent& part, bool timeout = false)
{
    const size_t begins = part.begins();
    const size_t updates = part.updates();
    if (timeout) {
        part.updateUs = 6000;
    } else {
        part.next = {Status::kError};
    }
    plant().clock.advanceMs(10);
    plant().host->serviceAll();
    part.updateUs = 0;
    TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(updates) + 1,
                                  static_cast<int>(part.updates()), "no failing update");
    plant().clock.advanceMs(plc::kBeginRetryMs);
    plant().host->serviceAll();
    TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(begins) + 1,
                                  static_cast<int>(part.begins()), "not prepared again");
}

// One cycle, without service: it faults before the program although no error is left.
static void expectFaultOfARecoveredFailure(int line)
{
    const int32_t runs = plant().data(0);
    plant().clock.advanceMs(10);
    plant().scan();
    expectCriticalFault(line);
    expectSafeScan(line);
    UNITY_TEST_ASSERT_EQUAL_INT32(runs, plant().data(0), static_cast<UNITY_LINE_TYPE>(line),
                                  "the program ran");
}

static void test_a_failure_recovered_in_run_faults()
{
    for (bool timeout : {false, true}) {
        freshWatched().bootRun();
        plant().cycle(2);
        failAndRecover(plant().guard, timeout);
        EXPECT_PLANT(kRun);
        expectFaultOfARecoveredFailure(__LINE__);
        TEST_ASSERT_EQUAL_INT32(cf::kNoError, guardError());
        TEST_ASSERT_EQUAL_UINT32(1, plant().plc().faultCount());
    }
}

static void test_a_begin_failure_recovered_in_run_faults()
{
    TEST_ASSERT_TRUE(plant().load(cp::program()).ok());
    plant().scan();
    plant().plc().requestRun();
    plant().scan();
    EXPECT_PLANT(kRun);
    plant().guard.beginOk = false;
    plant().host->serviceAll();
    plant().guard.beginOk = true;
    plant().clock.advanceMs(plc::kBeginRetryMs);
    plant().host->serviceAll();
    TEST_ASSERT_EQUAL_INT(2, static_cast<int>(plant().guard.begins()));
    expectFaultOfARecoveredFailure(__LINE__);
    TEST_ASSERT_EQUAL_INT32(cf::kNoError, guardError());
}

static void test_a_recovered_failure_of_an_unused_critical_component_faults()
{
    freshWatched().bootRun(cp::program(1, false));
    failAndRecover(plant().guard);
    expectFaultOfARecoveredFailure(__LINE__);
}

static void test_a_recovered_failure_of_another_component_is_not_a_fault()
{
    plant().bootRun();
    failAndRecover(plant().level);
    expectRunGoesOn(0, __LINE__);
}

static void test_a_failure_recovered_in_stop_is_forgotten()
{
    // No cycle between the failure and the recovery.
    freshWatched().bootStop();
    failAndRecover(plant().guard);
    plant().cycle(2);
    EXPECT_PLANT(kStop);
    plant().plc().requestRun();
    expectRunGoesOn(0, __LINE__);

    // The STOP cycles see the failure, then the recovery.
    freshWatched().bootStop();
    plant().guard.next = {Status::kError};
    plant().cycle(2);
    TEST_ASSERT_EQUAL_INT32(cf::kUpdateFailed, guardError());
    plant().clock.advanceMs(plc::kBeginRetryMs);
    plant().cycle(2);
    TEST_ASSERT_EQUAL_INT32(cf::kNoError, guardError());
    EXPECT_PLANT(kStop);
    plant().plc().requestRun();
    expectRunGoesOn(0, __LINE__);
}

static void test_a_failure_recovered_between_stop_and_run_is_forgotten()
{
    for (bool askedBefore : {false, true}) {
        freshWatched().bootStop();
        if (askedBefore) plant().plc().requestRun();
        failAndRecover(plant().guard);
        if (!askedBefore) plant().plc().requestRun();
        plant().scan();  // the first cycle of the run is the first to look
        EXPECT_PLANT(kRun);
        TEST_ASSERT_EQUAL_INT32(1, plant().data(0));
        expectRunGoesOn(0, __LINE__);
    }
}

// The cycle which would see the failure stops: the next run starts without it.
static void test_a_failure_recovered_before_the_stop_cycle_is_forgotten()
{
    freshWatched().bootRun();
    failAndRecover(plant().guard);
    plant().plc().requestStop();
    plant().scan();
    EXPECT_PLANT(kStop);
    plant().plc().requestRun();
    plant().scan();
    EXPECT_PLANT(kRun);
    expectRunGoesOn(0, __LINE__);
}

static void test_a_failure_recovered_after_the_first_run_cycle_faults()
{
    freshWatched().bootStop();
    plant().plc().requestRun();
    plant().scan();
    EXPECT_PLANT(kRun);
    failAndRecover(plant().guard);
    expectFaultOfARecoveredFailure(__LINE__);
}

static void test_recovered_failures_and_the_acknowledge()
{
    freshWatched().bootRun();
    failAndRecover(plant().guard);
    expectFaultOfARecoveredFailure(__LINE__);
    // In FAULT.
    failAndRecover(plant().guard);
    plant().cycle(2);
    EXPECT_PLANT(kFault);
    TEST_ASSERT_EQUAL_UINT32(1, plant().plc().faultCount());
    plant().plc().requestAcknowledge();
    plant().cycle();
    EXPECT_PLANT(kStop);
    // After the acknowledge, still stopped.
    failAndRecover(plant().guard);
    plant().plc().requestRun();
    expectRunGoesOn(1, __LINE__);
    // A new one in the new run counts.
    failAndRecover(plant().guard);
    expectFaultOfARecoveredFailure(__LINE__);
    TEST_ASSERT_EQUAL_UINT32(2, plant().plc().faultCount());
    // Acknowledged: it does not come back.
    plant().plc().requestAcknowledge();
    plant().scan();
    EXPECT_PLANT(kStop);
    plant().plc().requestRun();
    plant().scan();
    EXPECT_PLANT(kRun);
    expectRunGoesOn(2, __LINE__);
}

// The service runs between the two halves of a cycle.
static void test_a_failure_during_the_cycle_which_starts_or_ends_a_run()
{
    cf::Rig rig;
    sim::SimComponent& guard = rig.add("guard", watchedGuardSpec());
    rig.bind();
    rig.ready();
    const auto failAndRecoverHere = [&rig, &guard] {
        guard.next = {Status::kError};
        rig.step();
        rig.serviceAfter(plc::kBeginRetryMs);
    };
    rig.scan(false);

    // First cycle of a run: after its look, the failure counts at the next one.
    rig.look();
    TEST_ASSERT_FALSE(rig.host->criticalFailure());
    failAndRecoverHere();
    rig.end(true);
    rig.look();
    TEST_ASSERT_TRUE(rig.host->criticalFailure());
    TEST_ASSERT_EQUAL_INT32(cf::kNoError, rig.error(0));
    rig.end(false);
    rig.look();
    TEST_ASSERT_FALSE_MESSAGE(rig.host->criticalFailure(), "kept out of RUN");
    rig.end(true);

    // A cycle which ends the run.
    rig.look();
    TEST_ASSERT_FALSE(rig.host->criticalFailure());
    failAndRecoverHere();
    rig.end(false);
    rig.look();
    TEST_ASSERT_FALSE(rig.host->criticalFailure());
    rig.end(true);
    rig.look();
    TEST_ASSERT_FALSE(rig.host->criticalFailure());
    TEST_ASSERT_EQUAL_INT(3, static_cast<int>(guard.begins()));
}

// ---- loading

static void test_a_controller_without_link_refuses_components()
{
    plc::Controller alone(plant().clock, plant().io, plant().watchdog, plant().blocks,
                          plant().config);
    const std::vector<uint8_t> bytes = cp::program().build().bytes;
    const plc::LoadResult result = alone.load(bytes.data(), bytes.size());
    TEST_ASSERT_EQUAL_INT(static_cast<int>(plc::LoadError::kUnknownBlock),
                          static_cast<int>(result.error));
}

struct Refused {
    const char* what;
    std::vector<uint8_t> bytes;
    plc::LoadError error;
};

// Programs that place the components elsewhere, and must all be refused.
static std::vector<Refused> refusedPrograms()
{
    using E = plc::LoadError;
    std::vector<Refused> list;
    pb::ProgramBuilder moved = pb::minimalProgram();
    moved.blocks = {cf::entryOf(cp::pumpSpec(), "pump"), cf::entryOf(cp::levelSpec(), "level")};

    pb::ProgramBuilder builder = moved;
    builder.blocks.push_back(cf::entryOf(cp::pumpSpec(), "absent"));
    list.push_back({"absent component", builder.build().bytes, E::kUnknownBlock});
    builder = moved;
    builder.blocks.push_back(cf::entryOf(cp::guardSpec(), "guard"));
    builder.blocks.back().version = 2;
    list.push_back({"other version", builder.build().bytes, E::kBlockVersion});
    builder = moved;
    builder.blocks.push_back(cf::entryOf(cp::levelSpec(), "guard"));
    list.push_back({"other type", builder.build().bytes, E::kUnknownBlock});
    pb::Binary corrupted = moved.build();
    corrupted.setU8(pb::header::kCrc, static_cast<uint8_t>(corrupted.u8(pb::header::kCrc) ^ 1));
    list.push_back({"wrong CRC", corrupted.bytes, E::kBadCrc});
    std::vector<uint8_t> truncated = moved.build().bytes;
    truncated.pop_back();
    list.push_back({"truncated", truncated, E::kBadSize});
    builder = moved;
    builder.code = {pb::push(0), pb::setPin(15, 0), pb::end()};
    list.push_back({"absent pin", builder.build().bytes, E::kBadOperand});
    // Valid, but far too slow for the period.
    builder = moved;
    builder.blocks.push_back({cp::kCostlyKey, 1, ""});
    builder.code.assign(40, pb::call(2));
    builder.code.push_back(pb::end());
    list.push_back({"too slow", builder.build().bytes, E::kTooSlow});
    return list;
}

// The program tagged 1 still reads and drives its components.
static void expectBindingIntact(int line)
{
    Plant& p = plant();
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    static int round = 0;
    ++round;
    p.level.outputs = {1000 + round, 1};
    p.io.inputs.words[0] = static_cast<int16_t>(2000 + round);
    p.cycle(3);
    p.expect(State::kRun, line);
    UNITY_TEST_ASSERT_EQUAL_INT(1, p.qw(3), at, "program tag");
    UNITY_TEST_ASSERT_EQUAL_INT(1000 + round, p.qw(0), at, "component output");
    UNITY_TEST_ASSERT_EQUAL_INT32(2000 + round, p.pump.lastUpdate().inputs[0], at,
                                  "component input");
}

static void test_a_refused_load_keeps_the_binding()
{
    plant().bootStop();
    for (const Refused& bad : refusedPrograms()) {
        const plc::LoadResult result = plant().load(bad.bytes);
        TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(bad.error),
                                      static_cast<int>(result.error), bad.what);
        plant().plc().requestRun();
        expectBindingIntact(__LINE__);
        plant().plc().requestStop();
        plant().cycle(2);
    }
}

static void test_a_busy_load_keeps_the_binding()
{
    plant().bootRun();
    pb::ProgramBuilder other = pb::minimalProgram();
    other.blocks = {cf::entryOf(cp::pumpSpec(), "pump"), cf::entryOf(cp::levelSpec(), "level")};
    TEST_ASSERT_EQUAL_INT(static_cast<int>(plc::LoadError::kBusy),
                          static_cast<int>(plant().load(other).error));
    expectBindingIntact(__LINE__);
    plant().io.inputs.bits[2] = 1;
    plant().cycle();
    plant().io.inputs.bits[2] = 0;
    EXPECT_PLANT(kFault);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(plc::LoadError::kBusy),
                          static_cast<int>(plant().load(other).error));
    plant().plc().requestAcknowledge();
    plant().cycle();
    plant().plc().requestRun();
    expectBindingIntact(__LINE__);
}

static void test_an_accepted_load_binds_the_new_program()
{
    plant().bootRun();
    plant().plc().requestStop();
    plant().cycle(2);
    // Level moves to instance 0 of a program without pump nor guard.
    const cf::Layout layout = cf::layoutOf(cp::levelSpec());
    pb::ProgramBuilder next = pb::programWith(
        {pb::getPin(layout.out(0), 0), pb::store(pb::kQW, 0), pb::end()});
    next.outputWords = 4;
    next.blocks = {cf::entryOf(cp::levelSpec(), "level")};
    TEST_ASSERT_TRUE(plant().load(next).ok());
    plant().pump.clearLog();
    plant().plc().requestRun();
    plant().level.outputs = {-5, 0};
    plant().cycle(3);
    EXPECT_PLANT(kRun);
    TEST_ASSERT_EQUAL_INT16(-5, plant().qw(0));
    EXPECT_CALLS(plant().pump, 0, 0);
}

static void test_automatic_start_with_components()
{
    plc::ControllerConfig config = ct::autoStartConfig();
    Plant& p = fresh(config);
    TEST_ASSERT_TRUE(p.load(cp::program()).ok());
    p.cycle(4);
    EXPECT_PLANT(kRun);
    TEST_ASSERT_EQUAL_INT16(1234, p.qw(0));
    TEST_ASSERT_TRUE(p.pump.updates() >= 1);
}

// The boot cycle drives no component, although it already ends in RUN.
static void test_the_boot_cycle_drives_no_component()
{
    cf::Spec pump = cp::pumpSpec();
    pump.updatesWhenStopped = true;
    Plant& p = fresh(ct::autoStartConfig(), cp::levelSpec(), pump);
    TEST_ASSERT_TRUE(p.load(cp::program()).ok());
    p.io.inputs.words[0] = 100;
    p.io.inputs.bits[0] = 1;
    p.io.inputs.bits[1] = 1;
    p.scan();
    EXPECT_PLANT(kRun);
    expectSafeScan(__LINE__);
    p.host->serviceAll();
    // Not driven: at rest after begin.
    for (sim::SimComponent* part : {&p.level, &p.pump, &p.guard}) {
        TEST_ASSERT_EQUAL_INT(2, static_cast<int>(part->log.size()));
        TEST_ASSERT_TRUE(part->log[1].call == Call::kSafeState);
    }
    for (int i = 0; i < 3; ++i) {
        p.clock.advanceMs(10);
        p.host->serviceAll();
    }
    EXPECT_CALLS(p.level, 1, 0);
    EXPECT_CALLS(p.guard, 1, 0);
    EXPECT_CALLS(p.pump, 1, 3);
    for (const sim::Record& record : p.pump.log) {
        TEST_ASSERT_FALSE(record.start);
        for (int32_t value : record.inputs) TEST_ASSERT_EQUAL_INT32(0, value);
    }
    // The second cycle starts the run: the command and the inputs go out.
    p.cycle();
    EXPECT_PLANT(kRun);
    TEST_ASSERT_TRUE(p.pump.lastUpdate().start);
    TEST_ASSERT_EQUAL_INT32(100, p.pump.lastUpdate().inputs[0]);
    EXPECT_SAFE_STATES(1, p.pump);
}

// The time between the boot cycle and the next one is not a silence of the cycle.
static void test_a_slow_start_of_the_cycle_is_not_a_silence()
{
    cf::Spec guard = cp::guardSpec();
    guard.commandTimeoutMs = 50;
    Plant& p = fresh(ct::autoStartConfig(), cp::levelSpec(), cp::pumpSpec(), guard);
    TEST_ASSERT_TRUE(p.load(cp::program()).ok());
    p.scan();
    for (int i = 0; i < 100; ++i) {
        p.host->serviceAll();
        p.clock.advanceMs(10);
    }
    p.cycle(3);
    EXPECT_PLANT(kRun);
    TEST_ASSERT_EQUAL_INT32(cf::kNoError, guardError());
    TEST_ASSERT_EQUAL_UINT32(0, p.plc().faultCount());
    EXPECT_SAFE_STATES(1, p.guard);  // after begin only
}

// Not driven yet: what happens to a critical component before the first cycle of the run,
// recovery included, does not count.
static void test_a_failure_recovered_after_the_boot_cycle_is_forgotten()
{
    Plant& p = fresh(ct::autoStartConfig(), cp::levelSpec(), cp::pumpSpec(),
                     watchedGuardSpec());
    TEST_ASSERT_TRUE(p.load(cp::program()).ok());
    p.scan();
    p.guard.beginOk = false;
    p.host->serviceAll();
    p.guard.beginOk = true;
    p.clock.advanceMs(plc::kBeginRetryMs);
    p.host->serviceAll();
    EXPECT_CALLS(p.guard, 2, 0);
    p.scan();
    EXPECT_PLANT(kRun);
    TEST_ASSERT_EQUAL_INT32(1, p.data(0));
    expectRunGoesOn(0, __LINE__);
}

static void test_a_failure_left_at_the_first_run_cycle_of_an_automatic_start()
{
    Plant& p = fresh(ct::autoStartConfig());
    p.guard.beginOk = false;
    TEST_ASSERT_TRUE(p.load(cp::program()).ok());
    p.scan();
    EXPECT_PLANT(kRun);
    p.host->serviceAll();
    p.clock.advanceMs(10);
    p.scan();
    expectCriticalFault(__LINE__);
    TEST_ASSERT_EQUAL_INT32(0, p.data(0));
}

// ---- calls of the cycle, seen by a link that records them

namespace {

struct RecordingLink : plc::ComponentLink {
    fx::FakeResolver resolver;
    plc::Controller* controller = nullptr;
    int binds = 0;
    const plc::Program* bound = nullptr;
    int begins = 0;
    int ends = 0;
    plc::Memory* begun = nullptr;
    const plc::Memory* ended = nullptr;
    bool running = false;
    State stateAtEnd = State::kStarting;
    int32_t speedAtEnd = 0;
    bool critical = false;
    int32_t actual = 0;  // written to the output pin of the component by beginScan

    const plc::BlockType* find(uint32_t typeKey, const char* name,
                               size_t nameLength) const override
    {
        return resolver.find(typeKey, name, nameLength);
    }
    void bind(const plc::Program& program) override
    {
        ++binds;
        bound = &program;
        TEST_ASSERT_TRUE(program.valid());
        TEST_ASSERT_EQUAL_PTR(&fx::kMotor, program.blockType(0));
    }
    void beginScan(plc::Memory& memory) override
    {
        ++begins;
        begun = &memory;
        memory.pins[0][fx::kMotorActual] = actual;
    }
    void endScan(const plc::Memory& memory, bool nowRunning) override
    {
        ++ends;
        ended = &memory;
        running = nowRunning;
        stateAtEnd = controller->state();
        speedAtEnd = memory.pins[0][fx::kMotorSpeed];
    }
    bool criticalFailure() const override { return critical; }
};

struct Recorder {
    FakeClock clock;
    FakeIo io{clock};
    FakeWatchdog watchdog;
    plc::BlockRegistry blocks;
    RecordingLink link;
    std::unique_ptr<plc::Controller> controller;
    std::list<std::vector<uint8_t>> kept;

    explicit Recorder(const plc::ControllerConfig& config = ct::defaultConfig())
    {
        blocks.add(cp::kCostly);
        controller.reset(new plc::Controller(clock, io, watchdog, blocks, config, &link));
        link.controller = controller.get();
    }

    // QW0 = ACTUAL, SPEED = IW0, D0 counts the runs, I0 divides by zero.
    static pb::ProgramBuilder program()
    {
        pb::ProgramBuilder builder = pb::programWith(
            {pb::getPin(fx::kMotorActual, 0), pb::store(pb::kQW, 0), pb::load(pb::kIW, 0),
             pb::setPin(fx::kMotorSpeed, 0), pb::load(pb::kD, 0), pb::push(1),
             pb::ins(pb::op::ADD), pb::store(pb::kD, 0), pb::load(pb::kI, 0), pb::jz(14),
             pb::push(1), pb::push(0), pb::ins(pb::op::DIV), pb::ins(pb::op::DROP),
             pb::end()});
        builder.inputBits = 8;
        builder.inputWords = 1;
        builder.outputWords = 1;
        builder.data = {0};
        builder.blocks = {fx::motorEntry()};
        return builder;
    }

    plc::LoadResult load(const pb::ProgramBuilder& builder)
    {
        kept.push_back(builder.build().bytes);
        return controller->load(kept.back().data(), kept.back().size());
    }

    // One cycle: one endScan, which tells whether the controller ends it in RUN. A fault
    // found by the timing, after it, is told by a second one.
    void scan(int line, int endScans = 1)
    {
        const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
        const int ends = link.ends;
        const int begins = link.begins;
        controller->scan();
        UNITY_TEST_ASSERT_EQUAL_INT(ends + endScans, link.ends, at, "endScan calls");
        UNITY_TEST_ASSERT(link.stateAtEnd == controller->state(), at, "state changed after");
        UNITY_TEST_ASSERT(link.running == (controller->state() == State::kRun), at, "running");
        UNITY_TEST_ASSERT(link.ended == &controller->memory(), at, "memory of endScan");
        if (controller->hasProgram()) {
            UNITY_TEST_ASSERT_EQUAL_INT(begins + 1, link.begins, at, "one beginScan");
            UNITY_TEST_ASSERT(link.begun == &controller->memory(), at, "memory of beginScan");
        } else {
            UNITY_TEST_ASSERT_EQUAL_INT(begins, link.begins, at, "beginScan without program");
        }
    }
};

}  // namespace

static std::unique_ptr<Recorder> recorder() { return std::unique_ptr<Recorder>(new Recorder); }

static void test_calls_without_a_program()
{
    auto r = recorder();
    r->controller->scan();
    TEST_ASSERT_EQUAL_INT(1, r->link.ends);
    for (int i = 0; i < 3; ++i) r->scan(__LINE__);
    TEST_ASSERT_EQUAL_INT(0, r->link.begins);
    TEST_ASSERT_EQUAL_INT(0, r->link.binds);
}

// Automatic start: the first endScan says "not running", whatever the state.
static void test_the_boot_cycle_of_an_automatic_start()
{
    for (bool stop : {false, true}) {
        std::unique_ptr<Recorder> r(new Recorder(ct::autoStartConfig()));
        TEST_ASSERT_TRUE(r->load(Recorder::program()).ok());
        if (stop) r->controller->requestStop();
        r->controller->scan();
        TEST_ASSERT_TRUE(r->controller->state() == (stop ? State::kStop : State::kRun));
        TEST_ASSERT_EQUAL_INT(1, r->link.ends);
        TEST_ASSERT_FALSE_MESSAGE(r->link.running, "boot cycle running");
        for (int i = 0; i < 3; ++i) r->scan(__LINE__);
        TEST_ASSERT_TRUE(r->link.running == !stop);
    }
}

// Nor does a critical failure known at boot stop the boot cycle; the next one faults.
static void test_a_critical_failure_at_an_automatic_start()
{
    std::unique_ptr<Recorder> r(new Recorder(ct::autoStartConfig()));
    TEST_ASSERT_TRUE(r->load(Recorder::program()).ok());
    r->link.critical = true;
    r->controller->scan();
    TEST_ASSERT_TRUE(r->controller->state() == State::kRun);
    TEST_ASSERT_FALSE(r->link.running);
    r->scan(__LINE__);
    TEST_ASSERT_TRUE(r->controller->state() == State::kFault);
    TEST_ASSERT_EQUAL_INT32(0, r->controller->memory().data[0]);
}

static void test_calls_in_every_state()
{
    auto r = recorder();
    TEST_ASSERT_TRUE(r->load(Recorder::program()).ok());
    r->controller->scan();  // STARTING
    TEST_ASSERT_EQUAL_INT(1, r->link.ends);
    TEST_ASSERT_FALSE(r->link.running);
    r->scan(__LINE__);
    r->controller->requestRun();
    r->scan(__LINE__);
    r->scan(__LINE__);
    r->controller->requestStop();
    r->scan(__LINE__);
    r->controller->requestRun();
    r->scan(__LINE__);
    r->io.inputs.bits[0] = 1;
    r->scan(__LINE__);  // fault
    r->scan(__LINE__);
    r->io.inputs.bits[0] = 0;
    r->controller->requestAcknowledge();
    r->scan(__LINE__);
    r->controller->requestRun();
    r->scan(__LINE__);
    r->io.writeUs = 25000;
    r->scan(__LINE__, 2);  // overrun found after the write
    TEST_ASSERT_TRUE(r->controller->state() == State::kFault);
    r->io.writeUs = 0;
    r->controller->requestAcknowledge();
    r->scan(__LINE__);
    r->controller->requestRun();
    r->scan(__LINE__);
    r->io.failReads = FakeIo::kForever;
    for (int i = 0; i < 5; ++i) r->scan(__LINE__);
    TEST_ASSERT_TRUE(r->controller->state() == State::kFault);
}

static void test_beginscan_comes_before_the_program()
{
    auto r = recorder();
    TEST_ASSERT_TRUE(r->load(Recorder::program()).ok());
    r->scan(__LINE__);
    r->controller->requestRun();
    for (int value : {5, -6, 7}) {
        r->link.actual = value;
        r->io.inputs.words[0] = static_cast<int16_t>(value * 10);
        r->scan(__LINE__);
        TEST_ASSERT_EQUAL_INT16(value, r->io.outputs.words[0]);
        TEST_ASSERT_EQUAL_INT32(value * 10, r->link.speedAtEnd);
    }
}

static void test_critical_failure_of_a_link()
{
    auto r = recorder();
    TEST_ASSERT_TRUE(r->load(Recorder::program()).ok());
    r->link.critical = true;
    r->scan(__LINE__);
    r->scan(__LINE__);
    TEST_ASSERT_TRUE(r->controller->state() == State::kStop);
    TEST_ASSERT_EQUAL_UINT32(0, r->controller->faultCount());
    r->controller->requestRun();
    r->scan(__LINE__);
    TEST_ASSERT_TRUE(r->controller->state() == State::kFault);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(plc::FaultCode::kComponentCritical),
                          static_cast<int>(r->controller->fault().code));
    TEST_ASSERT_EQUAL_INT32(0, r->controller->memory().data[0]);
}

static void test_bind_follows_accepted_loads_only()
{
    auto r = recorder();
    pb::ProgramBuilder unknown = Recorder::program();
    unknown.blocks = {fx::motorEntry("other")};
    TEST_ASSERT_FALSE(r->load(unknown).ok());
    TEST_ASSERT_EQUAL_INT(0, r->link.binds);
    TEST_ASSERT_TRUE(r->load(Recorder::program()).ok());
    TEST_ASSERT_EQUAL_INT(1, r->link.binds);
    const plc::Program* first = r->link.bound;

    TEST_ASSERT_FALSE(r->load(unknown).ok());
    pb::ProgramBuilder slow = Recorder::program();
    slow.blocks.push_back({cp::kCostlyKey, 1, ""});
    slow.code.assign(40, pb::call(1));
    slow.code.push_back(pb::end());
    TEST_ASSERT_EQUAL_INT(static_cast<int>(plc::LoadError::kTooSlow),
                          static_cast<int>(r->load(slow).error));
    TEST_ASSERT_FALSE(r->controller->load(nullptr, 10).ok());
    const std::vector<uint8_t> large(40000, 0);
    TEST_ASSERT_FALSE(r->controller->load(large.data(), large.size()).ok());
    r->scan(__LINE__);
    r->controller->requestRun();
    r->scan(__LINE__);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(plc::LoadError::kBusy),
                          static_cast<int>(r->load(Recorder::program()).error));
    TEST_ASSERT_EQUAL_INT(1, r->link.binds);
    TEST_ASSERT_TRUE(first->valid());

    r->controller->requestStop();
    r->scan(__LINE__);
    TEST_ASSERT_TRUE(r->load(Recorder::program()).ok());
    TEST_ASSERT_EQUAL_INT(2, r->link.binds);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_the_program_reads_a_component);
    RUN_TEST(test_the_program_drives_a_component);
    RUN_TEST(test_the_first_cycle_of_a_run_sees_the_components);
    RUN_TEST(test_a_command_from_end_to_end);
    RUN_TEST(test_the_controller_never_calls_a_component);
    RUN_TEST(test_without_a_program);
    RUN_TEST(test_stop_puts_the_components_at_rest);
    RUN_TEST(test_components_are_visible_in_stop);
    RUN_TEST(test_components_are_visible_in_fault);
    RUN_TEST(test_an_execution_fault_puts_the_components_at_rest);
    RUN_TEST(test_a_late_overrun_puts_the_components_at_rest);
    RUN_TEST(test_an_output_failure_puts_the_components_at_rest);
    RUN_TEST(test_a_controller_that_stops_cycling);
    RUN_TEST(test_a_stall_of_exactly_the_timeout_is_accepted);
    RUN_TEST(test_a_stall_faults_a_critical_component);
    RUN_TEST(test_a_stall_which_ends_with_a_stop);
    RUN_TEST(test_a_long_stall_blames_no_live_service);
    RUN_TEST(test_a_fault_rests_every_component_before_any_update);
    RUN_TEST(test_a_critical_failure_faults_before_the_program);
    RUN_TEST(test_every_kind_of_critical_failure);
    RUN_TEST(test_a_critical_component_not_yet_ready);
    RUN_TEST(test_a_critical_failure_in_stop_blocks_the_run);
    RUN_TEST(test_acknowledge_while_the_failure_remains);
    RUN_TEST(test_recovery_of_a_critical_component);
    RUN_TEST(test_a_failure_of_another_component_is_not_a_fault);
    RUN_TEST(test_an_unused_critical_component);
    RUN_TEST(test_an_unused_critical_component_that_never_starts);
    RUN_TEST(test_a_stop_in_the_same_cycle_as_a_critical_failure);
    RUN_TEST(test_the_first_fault_is_kept);
    RUN_TEST(test_a_failure_recovered_in_run_faults);
    RUN_TEST(test_a_begin_failure_recovered_in_run_faults);
    RUN_TEST(test_a_recovered_failure_of_an_unused_critical_component_faults);
    RUN_TEST(test_a_recovered_failure_of_another_component_is_not_a_fault);
    RUN_TEST(test_a_failure_recovered_in_stop_is_forgotten);
    RUN_TEST(test_a_failure_recovered_between_stop_and_run_is_forgotten);
    RUN_TEST(test_a_failure_recovered_before_the_stop_cycle_is_forgotten);
    RUN_TEST(test_a_failure_recovered_after_the_first_run_cycle_faults);
    RUN_TEST(test_recovered_failures_and_the_acknowledge);
    RUN_TEST(test_a_failure_during_the_cycle_which_starts_or_ends_a_run);
    RUN_TEST(test_a_controller_without_link_refuses_components);
    RUN_TEST(test_a_refused_load_keeps_the_binding);
    RUN_TEST(test_a_busy_load_keeps_the_binding);
    RUN_TEST(test_an_accepted_load_binds_the_new_program);
    RUN_TEST(test_automatic_start_with_components);
    RUN_TEST(test_the_boot_cycle_drives_no_component);
    RUN_TEST(test_a_slow_start_of_the_cycle_is_not_a_silence);
    RUN_TEST(test_a_failure_recovered_after_the_boot_cycle_is_forgotten);
    RUN_TEST(test_a_failure_left_at_the_first_run_cycle_of_an_automatic_start);
    RUN_TEST(test_the_boot_cycle_of_an_automatic_start);
    RUN_TEST(test_a_critical_failure_at_an_automatic_start);
    RUN_TEST(test_calls_without_a_program);
    RUN_TEST(test_calls_in_every_state);
    RUN_TEST(test_beginscan_comes_before_the_program);
    RUN_TEST(test_critical_failure_of_a_link);
    RUN_TEST(test_bind_follows_accepted_loads_only);
    return UNITY_END();
}
