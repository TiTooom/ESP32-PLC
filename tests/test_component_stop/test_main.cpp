// ComponentHost when the program does not drive a component: start of the board, stop,
// safeState, updatesWhenStopped, components outside the program, rest first in serviceAll.
#include <plc/component_host.h>
#include <unity.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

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

static Spec motor(bool updatesWhenStopped = false, uint32_t periodMs = 10)
{
    Spec spec = cf::motorSpec();
    spec.updatesWhenStopped = updatesWhenStopped;
    spec.periodMs = periodMs;
    return spec;
}

static SimComponent& bound(const Spec& spec)
{
    SimComponent& part = rig().add("m", spec);
    part.outputs = {5, 6};
    rig().bind();
    return part;
}

// Inputs the program leaves in the pins.
static void drive(int32_t speed, bool execute = false)
{
    rig().input(0, 0, speed);
    rig().input(0, 1, 1);
    rig().execute(0, execute);
}

// A running, prepared and updated motor.
static SimComponent& running(const Spec& spec)
{
    SimComponent& part = bound(spec);
    drive(100);
    rig().scan(true);
    rig().ready();
    part.clearLog();
    return part;
}

static void expectIdleInputs(const sim::Record& record, int line)
{
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT(record.call == Call::kUpdate, at, "an update expected");
    UNITY_TEST_ASSERT(!record.start, at, "start while stopped");
    for (int32_t value : record.inputs) {
        UNITY_TEST_ASSERT_EQUAL_INT32(0, value, at, "inputs must be zero while stopped");
    }
}

// ---- start of the board

static void test_safe_state_right_after_the_first_begin()
{
    SimComponent& part = bound(motor());
    rig().service();
    TEST_ASSERT_EQUAL_INT(2, static_cast<int>(part.log.size()));
    TEST_ASSERT_TRUE(part.log[0].call == Call::kBegin);
    TEST_ASSERT_TRUE(part.log[1].call == Call::kSafeState);
}

static void test_safe_state_after_begin_with_a_stop_cycle()
{
    SimComponent& part = bound(motor());
    rig().scan(false);
    rig().service();
    EXPECT_SAFE_STATES(1, part);
    for (int i = 0; i < 100; ++i) {
        rig().scan(false);
        rig().step();
    }
    EXPECT_CALLS(part, 1, 0);
    EXPECT_SAFE_STATES(1, part);
}

static void test_safe_state_after_a_late_begin()
{
    SimComponent& part = bound(motor());
    part.beginOk = false;
    for (int i = 0; i < 5; ++i) rig().serviceAfter(1000);
    part.beginOk = true;
    part.clearLog();
    rig().serviceAfter(1000);
    TEST_ASSERT_EQUAL_INT(2, static_cast<int>(part.log.size()));
    TEST_ASSERT_TRUE(part.log[1].call == Call::kSafeState);
}

static void test_updates_when_stopped_before_any_run()
{
    SimComponent& part = bound(motor(true));
    drive(100, true);
    rig().service();
    for (int i = 0; i < 10; ++i) rig().step();
    EXPECT_CALLS(part, 1, 10);
    EXPECT_SAFE_STATES(1, part);
    for (size_t i = 2; i < part.log.size(); ++i) expectIdleInputs(part.log[i], __LINE__);
    rig().scan(false);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    TEST_ASSERT_EQUAL_INT32(5, rig().out(0, 0));
    EXPECT_COMMAND(rig(), 0, 0, 0);
}

// ---- stop

static void test_leaving_run_calls_safe_state_once()
{
    SimComponent& part = running(motor(false, 5000));
    rig().scan(false);
    rig().service();  // at once, not at the next period
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(part.log.size()));
    TEST_ASSERT_TRUE(part.log[0].call == Call::kSafeState);
    for (int i = 0; i < 20; ++i) {
        rig().scan(false);
        rig().serviceAfter(i % 2 == 0 ? 1 : 5000);
    }
    EXPECT_SAFE_STATES(1, part);
    EXPECT_CALLS(part, 0, 0);
}

static void test_stopped_component_is_not_updated_even_without_cycles()
{
    SimComponent& part = running(motor());
    rig().scan(false);
    for (int i = 0; i < 50; ++i) rig().step();
    EXPECT_SAFE_STATES(1, part);
    EXPECT_CALLS(part, 0, 0);
}

static void test_outputs_stay_visible_when_stopped()
{
    running(motor());
    rig().scan(false);
    rig().step();
    rig().scan(false);
    TEST_ASSERT_EQUAL_INT32(5, rig().out(0, 0));
    TEST_ASSERT_EQUAL_INT32(6, rig().out(0, 1));
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
}

static void test_updates_when_stopped_after_safe_state_with_zero_inputs()
{
    SimComponent& part = running(motor(true));
    drive(30000, true);  // left in the pins by the stopped program
    rig().scan(false);
    for (int i = 0; i < 10; ++i) rig().step();
    EXPECT_SAFE_STATES(1, part);
    EXPECT_CALLS(part, 0, 10);
    TEST_ASSERT_TRUE_MESSAGE(part.log[0].call == Call::kSafeState,
                             "safeState before the next update");
    for (size_t i = 1; i < part.log.size(); ++i) expectIdleInputs(part.log[i], __LINE__);
    part.outputs = {8, 9};
    rig().step();
    rig().scan(false);
    TEST_ASSERT_EQUAL_INT32(8, rig().out(0, 0));
}

static void test_a_run_resumes_with_new_inputs()
{
    for (bool updates : {false, true}) {
        setUp();
        SimComponent& part = running(motor(updates));
        rig().scan(false);
        rig().step();
        drive(321);
        rig().scan(true);
        part.clearLog();
        rig().step();
        EXPECT_CALLS(part, 0, 1);
        EXPECT_SAFE_STATES(0, part);
        TEST_ASSERT_EQUAL_INT32(321, part.lastUpdate().inputs[0]);
        TEST_ASSERT_EQUAL_INT32(1, part.lastUpdate().inputs[1]);
    }
}

static void test_every_exit_from_run_calls_safe_state()
{
    SimComponent& part = running(motor());
    for (int round = 1; round <= 6; ++round) {
        rig().scan(false);
        rig().step();
        EXPECT_SAFE_STATES(round, part);
        rig().scan(true);
        rig().step();
        EXPECT_SAFE_STATES(round, part);
        TEST_ASSERT_EQUAL_INT(round, static_cast<int>(part.updates()));
    }
}

// A stop and a new run between two service calls must not go unnoticed.
static void test_a_short_stop_is_seen()
{
    for (bool updates : {false, true}) {
        setUp();
        SimComponent& part = running(motor(updates));
        rig().scan(false);
        drive(55);
        rig().enterRun();
        drive(55);
        rig().scan(true);
        rig().step();
        EXPECT_SAFE_STATES(1, part);
        TEST_ASSERT_TRUE_MESSAGE(part.log[0].call == Call::kSafeState,
                                 "safeState before any update of the new run");
        for (int i = 0; i < 3; ++i) {
            rig().scan(true);
            rig().step();
        }
        EXPECT_SAFE_STATES(1, part);
        TEST_ASSERT_TRUE(part.updates() >= 3);
        TEST_ASSERT_EQUAL_INT32(55, part.lastUpdate().inputs[0]);
    }
}

static void test_several_short_stops_between_two_services()
{
    SimComponent& part = running(motor(false, 100));
    for (int i = 0; i < 5; ++i) {
        rig().scan(false);
        rig().scan(true);
    }
    rig().service();
    rig().service();
    EXPECT_SAFE_STATES(1, part);
    // Same, ending in STOP.
    part.clearLog();
    rig().scan(false);
    rig().scan(true);
    rig().scan(false);
    rig().service();
    rig().service();
    EXPECT_SAFE_STATES(1, part);
}

static void test_a_run_the_service_never_saw()
{
    SimComponent& part = bound(motor());
    rig().service();
    part.clearLog();
    rig().scan(true);
    rig().scan(false);
    rig().step();
    // Either way is safe: the component must end at rest and never be updated.
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(part.updates()));
    TEST_ASSERT_TRUE(part.safeStates() <= 1);
}

static void test_stop_during_a_call()
{
    SimComponent& part = running(motor());
    part.onUpdate = [](const int32_t*, int32_t*, bool) { rig().scan(false); };
    rig().step();
    part.onUpdate = nullptr;
    part.clearLog();
    rig().service();
    EXPECT_SAFE_STATES(1, part);
    rig().step();
    EXPECT_CALLS(part, 0, 0);
}

// ---- failures while stopped

static void test_a_failure_while_stopped()
{
    SimComponent& part = running(motor(true));
    rig().scan(false);
    rig().step();
    part.clearLog();
    part.next = {Status::kError};
    rig().step();
    EXPECT_SAFE_STATES(1, part);
    rig().scan(false);
    EXPECT_STATUS(rig(), 0, 0, cf::kUpdateFailed);
    part.clearLog();
    rig().serviceAfter(1000);
    EXPECT_CALLS(part, 1, 0);
    TEST_ASSERT_TRUE_MESSAGE(part.safeStates() == 1, "prepared again while stopped: at rest");
    TEST_ASSERT_TRUE(part.log[0].call == Call::kBegin);
    rig().step();
    EXPECT_CALLS(part, 1, 1);
}

static void test_a_failed_component_leaving_run_gets_no_update()
{
    SimComponent& part = running(motor());
    part.next = {Status::kError};
    rig().step();
    part.beginOk = false;
    rig().scan(false);
    part.clearLog();
    for (int i = 0; i < 3; ++i) rig().serviceAfter(1000);
    EXPECT_CALLS(part, 3, 0);
    rig().scan(false);
    EXPECT_STATUS(rig(), 0, 0, cf::kBeginFailed);
}

// A component that does not update when stopped recovers all the same.
static void test_the_error_clears_while_stopped()
{
    SimComponent& part = running(motor());
    part.next = {Status::kError};
    rig().step();
    rig().scan(false);
    rig().serviceAfter(1000);
    rig().scan(false);
    EXPECT_STATUS(rig(), 0, 0, cf::kNoError);
    EXPECT_CALLS(part, 1, 1);
}

// ---- components outside the program

static void test_an_unused_component_is_not_driven()
{
    SimComponent& used = rig().add("used", motor());
    SimComponent& idle = rig().add("idle", motor());
    SimComponent& watcher = rig().add("watcher", motor(true));
    rig().bind({0});
    for (auto& pins : rig().memory->pins) {
        for (int32_t& pin : pins) pin = 1;
    }
    for (int i = 0; i < 10; ++i) {
        rig().scan(true);
        rig().clock.advanceMs(10);
        rig().host->serviceAll();
    }
    TEST_ASSERT_TRUE(used.updates() >= 8);
    EXPECT_CALLS(idle, 1, 0);
    EXPECT_SAFE_STATES(1, idle);
    TEST_ASSERT_TRUE(watcher.updates() >= 8);
    for (const sim::Record& record : watcher.log) {
        if (record.call == Call::kUpdate) expectIdleInputs(record, __LINE__);
    }
}

static void test_a_component_left_out_by_a_new_program()
{
    SimComponent& part = running(motor());
    rig().scan(false);
    rig().bind({});
    for (int i = 0; i < 10; ++i) {
        rig().scan(true);
        rig().step();
    }
    EXPECT_CALLS(part, 0, 0);
    EXPECT_SAFE_STATES(1, part);
}

// ---- serviceAll: rest comes first

// Order of the calls of all the components.
struct Step {
    size_t part;
    Call call;
};
static std::vector<Step> order;

static void record(size_t index)
{
    SimComponent& part = rig().part(index);
    part.onBegin = [index] { order.push_back({index, Call::kBegin}); };
    part.onUpdate = [index](const int32_t*, int32_t*, bool) {
        order.push_back({index, Call::kUpdate});
    };
    part.onSafeState = [index] { order.push_back({index, Call::kSafeState}); };
}

// Every safeState of `rest`, once each, before the first begin or update of anyone.
static void expectRestFirst(const std::vector<size_t>& rest, size_t otherCalls, int line)
{
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(rest.size() + otherCalls),
                                static_cast<int>(order.size()), at, "number of calls");
    std::vector<int> seen(rig().parts.size(), 0);
    for (size_t i = 0; i < rest.size(); ++i) {
        UNITY_TEST_ASSERT(order[i].call == Call::kSafeState, at,
                          "a begin or update before the last safeState");
        ++seen[order[i].part];
    }
    for (size_t index : rest) {
        UNITY_TEST_ASSERT_EQUAL_INT(1, seen[index], at, "one safeState each");
    }
    for (size_t i = rest.size(); i < order.size(); ++i) {
        UNITY_TEST_ASSERT(order[i].call != Call::kSafeState, at, "a safeState repeated");
    }
}

// `count` motors, prepared and updated in a run.
static void runningMotors(size_t count, const std::function<void(size_t, Spec&)>& set)
{
    order.clear();
    for (size_t i = 0; i < count; ++i) {
        Spec spec = motor();
        set(i, spec);
        rig().add("m" + std::to_string(i), spec);
        record(i);
    }
    rig().bind();
    rig().scan(true);
    rig().host->serviceAll();
    rig().clock.advanceMs(10);
    rig().scan(true);
    rig().host->serviceAll();
    for (size_t i = 0; i < count; ++i) EXPECT_CALLS(rig().part(i), 1, 1);
    order.clear();
}

static void test_all_leave_run_before_any_update()
{
    runningMotors(4, [](size_t i, Spec& spec) { spec.updatesWhenStopped = i % 2 == 0; });
    rig().clock.advanceMs(10);
    rig().scan(false);
    const uint32_t now = rig().clock.FakeClock::nowMs();
    rig().part(0).updateUs = 90000;
    rig().host->serviceAll();
    expectRestFirst({0, 1, 2, 3}, 2, __LINE__);
    for (size_t i = 0; i < 4; ++i) {
        const SimComponent& part = rig().part(i);
        const int at = part.indexOf(Call::kSafeState);
        TEST_ASSERT_TRUE(at >= 0);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(now, part.log[static_cast<size_t>(at)].atMs,
                                         "delayed by the call of another component");
    }
    // And nothing more afterwards.
    order.clear();
    rig().part(0).updateUs = 0;
    rig().clock.advanceMs(10);
    rig().host->serviceAll();
    expectRestFirst({}, 2, __LINE__);
}

static void test_a_slow_begin_does_not_delay_the_rest_of_the_others()
{
    runningMotors(16, [](size_t, Spec&) {});
    // The first one fails, then is prepared again while the others leave run.
    rig().part(0).next = {Status::kError};
    rig().clock.advanceMs(10);
    rig().scan(true);
    rig().host->serviceAll();
    rig().part(0).beginUs = 90000;
    rig().clock.advanceMs(1000);
    rig().scan(false);
    order.clear();
    rig().host->serviceAll();
    std::vector<size_t> others;
    for (size_t i = 1; i < 16; ++i) others.push_back(i);
    // Whether the unprepared one is put at rest before its begin is left free; after a
    // successful begin out of run it is.
    size_t begin = 0;
    while (begin < order.size() && order[begin].call != Call::kBegin) ++begin;
    TEST_ASSERT_TRUE_MESSAGE(begin < order.size(), "no begin");
    std::vector<int> rested(16, 0);
    for (size_t i = 0; i < begin; ++i) {
        TEST_ASSERT_TRUE(order[i].call == Call::kSafeState);
        ++rested[order[i].part];
    }
    for (size_t i : others) TEST_ASSERT_EQUAL_INT_MESSAGE(1, rested[i], "not at rest before");
    TEST_ASSERT_TRUE(order.back().call == Call::kSafeState);
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(order.back().part));
    for (size_t i : others) EXPECT_SAFE_STATES(1, rig().part(i));
}

static void test_silent_components_rest_before_the_first_update()
{
    // The first one has no watch: it is updated in the same pass.
    runningMotors(4, [](size_t i, Spec& spec) { spec.commandTimeoutMs = i == 0 ? 0 : 50; });
    rig().part(0).updateUs = 90000;
    rig().clock.advanceMs(51);
    const uint32_t now = rig().clock.FakeClock::nowMs();
    rig().host->serviceAll();
    expectRestFirst({1, 2, 3}, 1, __LINE__);
    for (size_t i = 1; i < 4; ++i) {
        TEST_ASSERT_EQUAL_UINT32(now, rig().part(i).log.back().atMs);
        EXPECT_CALLS(rig().part(i), 1, 1);
    }
    order.clear();
    rig().part(0).updateUs = 0;
    rig().clock.advanceMs(10);
    rig().host->serviceAll();
    expectRestFirst({}, 1, __LINE__);
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    for (size_t i = 1; i < 4; ++i) EXPECT_STATUS(rig(), i, 0, cf::kNoCommand);
}

static void test_exits_and_silences_together()
{
    // All three left run and came back between two passes; 1 is also silent since.
    runningMotors(3, [](size_t i, Spec& spec) {
        spec.commandTimeoutMs = i == 1 ? 50 : 0;
        spec.updatesWhenStopped = true;
    });
    rig().scan(false);
    rig().enterRun();
    rig().clock.advanceMs(60);
    rig().host->serviceAll();
    // One safeState each; 0 and 2 are then updated.
    expectRestFirst({0, 1, 2}, 2, __LINE__);
}

static void test_a_cycle_during_the_pass_is_not_missed()
{
    runningMotors(3, [](size_t, Spec&) {});
    SimComponent& first = rig().part(0);
    first.onUpdate = [](const int32_t*, int32_t*, bool) {
        order.push_back({0, Call::kUpdate});
        rig().scan(false);  // the other core, during the call
    };
    rig().clock.advanceMs(10);
    rig().host->serviceAll();
    first.onUpdate = nullptr;
    // The others were not yet served: at rest, and never updated with old orders.
    for (size_t i = 1; i < 3; ++i) {
        EXPECT_SAFE_STATES(1, rig().part(i));
        EXPECT_CALLS(rig().part(i), 1, 1);
    }
    rig().host->serviceAll();
    EXPECT_SAFE_STATES(1, first);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_safe_state_right_after_the_first_begin);
    RUN_TEST(test_safe_state_after_begin_with_a_stop_cycle);
    RUN_TEST(test_safe_state_after_a_late_begin);
    RUN_TEST(test_updates_when_stopped_before_any_run);
    RUN_TEST(test_leaving_run_calls_safe_state_once);
    RUN_TEST(test_stopped_component_is_not_updated_even_without_cycles);
    RUN_TEST(test_outputs_stay_visible_when_stopped);
    RUN_TEST(test_updates_when_stopped_after_safe_state_with_zero_inputs);
    RUN_TEST(test_a_run_resumes_with_new_inputs);
    RUN_TEST(test_every_exit_from_run_calls_safe_state);
    RUN_TEST(test_a_short_stop_is_seen);
    RUN_TEST(test_several_short_stops_between_two_services);
    RUN_TEST(test_a_run_the_service_never_saw);
    RUN_TEST(test_stop_during_a_call);
    RUN_TEST(test_a_failure_while_stopped);
    RUN_TEST(test_a_failed_component_leaving_run_gets_no_update);
    RUN_TEST(test_the_error_clears_while_stopped);
    RUN_TEST(test_an_unused_component_is_not_driven);
    RUN_TEST(test_a_component_left_out_by_a_new_program);
    RUN_TEST(test_all_leave_run_before_any_update);
    RUN_TEST(test_a_slow_begin_does_not_delay_the_rest_of_the_others);
    RUN_TEST(test_silent_components_rest_before_the_first_update);
    RUN_TEST(test_exits_and_silences_together);
    RUN_TEST(test_a_cycle_during_the_pass_is_not_missed);
    return UNITY_END();
}
