// A silent service: the cycle sees that a component is no longer served, after two of its
// periods, its longest call and one second, and shows it as a timeout until it is served
// again.
#include <plc/component_host.h>
#include <plc/controller.h>
#include <unity.h>

#include <cstdio>
#include <memory>
#include <vector>

#include "../common/component_fixture.h"
#include "../common/component_plant.h"

using cf::Rig;
using cf::Spec;
using cp::Plant;
using plc::State;
using sim::SimComponent;
using Status = plc::UpdateStatus;

static std::unique_ptr<Rig> bench;
static Rig& rig() { return *bench; }
static std::unique_ptr<Plant> board;
static Plant& plant() { return *board; }

void setUp() { bench.reset(new Rig); }
void tearDown()
{
    board.reset();
    bench.reset();
}

// Period 10 ms and the default maximum call: 2 * 10 + 100 + 1000.
static constexpr uint32_t kLimit = 1120;
// With one task for several components, each also waits for the calls of the others
// (100 ms each when none is declared): two components, then the three of the plant.
static constexpr uint32_t kPairLimit = kLimit + 100;
static constexpr uint32_t kPlantLimit = kLimit + 200;

static Spec motor(bool critical = false)
{
    Spec spec = cf::motorSpec();
    spec.critical = critical;
    return spec;
}

// Running, prepared, updated, and just seen alive by the cycle.
static SimComponent& alive(const Spec& spec = motor())
{
    SimComponent& part = rig().add("m", spec);
    part.outputs.assign(spec.outputs.size(), 5);
    rig().bind();
    rig().scan(true);
    rig().ready();
    rig().scan(true);
    return part;
}

// Time passes without any service, then one cycle.
static void quiet(uint64_t ms, bool running = true)
{
    rig().clock.advanceMs(ms);
    rig().scan(running);
}

static void expectAlive(int line, size_t index = 0)
{
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT_EQUAL_INT32(cf::kNoError, rig().error(index), at, "error of a live one");
    UNITY_TEST_ASSERT_EQUAL_INT32(1, rig().valid(index), at, "valid of a live one");
}
static void expectSilent(int line, size_t index = 0)
{
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT_EQUAL_INT32(cf::kTimeout, rig().error(index), at, "error of a silent one");
    UNITY_TEST_ASSERT_EQUAL_INT32(0, rig().valid(index), at, "valid of a silent one");
}
#define ALIVE() expectAlive(__LINE__)
#define SILENT() expectSilent(__LINE__)

// ---- the limit

static void test_the_silence_shows_after_the_limit_exactly()
{
    SimComponent& part = alive();
    const size_t calls = part.log.size();
    quiet(kLimit - 1);
    ALIVE();
    quiet(1);
    ALIVE();
    quiet(1);
    SILENT();
    EXPECT_COMMAND(rig(), 0, 0, 0);
    TEST_ASSERT_EQUAL_INT32(5, rig().out(0, 0));  // the other outputs are kept
    TEST_ASSERT_EQUAL_INT32(5, rig().out(0, 1));
    TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(calls), static_cast<int>(part.log.size()),
                                  "the cycle calls no component");
}

static void test_cycles_do_not_put_the_limit_off()
{
    alive();
    for (uint32_t ms = 1; ms <= kLimit; ++ms) {
        quiet(1, ms % 100 != 0);  // stops and new runs change nothing
        ALIVE();
    }
    for (int i = 0; i < 5000; ++i) {
        quiet(1);
        SILENT();
    }
}

static void test_the_limit_follows_the_descriptor()
{
    struct Case {
        uint32_t period, maxCall, limit;
    };
    const Case cases[] = {{10, 0, 1120},   {0, 0, 1102},     {1, 1, 1003},  {200, 50, 1450},
                          {10, 500, 1520}, {5000, 0, 11100}, {7, 100, 1114}, {10, 100, 1120}};
    for (const Case& c : cases) {
        setUp();
        Spec spec = motor();
        spec.periodMs = c.period;
        spec.maxCallMs = c.maxCall;
        TEST_ASSERT_EQUAL_UINT32(c.limit, static_cast<uint32_t>(cf::silenceLimitMs(spec)));
        alive(spec);
        char message[48];
        std::snprintf(message, sizeof(message), "period %u, call %u",
                      static_cast<unsigned>(c.period), static_cast<unsigned>(c.maxCall));
        quiet(c.limit);
        TEST_ASSERT_EQUAL_INT32_MESSAGE(cf::kNoError, rig().error(0), message);
        quiet(1);
        TEST_ASSERT_EQUAL_INT32_MESSAGE(cf::kTimeout, rig().error(0), message);
    }
}

// Limits which do not fit in 32 bits must not become short ones.
static void test_a_huge_limit_does_not_overflow()
{
    const uint32_t cases[][2] = {{0x80000000u, 0},
                                 {10, 0xFFFFFFFFu},
                                 {0xFFFFFFFFu, 0},
                                 {0xFFFFFFFFu, 0xFFFFFFFFu},
                                 {0x7FFFFFFFu, 2}};
    for (const auto& c : cases) {
        setUp();
        Spec spec = motor(true);
        spec.periodMs = c[0];
        spec.maxCallMs = c[1];
        SimComponent& part = rig().add("m", spec);
        rig().bind();
        rig().scan(true);
        rig().service();
        rig().scan(true);
        for (uint64_t ms : {2000ull, 100000ull, 3000000000ull}) {
            quiet(ms);
            TEST_ASSERT_EQUAL_INT32(cf::kNoError, rig().error(0));
            TEST_ASSERT_FALSE(rig().host->criticalFailure());
        }
        EXPECT_CALLS(part, 1, 0);
    }
}

static void test_the_delay_starts_at_the_first_cycle()
{
    for (bool endFirst : {false, true}) {
        setUp();
        rig().add("m", motor(true));
        rig().bind();
        rig().clock.advanceMs(100000);  // before any cycle, nothing is expected
        if (endFirst) {
            rig().end(false);
        } else {
            rig().look();
            EXPECT_STATUS(rig(), 0, 0, cf::kNoError);
        }
        rig().clock.advanceMs(kLimit);
        rig().look();
        EXPECT_STATUS(rig(), 0, 0, cf::kNoError);
        TEST_ASSERT_FALSE(rig().host->criticalFailure());
        rig().clock.advanceMs(1);
        rig().look();
        SILENT();
        TEST_ASSERT_TRUE(rig().host->criticalFailure());
        EXPECT_COMMAND(rig(), 0, 0, 0);
        TEST_ASSERT_EQUAL_INT32(0, rig().out(0, 0));
    }
}

static void test_an_end_of_cycle_is_enough_to_start_the_delay()
{
    rig().add("m", motor());
    rig().bind();
    rig().end(true);
    rig().clock.advanceMs(kLimit + 1);
    rig().look();
    SILENT();
}

static void test_a_service_before_the_first_cycle()
{
    Spec spec = motor();
    spec.updatesWhenStopped = true;
    rig().add("m", spec);
    rig().bind();
    rig().ready();
    rig().clock.advanceMs(100000);
    rig().scan(true);
    ALIVE();
    quiet(kLimit);
    ALIVE();
    quiet(1);
    SILENT();
}

// ---- what counts as a sign of life

// A stopped component which is not updated when stopped is served without being called.
static void test_a_service_call_with_nothing_to_do_counts()
{
    SimComponent& part = alive();
    rig().scan(false);
    rig().service();  // leaving run
    const size_t calls = part.log.size();
    for (int round = 0; round < 10; ++round) {
        for (uint32_t ms = 0; ms < kLimit; ms += 10) {
            quiet(10, false);
            ALIVE();
        }
        rig().service();
    }
    TEST_ASSERT_EQUAL_INT(static_cast<int>(calls), static_cast<int>(part.log.size()));
}

static void test_the_slowest_service_allowed()
{
    alive();
    for (int round = 0; round < 20; ++round) {
        for (uint32_t ms = 1; ms <= kLimit; ++ms) {
            quiet(1);
            ALIVE();
        }
        rig().service();
        rig().scan(true);
        ALIVE();
    }
}

static void test_serve_all_counts_for_every_component()
{
    rig().add("a", motor());
    rig().add("b", cf::sensorSpec());
    rig().bind();
    for (int i = 0; i < 100; ++i) {
        quiet(100);
        rig().host->serviceAll();
    }
    quiet(10);
    expectAlive(__LINE__, 0);
    expectAlive(__LINE__, 1);
}

static void test_only_the_component_not_served_is_silent()
{
    rig().add("a", motor());
    rig().add("b", motor());
    rig().bind();
    rig().host->serviceAll();
    rig().clock.advanceMs(10);
    rig().host->serviceAll();
    rig().scan(true);
    for (int i = 0; i < 300; ++i) {
        quiet(10);
        rig().service(0);
    }
    rig().scan(true);
    expectAlive(__LINE__, 0);
    expectSilent(__LINE__, 1);
}

static void test_a_service_out_of_range_is_no_sign_of_life()
{
    alive();
    for (uint32_t ms = 0; ms < kLimit; ms += 10) {
        quiet(10);
        rig().service(1);
        rig().service(1000);
    }
    ALIVE();
    quiet(1);
    SILENT();
}

// The worst a healthy component may do: calls as long as allowed, one after the other.
static void test_calls_as_long_as_allowed_never_look_silent()
{
    SimComponent& part = alive();
    int calls = 0;
    part.onUpdate = [&calls](const int32_t*, int32_t*, bool) {
        ++calls;
        for (int ms = 0; ms < 100; ++ms) {
            quiet(1);
            ALIVE();
        }
    };
    for (int i = 0; i < 20; ++i) {
        quiet(10);
        ALIVE();
        rig().service();
        rig().scan(true);
        ALIVE();
    }
    TEST_ASSERT_EQUAL_INT(20, calls);
}

// A cycle which is late finds that the service has run meanwhile.
static void test_a_late_cycle_does_not_blame_a_live_service()
{
    alive(motor(true));
    for (uint64_t gap : {2000ull, 60000ull, 100000000ull}) {
        rig().clock.advanceMs(gap);
        rig().service();
        rig().clock.advanceMs(10);
        rig().scan(true);
        ALIVE();
        TEST_ASSERT_FALSE(rig().host->criticalFailure());
    }
}

// ---- end of a silence

static void test_one_service_call_ends_the_silence()
{
    SimComponent& part = alive();
    const size_t begins = part.begins();
    for (int round = 0; round < 3; ++round) {
        quiet(5000);
        SILENT();
        rig().service();
        rig().scan(true);
        ALIVE();
        quiet(kLimit);
        ALIVE();
        quiet(1);
        SILENT();
    }
    TEST_ASSERT_EQUAL_INT(static_cast<int>(begins), static_cast<int>(part.begins()));
}

// The silence hides the status; it does not replace it for good.
static void test_the_silence_hides_the_error_of_the_component()
{
    SimComponent& part = rig().add("m", motor());
    rig().bind();
    part.beginOk = false;
    rig().service();
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 0, cf::kBeginFailed);
    quiet(kLimit + 1);
    SILENT();
    rig().service();  // the retry, which fails again
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 0, cf::kBeginFailed);
}

// Only a sign of life ends a silence: not a counter of milliseconds which has gone round.
static void test_a_silence_lasts_across_a_full_wrap()
{
    alive(motor(true));
    quiet(kLimit + 1);
    SILENT();
    quiet(0x100000000ull - kLimit - 1 + 5);  // 5 ms after the sign of life, in 32 bits
    SILENT();
    TEST_ASSERT_TRUE(rig().host->criticalFailure());
    for (int i = 0; i < 10; ++i) {
        quiet(10);
        SILENT();
    }
}

static void expectLimitAcross(uint64_t startUs)
{
    rig().clock.setUs(startUs);
    alive();
    quiet(kLimit);
    ALIVE();
    quiet(1);
    SILENT();
    rig().service();
    rig().scan(true);
    ALIVE();
}

static void test_the_limit_across_the_millisecond_wrap()
{
    // The latest sign of life falls before the wrap, the limit after it.
    expectLimitAcross((0x100000000ull - 500) * 1000u);
}
static void test_the_limit_across_the_microsecond_wrap()
{
    expectLimitAcross(0x100000000ull - 500000u);
}
static void test_the_limit_just_after_the_millisecond_wrap()
{
    for (int before = 0; before <= 12; ++before) {
        setUp();
        expectLimitAcross((0x100000000ull - 10 - static_cast<uint64_t>(before)) * 1000u);
    }
}

// ---- critical components

static void test_a_silent_critical_component_is_a_failure()
{
    alive(motor(true));
    quiet(kLimit);
    TEST_ASSERT_FALSE(rig().host->criticalFailure());
    quiet(1);
    TEST_ASSERT_TRUE(rig().host->criticalFailure());
    quiet(10);
    TEST_ASSERT_TRUE(rig().host->criticalFailure());
    rig().service();
    rig().scan(true);
    TEST_ASSERT_FALSE(rig().host->criticalFailure());
}

static void test_a_silent_component_which_is_not_critical()
{
    alive();
    quiet(5000);
    SILENT();
    TEST_ASSERT_FALSE(rig().host->criticalFailure());
}

static void test_a_silent_critical_component_outside_the_program()
{
    rig().add("m", motor(true));
    rig().bind({});
    rig().scan(true);
    rig().service();
    quiet(10);
    TEST_ASSERT_FALSE(rig().host->criticalFailure());
    quiet(kLimit + 1);
    TEST_ASSERT_TRUE(rig().host->criticalFailure());
}

static void test_a_silence_while_stopped_is_forgotten_once_served()
{
    alive(motor(true));
    rig().scan(false);
    quiet(5000, false);
    SILENT();
    TEST_ASSERT_TRUE(rig().host->criticalFailure());
    rig().service();
    rig().scan(false);
    ALIVE();
    TEST_ASSERT_FALSE(rig().host->criticalFailure());
    rig().enterRun();
    TEST_ASSERT_FALSE(rig().host->criticalFailure());
    quiet(10);
    TEST_ASSERT_FALSE(rig().host->criticalFailure());
}

// ---- commands

static void cycle(bool execute)
{
    rig().execute(0, execute);
    rig().scan(true);
}

// The service goes away in the middle of a command and comes back: the command goes on.
static void test_a_command_in_progress_is_hidden_then_shown_again()
{
    SimComponent& part = alive();
    part.status = Status::kBusy;
    cycle(true);
    rig().step();
    quiet(10);
    EXPECT_COMMAND(rig(), 0, 1, 0);
    quiet(kLimit + 1);
    SILENT();
    EXPECT_COMMAND(rig(), 0, 0, 0);
    rig().service();
    rig().scan(true);
    ALIVE();
    EXPECT_COMMAND(rig(), 0, 1, 0);
    part.status = Status::kOk;
    rig().step();
    rig().scan(true);
    EXPECT_COMMAND(rig(), 0, 0, 1);
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(part.starts()));
}

static void test_a_done_command_is_hidden_then_shown_again()
{
    alive();
    cycle(true);
    rig().step();
    quiet(10);
    EXPECT_COMMAND(rig(), 0, 0, 1);
    quiet(kLimit + 1);
    EXPECT_COMMAND(rig(), 0, 0, 0);
    rig().service();
    rig().scan(true);
    EXPECT_COMMAND(rig(), 0, 0, 1);
}

// A command asked of a silent component is lost, as of any component which is not ready.
static void test_an_edge_during_a_silence_starts_nothing()
{
    SimComponent& part = alive();
    quiet(kLimit + 1);
    SILENT();
    for (int i = 0; i < 6; ++i) {
        rig().clock.advanceMs(10);
        cycle(i % 2 == 0);
        EXPECT_COMMAND(rig(), 0, 0, 0);
    }
    cycle(true);  // left high
    for (int i = 0; i < 5; ++i) {
        rig().step();
        cycle(true);
        ALIVE();
        EXPECT_COMMAND(rig(), 0, 0, 0);
    }
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(part.starts()));
    // A new edge works.
    cycle(false);
    cycle(true);
    rig().step();
    cycle(true);
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(part.starts()));
    EXPECT_COMMAND(rig(), 0, 0, 1);
}

// The program sees busy 0 during the silence and raises execute: the command in progress
// must not be started again.
static void test_an_edge_during_a_silence_does_not_restart_a_command()
{
    SimComponent& part = alive();
    part.status = Status::kBusy;
    cycle(true);
    rig().step();
    cycle(false);
    quiet(kLimit + 1);
    cycle(true);
    EXPECT_COMMAND(rig(), 0, 0, 0);
    for (int i = 0; i < 5; ++i) {
        rig().step();
        cycle(true);
        EXPECT_COMMAND(rig(), 0, 1, 0);
    }
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(part.starts()));
    part.status = Status::kOk;
    rig().step();
    cycle(true);
    EXPECT_COMMAND(rig(), 0, 0, 1);
}

// Asked before the silence and not yet taken: whether it starts is left free, but it
// starts once at most, and is not done without having started.
static void test_a_command_waiting_during_a_silence()
{
    SimComponent& part = alive();
    cycle(true);
    quiet(kLimit + 1);
    EXPECT_COMMAND(rig(), 0, 0, 0);
    for (int i = 0; i < 10; ++i) {
        rig().step();
        cycle(true);
        if (part.starts() == 0) TEST_ASSERT_EQUAL_INT32(0, rig().done(0));
    }
    TEST_ASSERT_TRUE(part.starts() <= 1);
    EXPECT_COMMAND(rig(), 0, 0, part.starts() != 0 ? 1 : 0);
}

static void test_a_stop_during_a_silence_rests_the_component()
{
    SimComponent& part = alive();
    part.status = Status::kBusy;
    cycle(true);
    rig().step();
    quiet(kLimit + 1);
    part.clearLog();
    rig().scan(false);
    rig().service();
    EXPECT_SAFE_STATES(1, part);
    rig().scan(false);
    ALIVE();
    EXPECT_COMMAND(rig(), 0, 0, 0);
}

// ---- calls which do not return in time

static void test_a_hanging_update()
{
    SimComponent& part = alive(motor(true));
    int looks = 0;
    // The call starts 10 ms after the latest sign of life seen so far; whether the service
    // gives one when it starts a call is left free.
    part.onUpdate = [&looks](const int32_t*, int32_t*, bool) {
        rig().scan(true);
        quiet(kLimit - 10);
        ALIVE();
        quiet(11);
        SILENT();
        TEST_ASSERT_TRUE(rig().host->criticalFailure());
        quiet(100000);
        SILENT();
        ++looks;
    };
    rig().step();
    part.onUpdate = nullptr;
    TEST_ASSERT_EQUAL_INT(1, looks);
    rig().scan(true);
    EXPECT_STATUS(rig(), 0, 0, cf::kTimeout);  // now the verdict of the service
    rig().serviceAfter(1000);
    rig().scan(true);
    rig().step();
    rig().scan(true);
    ALIVE();
}

static void test_a_hanging_begin()
{
    SimComponent& part = rig().add("m", motor(true));
    rig().bind();
    part.onBegin = [] {
        rig().scan(true);
        quiet(kLimit);
        EXPECT_STATUS(rig(), 0, 0, cf::kNoError);
        quiet(1);
        SILENT();
        TEST_ASSERT_TRUE(rig().host->criticalFailure());
    };
    rig().service();
    EXPECT_CALLS(part, 1, 0);
}

// One component hangs: those served by the same task are silent too.
static void test_a_hanging_component_silences_its_neighbours()
{
    SimComponent& first = rig().add("a", motor());
    rig().add("b", motor());
    rig().bind();
    rig().host->serviceAll();
    rig().clock.advanceMs(10);
    rig().host->serviceAll();
    rig().scan(true);
    int looks = 0;
    first.onUpdate = [&looks](const int32_t*, int32_t*, bool) {
        rig().scan(true);
        quiet(kPairLimit + 1);
        expectSilent(__LINE__, 0);
        expectSilent(__LINE__, 1);
        ++looks;
    };
    rig().clock.advanceMs(10);
    rig().host->serviceAll();
    TEST_ASSERT_EQUAL_INT(1, looks);
    rig().scan(true);
    expectAlive(__LINE__, 1);
}

// ---- through the controller

static void freshPlant(bool criticalGuard,
                       const plc::ControllerConfig& config = ct::defaultConfig())
{
    cf::Spec guard = cp::guardSpec();
    guard.critical = criticalGuard;
    board.reset(new Plant(config, cp::levelSpec(), cp::pumpSpec(), guard));
}

// A cycle alone, `ms` later.
static void scanAfter(uint64_t ms)
{
    plant().clock.advanceMs(ms);
    plant().scan();
}

static int32_t guardError()
{
    return plant().pin(2, cf::layoutOf(cp::guardSpec()).error());
}

static void expectCriticalFault(int line)
{
    plant().expect(State::kFault, line);
    UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(plc::FaultCode::kComponentCritical),
                                static_cast<int>(plant().plc().fault().code),
                                static_cast<UNITY_LINE_TYPE>(line), "fault code");
}

static void test_a_dead_service_faults_a_critical_run_at_the_limit()
{
    freshPlant(true);
    plant().bootRun();
    plant().serviceThenScan();  // the latest sign of life
    const size_t calls = plant().pump.log.size();
    for (int i = 0; i < 132; ++i) {
        scanAfter(10);
        plant().expect(State::kRun, __LINE__);
    }
    const int32_t runs = plant().data(0);
    scanAfter(1);
    expectCriticalFault(__LINE__);
    TEST_ASSERT_TRUE(ct::sameImage(plant().io.outputs, plant().config.safeOutputs));
    TEST_ASSERT_EQUAL_INT32_MESSAGE(runs, plant().data(0), "the program ran");
    TEST_ASSERT_EQUAL_INT32(cf::kTimeout, guardError());
    TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(calls),
                                  static_cast<int>(plant().pump.log.size()),
                                  "the cycle calls no component");
    TEST_ASSERT_EQUAL_UINT32(1, plant().plc().faultCount());
    // The service comes back: acknowledge and run again.
    plant().cycle(3);
    expectCriticalFault(__LINE__);
    plant().plc().requestAcknowledge();
    plant().cycle();
    plant().plc().requestRun();
    plant().cycle(5);
    plant().expect(State::kRun, __LINE__);
    TEST_ASSERT_EQUAL_UINT32(1, plant().plc().faultCount());
}

static void test_the_program_reads_a_silent_component()
{
    freshPlant(false);
    plant().bootRun();
    plant().cycle(3);
    plant().serviceThenScan();
    TEST_ASSERT_EQUAL_UINT8(1, plant().q(0));
    TEST_ASSERT_EQUAL_UINT8(1, plant().q(3));
    scanAfter(kPlantLimit);
    TEST_ASSERT_EQUAL_UINT8(1, plant().q(0));
    TEST_ASSERT_EQUAL_INT16(cf::kNoError, plant().qw(2));
    scanAfter(1);
    plant().expect(State::kRun, __LINE__);
    TEST_ASSERT_EQUAL_UINT8(0, plant().q(0));
    TEST_ASSERT_EQUAL_INT16(cf::kTimeout, plant().qw(1));
    TEST_ASSERT_EQUAL_INT16(1234, plant().qw(0));  // kept
    TEST_ASSERT_EQUAL_UINT8(0, plant().q(1));
    TEST_ASSERT_EQUAL_UINT8(0, plant().q(2));
    TEST_ASSERT_EQUAL_UINT8(0, plant().q(3));
    TEST_ASSERT_EQUAL_INT16(cf::kTimeout, plant().qw(2));
    TEST_ASSERT_EQUAL_INT32(55, plant().data(1));
    plant().cycle(2);
    TEST_ASSERT_EQUAL_UINT8(1, plant().q(0));
    TEST_ASSERT_EQUAL_UINT8(1, plant().q(3));
    TEST_ASSERT_EQUAL_INT16(cf::kNoError, plant().qw(2));
    TEST_ASSERT_EQUAL_UINT32(0, plant().plc().faultCount());
}

static void test_a_dead_service_blocks_the_run()
{
    freshPlant(true);
    plant().bootStop();
    for (int i = 0; i < 200; ++i) scanAfter(10);
    plant().expect(State::kStop, __LINE__);
    TEST_ASSERT_EQUAL_INT32(cf::kTimeout, guardError());
    plant().plc().requestRun();
    scanAfter(10);
    expectCriticalFault(__LINE__);
    TEST_ASSERT_EQUAL_INT32(0, plant().data(0));
}

static void test_a_service_which_never_starts()
{
    freshPlant(true);
    TEST_ASSERT_TRUE(plant().load(cp::program()).ok());
    plant().scan();  // the first cycle
    plant().plc().requestRun();
    scanAfter(10);
    plant().expect(State::kRun, __LINE__);
    scanAfter(kPlantLimit - 10);
    plant().expect(State::kRun, __LINE__);
    scanAfter(1);
    expectCriticalFault(__LINE__);
}

// Cycles run before any program is loaded; the delay runs with them.
static void test_a_service_silent_since_before_the_load()
{
    for (bool served : {false, true}) {
        freshPlant(true);
        for (int i = 0; i < 200; ++i) {
            plant().clock.advanceMs(10);
            plant().scan();
            if (served) plant().host->serviceAll();
        }
        TEST_ASSERT_TRUE(plant().load(cp::program()).ok());
        scanAfter(10);
        TEST_ASSERT_EQUAL_INT32(served ? cf::kNoError : cf::kTimeout, guardError());
        plant().plc().requestRun();
        scanAfter(10);
        if (served) {
            plant().expect(State::kRun, __LINE__);
        } else {
            expectCriticalFault(__LINE__);
        }
    }
}

static void test_a_dead_service_at_an_automatic_start()
{
    freshPlant(true, ct::autoStartConfig());
    TEST_ASSERT_TRUE(plant().load(cp::program()).ok());
    plant().scan();
    plant().expect(State::kRun, __LINE__);
    scanAfter(kPlantLimit);
    plant().expect(State::kRun, __LINE__);
    scanAfter(1);
    expectCriticalFault(__LINE__);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_the_silence_shows_after_the_limit_exactly);
    RUN_TEST(test_cycles_do_not_put_the_limit_off);
    RUN_TEST(test_the_limit_follows_the_descriptor);
    RUN_TEST(test_a_huge_limit_does_not_overflow);
    RUN_TEST(test_the_delay_starts_at_the_first_cycle);
    RUN_TEST(test_an_end_of_cycle_is_enough_to_start_the_delay);
    RUN_TEST(test_a_service_before_the_first_cycle);
    RUN_TEST(test_a_service_call_with_nothing_to_do_counts);
    RUN_TEST(test_the_slowest_service_allowed);
    RUN_TEST(test_serve_all_counts_for_every_component);
    RUN_TEST(test_only_the_component_not_served_is_silent);
    RUN_TEST(test_a_service_out_of_range_is_no_sign_of_life);
    RUN_TEST(test_calls_as_long_as_allowed_never_look_silent);
    RUN_TEST(test_a_late_cycle_does_not_blame_a_live_service);
    RUN_TEST(test_one_service_call_ends_the_silence);
    RUN_TEST(test_the_silence_hides_the_error_of_the_component);
    RUN_TEST(test_a_silence_lasts_across_a_full_wrap);
    RUN_TEST(test_the_limit_across_the_millisecond_wrap);
    RUN_TEST(test_the_limit_across_the_microsecond_wrap);
    RUN_TEST(test_the_limit_just_after_the_millisecond_wrap);
    RUN_TEST(test_a_silent_critical_component_is_a_failure);
    RUN_TEST(test_a_silent_component_which_is_not_critical);
    RUN_TEST(test_a_silent_critical_component_outside_the_program);
    RUN_TEST(test_a_silence_while_stopped_is_forgotten_once_served);
    RUN_TEST(test_a_command_in_progress_is_hidden_then_shown_again);
    RUN_TEST(test_a_done_command_is_hidden_then_shown_again);
    RUN_TEST(test_an_edge_during_a_silence_starts_nothing);
    RUN_TEST(test_an_edge_during_a_silence_does_not_restart_a_command);
    RUN_TEST(test_a_command_waiting_during_a_silence);
    RUN_TEST(test_a_stop_during_a_silence_rests_the_component);
    RUN_TEST(test_a_hanging_update);
    RUN_TEST(test_a_hanging_begin);
    RUN_TEST(test_a_hanging_component_silences_its_neighbours);
    RUN_TEST(test_a_dead_service_faults_a_critical_run_at_the_limit);
    RUN_TEST(test_the_program_reads_a_silent_component);
    RUN_TEST(test_a_dead_service_blocks_the_run);
    RUN_TEST(test_a_service_which_never_starts);
    RUN_TEST(test_a_service_silent_since_before_the_load);
    RUN_TEST(test_a_dead_service_at_an_automatic_start);
    return UNITY_END();
}
