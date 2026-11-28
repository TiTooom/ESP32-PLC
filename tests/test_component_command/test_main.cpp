// ComponentHost commands: rising edge of execute, busy and done, ignored and abandoned
// commands, and the races between the cycle and the service.
#include <plc/component_host.h>
#include <unity.h>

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

static Spec motor(uint32_t periodMs = 10, uint32_t maxCallMs = 0)
{
    Spec spec = cf::motorSpec();
    spec.periodMs = periodMs;
    spec.maxCallMs = maxCallMs;
    return spec;
}

// Running, prepared and updated, execute low.
static SimComponent& running(const Spec& spec = motor())
{
    SimComponent& part = rig().add("m", spec);
    rig().bind();
    rig().scan(true);
    rig().ready();
    rig().scan(true);
    part.clearLog();
    return part;
}

static void cycle(bool execute)
{
    rig().execute(0, execute);
    rig().scan(true);
}

// A rising edge, execute left high.
static void edge()
{
    cycle(false);
    cycle(true);
}

static int startCount() { return static_cast<int>(rig().part(0).starts()); }

// The next cycle, which keeps the pins as they are.
static void expectStatus(int32_t busy, int32_t done, int line)
{
    rig().scan(true);
    UNITY_TEST_ASSERT_EQUAL_INT32(busy, rig().busy(0), static_cast<UNITY_LINE_TYPE>(line), "busy");
    UNITY_TEST_ASSERT_EQUAL_INT32(done, rig().done(0), static_cast<UNITY_LINE_TYPE>(line), "done");
}
#define STATUS(busy, done) expectStatus((busy), (done), __LINE__)

// ---- one command

static void test_an_edge_starts_once()
{
    SimComponent& part = running();
    part.status = Status::kBusy;
    rig().input(0, 0, 1234);
    edge();
    TEST_ASSERT_TRUE_MESSAGE(part.log.empty(), "the cycle calls nothing");
    rig().step();
    TEST_ASSERT_TRUE(part.lastUpdate().start);
    TEST_ASSERT_EQUAL_INT32(1234, part.lastUpdate().inputs[0]);
    TEST_ASSERT_EQUAL_INT(2, static_cast<int>(part.lastUpdate().inputs.size()));
    for (int i = 0; i < 10; ++i) {
        STATUS(1, 0);
        rig().step();
        TEST_ASSERT_FALSE(part.lastUpdate().start);
    }
    TEST_ASSERT_EQUAL_INT(1, startCount());
}

static void test_busy_then_done()
{
    SimComponent& part = running();
    part.next = {Status::kBusy, Status::kBusy, Status::kOk};
    part.status = Status::kOk;
    edge();
    rig().step();
    STATUS(1, 0);
    rig().step();
    STATUS(1, 0);
    rig().step();
    STATUS(0, 1);
    TEST_ASSERT_EQUAL_INT(1, startCount());
}

static void test_done_at_the_start_call()
{
    running();
    edge();
    rig().step();
    STATUS(0, 1);
}

// Idle updates change neither done nor busy, whatever they return.
static void test_done_stays_until_the_next_command()
{
    SimComponent& part = running();
    edge();
    rig().step();
    for (int i = 0; i < 20; ++i) {
        part.status = i % 2 == 0 ? Status::kBusy : Status::kOk;
        rig().execute(0, i < 5);  // falling edge: nothing
        rig().step();
        STATUS(0, 1);
    }
    TEST_ASSERT_EQUAL_INT(1, startCount());
}

static void test_idle_updates_never_report_a_command()
{
    SimComponent& part = running();
    for (Status status : {Status::kOk, Status::kBusy, Status::kOk}) {
        part.status = status;
        rig().step();
        STATUS(0, 0);
        EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    }
    TEST_ASSERT_EQUAL_INT(0, startCount());
}

static void test_execute_high_does_not_repeat()
{
    running();
    edge();
    for (int i = 0; i < 20; ++i) {
        rig().step();
        cycle(true);
    }
    TEST_ASSERT_EQUAL_INT(1, startCount());
}

static void test_execute_high_in_the_first_cycle_of_a_run()
{
    SimComponent& part = running();
    rig().scan(false);
    rig().step();
    part.clearLog();
    rig().memory->reset(*rig().program);
    cycle(true);
    rig().step();
    TEST_ASSERT_EQUAL_INT(1, startCount());
}

static void test_new_command_after_done()
{
    SimComponent& part = running();
    for (int i = 1; i <= 600; ++i) {
        edge();
        EXPECT_COMMAND(rig(), 0, 0, i == 1 ? 0 : 1);  // the cycle of the edge: previous state
        rig().step();
        STATUS(0, 1);
        TEST_ASSERT_EQUAL_INT(i, startCount());
    }
    TEST_ASSERT_EQUAL_INT(600, static_cast<int>(part.updates()));
}

// ---- between the edge and the start

// Without this, the program would take the done of the previous command for the new one.
static void test_done_clears_as_soon_as_a_new_command_is_asked()
{
    running(motor(1000));
    edge();
    rig().step();
    STATUS(0, 1);
    edge();
    STATUS(1, 0);
    rig().service();  // not due yet
    STATUS(1, 0);
    rig().serviceAfter(999);
    STATUS(1, 0);
    TEST_ASSERT_EQUAL_INT(1, startCount());
    rig().serviceAfter(1);
    STATUS(0, 1);
    TEST_ASSERT_EQUAL_INT(2, startCount());
}

static void test_a_component_slower_than_the_cycle()
{
    SimComponent& part = running(motor(500));
    part.status = Status::kBusy;
    edge();
    for (int i = 0; i < 49; ++i) {
        rig().clock.advanceMs(10);
        cycle(i % 3 == 0);  // more edges while the command waits
        EXPECT_COMMAND(rig(), 0, 1, 0);
        rig().service();
    }
    TEST_ASSERT_EQUAL_INT(0, startCount());
    rig().serviceAfter(10);
    TEST_ASSERT_EQUAL_INT(1, startCount());
    for (int i = 0; i < 49; ++i) {
        rig().clock.advanceMs(10);
        cycle(i % 3 == 0);
        rig().service();
    }
    part.status = Status::kOk;
    rig().serviceAfter(10);
    STATUS(0, 1);
    for (int i = 0; i < 5; ++i) rig().serviceAfter(500);
    STATUS(0, 1);
    TEST_ASSERT_EQUAL_INT(1, startCount());
}

static void test_a_component_faster_than_the_cycle()
{
    SimComponent& part = running(motor(1));
    part.next = {Status::kBusy, Status::kBusy, Status::kOk};
    edge();
    for (int i = 0; i < 100; ++i) rig().serviceAfter(1);
    TEST_ASSERT_EQUAL_INT(1, startCount());
    for (int i = 0; i < 5; ++i) STATUS(0, 1);
    for (int i = 0; i < 100; ++i) rig().serviceAfter(1);
    TEST_ASSERT_EQUAL_INT(1, startCount());
}

static void test_edges_before_the_service_start_once()
{
    running();
    for (int i = 0; i < 10; ++i) edge();
    rig().step();
    TEST_ASSERT_EQUAL_INT(1, startCount());
    for (int i = 0; i < 10; ++i) rig().step();
    TEST_ASSERT_EQUAL_INT(1, startCount());
    STATUS(0, 1);
}

// ---- edges during a command

static void test_an_edge_during_busy_is_ignored_for_good()
{
    SimComponent& part = running();
    part.status = Status::kBusy;
    edge();
    rig().step();
    edge();
    EXPECT_COMMAND(rig(), 0, 1, 0);
    rig().step();
    edge();
    part.status = Status::kOk;
    rig().step();
    for (int i = 0; i < 10; ++i) {
        cycle(true);
        rig().step();
    }
    TEST_ASSERT_EQUAL_INT(1, startCount());
    STATUS(0, 1);
}

// The command ends after the cycle has read busy; the program raises execute in that same
// cycle: it did so during busy.
static void test_edge_and_result_in_the_same_interval()
{
    SimComponent& part = running();
    part.status = Status::kBusy;
    edge();
    rig().step();
    cycle(false);
    rig().look();
    EXPECT_COMMAND(rig(), 0, 1, 0);
    part.status = Status::kOk;
    rig().step();  // the command ends here
    rig().execute(0, true);
    rig().end(true);
    STATUS(0, 1);
    rig().step();
    cycle(true);
    rig().step();
    TEST_ASSERT_EQUAL_INT(1, startCount());
    STATUS(0, 1);
}

// The same result read by the cycle before it raises execute: a new command.
static void test_edge_in_the_cycle_that_sees_done()
{
    SimComponent& part = running();
    part.status = Status::kBusy;
    edge();
    rig().step();
    cycle(false);
    part.status = Status::kOk;
    rig().step();
    cycle(true);  // reads done, then raises execute
    EXPECT_COMMAND(rig(), 0, 0, 1);
    STATUS(1, 0);
    rig().step();
    TEST_ASSERT_EQUAL_INT(2, startCount());
}

// The cycle posts an edge while an idle update is running: that call knows nothing of it.
static void test_an_edge_during_an_idle_update()
{
    SimComponent& part = running();
    edge();
    rig().step();
    STATUS(0, 1);
    cycle(false);
    part.onUpdate = [](const int32_t*, int32_t*, bool start) {
        TEST_ASSERT_FALSE(start);
        cycle(true);
    };
    rig().step();
    part.onUpdate = nullptr;
    STATUS(1, 0);
    TEST_ASSERT_EQUAL_INT(1, startCount());
    rig().step();
    TEST_ASSERT_TRUE(part.lastUpdate().start);
    TEST_ASSERT_EQUAL_INT(2, startCount());
    STATUS(0, 1);
}

static void test_edges_during_the_start_call()
{
    SimComponent& part = running();
    edge();
    part.onUpdate = [](const int32_t*, int32_t*, bool) {
        for (int i = 0; i < 3; ++i) edge();
        EXPECT_COMMAND(rig(), 0, 1, 0);
    };
    rig().step();
    part.onUpdate = nullptr;
    STATUS(0, 1);
    rig().step();
    rig().step();
    TEST_ASSERT_EQUAL_INT(1, startCount());
}

// ---- failures

static void expectCommandFailure(SimComponent& part, int32_t code, int line)
{
    rig().scan(true);
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT_EQUAL_INT32(0, rig().busy(0), at, "busy");
    UNITY_TEST_ASSERT_EQUAL_INT32(0, rig().done(0), at, "done");
    UNITY_TEST_ASSERT_EQUAL_INT32(0, rig().valid(0), at, "valid");
    UNITY_TEST_ASSERT_EQUAL_INT32(code, rig().error(0), at, "error");
    // Prepared again: the command is gone, even with execute still high.
    part.status = Status::kOk;
    part.updateUs = 0;
    rig().serviceAfter(1000);
    for (int i = 0; i < 5; ++i) {
        rig().scan(true);
        rig().step();
    }
    rig().scan(true);
    UNITY_TEST_ASSERT_EQUAL_INT(1, startCount(), at, "restarted");
    UNITY_TEST_ASSERT_EQUAL_INT32(0, rig().done(0), at, "done after recovery");
    UNITY_TEST_ASSERT_EQUAL_INT32(0, rig().busy(0), at, "busy after recovery");
    UNITY_TEST_ASSERT_EQUAL_INT32(1, rig().valid(0), at, "valid after recovery");
    edge();
    rig().step();
    rig().scan(true);
    UNITY_TEST_ASSERT_EQUAL_INT(2, startCount(), at, "new command");
    UNITY_TEST_ASSERT_EQUAL_INT32(1, rig().done(0), at, "done of the new command");
}

static void test_the_start_call_fails()
{
    SimComponent& part = running();
    part.next = {Status::kError};
    edge();
    rig().step();
    expectCommandFailure(part, cf::kUpdateFailed, __LINE__);
}

static void test_a_command_fails_later()
{
    SimComponent& part = running();
    part.next = {Status::kBusy, Status::kBusy, Status::kError};
    edge();
    for (int i = 0; i < 3; ++i) rig().step();
    expectCommandFailure(part, cf::kUpdateFailed, __LINE__);
}

static void test_the_start_call_is_too_long()
{
    SimComponent& part = running(motor(10, 5));
    part.updateUs = 6000;
    edge();
    rig().step();
    expectCommandFailure(part, cf::kTimeout, __LINE__);
}

static void test_a_command_call_is_too_long()
{
    SimComponent& part = running(motor(10, 5));
    part.status = Status::kBusy;
    edge();
    rig().step();
    part.updateUs = 6000;
    part.status = Status::kOk;
    rig().step();
    expectCommandFailure(part, cf::kTimeout, __LINE__);
}

static void test_a_failure_after_done_clears_done()
{
    SimComponent& part = running();
    edge();
    rig().step();
    STATUS(0, 1);
    part.next = {Status::kError};
    rig().step();
    STATUS(0, 0);
}

// ---- component not ready

// A command asked while the component cannot take it is lost, not kept for later.
static void expectDropped(SimComponent& part, int line)
{
    for (int i = 0; i < 10; ++i) {
        rig().scan(true);
        rig().step();
    }
    rig().scan(true);
    UNITY_TEST_ASSERT_EQUAL_INT(0, static_cast<int>(part.starts()),
                                static_cast<UNITY_LINE_TYPE>(line), "started late");
    UNITY_TEST_ASSERT_EQUAL_INT32(0, rig().busy(0), static_cast<UNITY_LINE_TYPE>(line), "busy");
    UNITY_TEST_ASSERT_EQUAL_INT32(0, rig().done(0), static_cast<UNITY_LINE_TYPE>(line), "done");
}

static void test_edge_before_the_first_begin()
{
    SimComponent& part = rig().add("m", motor());
    rig().bind();
    cycle(true);
    rig().service();
    expectDropped(part, __LINE__);
    TEST_ASSERT_TRUE(part.updates() >= 5);
}

static void test_edge_while_begin_fails()
{
    SimComponent& part = rig().add("m", motor());
    rig().bind();
    part.beginOk = false;
    rig().service();
    rig().scan(true);
    cycle(true);
    rig().step();  // waiting for the retry
    STATUS(0, 0);
    part.beginOk = true;
    rig().serviceAfter(1000);
    expectDropped(part, __LINE__);
    TEST_ASSERT_TRUE(part.updates() >= 5);
}

static void test_edge_after_a_failed_update()
{
    SimComponent& part = running();
    part.next = {Status::kError};
    rig().step();
    edge();
    rig().step();
    STATUS(0, 0);
    rig().serviceAfter(1000);
    expectDropped(part, __LINE__);
}

// ---- stop

static void test_stop_abandons_the_command()
{
    SimComponent& part = running();
    part.status = Status::kBusy;
    edge();
    rig().step();
    rig().scan(false);
    rig().step();
    EXPECT_SAFE_STATES(1, part);
    rig().scan(false);
    EXPECT_COMMAND(rig(), 0, 0, 0);
    EXPECT_STATUS(rig(), 0, 1, cf::kNoError);
    part.status = Status::kOk;
    rig().memory->reset(*rig().program);
    for (int i = 0; i < 5; ++i) {
        cycle(false);
        EXPECT_COMMAND(rig(), 0, 0, 0);
        rig().step();
    }
    TEST_ASSERT_EQUAL_INT(1, startCount());
}

static void test_stop_clears_done()
{
    running();
    edge();
    rig().step();
    rig().scan(false);
    rig().step();
    rig().scan(false);
    EXPECT_COMMAND(rig(), 0, 0, 0);
}

// The new run starts before the service has seen the stop.
static void expectNoStaleStatus(bool serviceDuringStop, int line)
{
    rig().scan(false);
    if (serviceDuringStop) rig().step();
    rig().memory->reset(*rig().program);
    for (int i = 0; i < 3; ++i) {
        rig().scan(true);
        UNITY_TEST_ASSERT_EQUAL_INT32(0, rig().busy(0), static_cast<UNITY_LINE_TYPE>(line),
                                      "busy of the previous run");
        UNITY_TEST_ASSERT_EQUAL_INT32(0, rig().done(0), static_cast<UNITY_LINE_TYPE>(line),
                                      "done of the previous run");
    }
}

static void test_a_new_run_never_sees_the_old_done()
{
    for (bool serviced : {false, true}) {
        setUp();
        running();
        edge();
        rig().step();
        STATUS(0, 1);
        expectNoStaleStatus(serviced, __LINE__);
    }
}

static void test_a_new_run_never_sees_the_old_busy()
{
    for (bool serviced : {false, true}) {
        setUp();
        SimComponent& part = running();
        part.status = Status::kBusy;
        edge();
        rig().step();
        STATUS(1, 0);
        expectNoStaleStatus(serviced, __LINE__);
        rig().step();
        STATUS(0, 0);
    }
}

static void test_a_short_stop_abandons_the_command()
{
    SimComponent& part = running();
    part.status = Status::kBusy;
    edge();
    rig().step();
    rig().scan(false);
    rig().enterRun();
    part.status = Status::kOk;
    for (int i = 0; i < 5; ++i) {
        rig().step();
        STATUS(0, 0);
    }
    EXPECT_SAFE_STATES(1, part);
    TEST_ASSERT_EQUAL_INT(1, startCount());
}

static void test_new_command_right_after_a_short_stop()
{
    SimComponent& part = running();
    part.status = Status::kBusy;
    edge();
    rig().step();
    part.clearLog();
    rig().scan(false);
    rig().enterRun();
    edge();  // the program has seen busy false in this run
    STATUS(1, 0);
    rig().step();
    rig().step();
    TEST_ASSERT_EQUAL_INT(1, startCount());
    EXPECT_SAFE_STATES(1, part);
    TEST_ASSERT_TRUE_MESSAGE(part.indexOf(Call::kSafeState) < part.indexOfStart(),
                             "safeState would abort the new command");
    STATUS(1, 0);
}

static void test_a_pending_command_is_dropped_by_a_stop()
{
    for (bool updates : {false, true}) {
        for (bool serviced : {false, true}) {
            setUp();
            Spec spec = motor();
            spec.updatesWhenStopped = updates;
            SimComponent& part = running(spec);
            edge();
            rig().scan(false);
            if (serviced) rig().step();
            rig().memory->reset(*rig().program);
            for (int i = 0; i < 5; ++i) {
                cycle(false);
                rig().step();
            }
            TEST_ASSERT_EQUAL_INT(0, static_cast<int>(part.starts()));
            STATUS(0, 0);
        }
    }
}

static void test_no_command_while_stopped()
{
    Spec spec = motor();
    spec.updatesWhenStopped = true;
    SimComponent& part = running(spec);
    rig().scan(false);
    for (int i = 0; i < 10; ++i) {
        rig().execute(0, i % 2 == 0);
        rig().scan(false);
        rig().step();
    }
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(part.starts()));
    EXPECT_COMMAND(rig(), 0, 0, 0);
}

// The cycle stops while the start call runs: its result belongs to no one.
static void test_stop_during_the_start_call()
{
    SimComponent& part = running();
    edge();
    part.onUpdate = [](const int32_t*, int32_t*, bool) { rig().scan(false); };
    rig().step();
    part.onUpdate = nullptr;
    part.clearLog();
    rig().memory->reset(*rig().program);
    cycle(false);
    EXPECT_COMMAND(rig(), 0, 0, 0);
    rig().step();
    EXPECT_SAFE_STATES(1, part);
    STATUS(0, 0);
}

// Same, with a new run and a new command before the call returns.
static void test_a_new_run_during_the_start_call()
{
    SimComponent& part = running();
    edge();
    part.onUpdate = [](const int32_t*, int32_t*, bool) {
        rig().scan(false);
        rig().enterRun();
        edge();
    };
    part.status = Status::kOk;
    rig().step();
    part.onUpdate = nullptr;
    STATUS(1, 0);  // not the done of the abandoned command
    part.clearLog();
    part.status = Status::kBusy;
    rig().step();
    rig().step();
    TEST_ASSERT_EQUAL_INT(1, startCount());
    EXPECT_SAFE_STATES(1, part);
    TEST_ASSERT_TRUE(part.indexOf(Call::kSafeState) < part.indexOfStart());
    STATUS(1, 0);
}

// ---- several components and programs

static void test_commands_are_independent()
{
    SimComponent& a = rig().add("a", motor());
    SimComponent& b = rig().add("b", motor());
    rig().bind();
    rig().scan(true);
    rig().host->serviceAll();
    rig().clock.advanceMs(10);
    a.status = Status::kBusy;
    rig().execute(0, true);
    rig().scan(true);
    rig().host->serviceAll();
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(a.starts()));
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(b.starts()));
    rig().execute(1, true);
    rig().scan(true);
    EXPECT_COMMAND(rig(), 0, 1, 0);
    rig().clock.advanceMs(10);
    rig().host->serviceAll();
    rig().scan(true);
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(a.starts()));
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(b.starts()));
    EXPECT_COMMAND(rig(), 0, 1, 0);
    EXPECT_COMMAND(rig(), 1, 0, 1);
}

static void test_a_new_program_starts_no_command()
{
    running();
    for (int i = 0; i < 3; ++i) {
        edge();
        rig().step();
    }
    rig().scan(false);
    rig().step();
    rig().bind();
    for (int i = 0; i < 5; ++i) {
        cycle(false);
        EXPECT_COMMAND(rig(), 0, 0, 0);
        rig().step();
    }
    TEST_ASSERT_EQUAL_INT(3, startCount());
}

static void test_a_new_program_while_a_command_waits()
{
    running();
    edge();
    rig().scan(false);
    rig().bind();
    for (int i = 0; i < 5; ++i) {
        cycle(false);
        rig().step();
    }
    TEST_ASSERT_EQUAL_INT(0, startCount());
    STATUS(0, 0);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_an_edge_starts_once);
    RUN_TEST(test_busy_then_done);
    RUN_TEST(test_done_at_the_start_call);
    RUN_TEST(test_done_stays_until_the_next_command);
    RUN_TEST(test_idle_updates_never_report_a_command);
    RUN_TEST(test_execute_high_does_not_repeat);
    RUN_TEST(test_execute_high_in_the_first_cycle_of_a_run);
    RUN_TEST(test_new_command_after_done);
    RUN_TEST(test_done_clears_as_soon_as_a_new_command_is_asked);
    RUN_TEST(test_a_component_slower_than_the_cycle);
    RUN_TEST(test_a_component_faster_than_the_cycle);
    RUN_TEST(test_edges_before_the_service_start_once);
    RUN_TEST(test_an_edge_during_busy_is_ignored_for_good);
    RUN_TEST(test_edge_and_result_in_the_same_interval);
    RUN_TEST(test_edge_in_the_cycle_that_sees_done);
    RUN_TEST(test_an_edge_during_an_idle_update);
    RUN_TEST(test_edges_during_the_start_call);
    RUN_TEST(test_the_start_call_fails);
    RUN_TEST(test_a_command_fails_later);
    RUN_TEST(test_the_start_call_is_too_long);
    RUN_TEST(test_a_command_call_is_too_long);
    RUN_TEST(test_a_failure_after_done_clears_done);
    RUN_TEST(test_edge_before_the_first_begin);
    RUN_TEST(test_edge_while_begin_fails);
    RUN_TEST(test_edge_after_a_failed_update);
    RUN_TEST(test_stop_abandons_the_command);
    RUN_TEST(test_stop_clears_done);
    RUN_TEST(test_a_new_run_never_sees_the_old_done);
    RUN_TEST(test_a_new_run_never_sees_the_old_busy);
    RUN_TEST(test_a_short_stop_abandons_the_command);
    RUN_TEST(test_new_command_right_after_a_short_stop);
    RUN_TEST(test_a_pending_command_is_dropped_by_a_stop);
    RUN_TEST(test_no_command_while_stopped);
    RUN_TEST(test_stop_during_the_start_call);
    RUN_TEST(test_a_new_run_during_the_start_call);
    RUN_TEST(test_commands_are_independent);
    RUN_TEST(test_a_new_program_starts_no_command);
    RUN_TEST(test_a_new_program_while_a_command_waits);
    return UNITY_END();
}
