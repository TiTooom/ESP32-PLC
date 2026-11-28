// Components shared between service tasks, long safe states and command timeouts.
#include <unity.h>

#include <plc/component_host.h>
#include <plc/memory.h>
#include <plc/program.h>

#include <memory>

#include "../common/component_fixture.h"

using plc::ComponentHost;
using plc::ServiceLayout;
using sim::Call;
using sim::SimComponent;

namespace {

sim::Spec make(const char* type, uint32_t maxCallMs, bool critical = false,
               uint32_t commandTimeoutMs = 0)
{
    sim::Spec spec;
    spec.type = type;
    spec.maxCallMs = maxCallMs;
    spec.critical = critical;
    spec.commandTimeoutMs = commandTimeoutMs;
    return spec;
}

struct Rig {
    FakeClock clock;
    SimComponent quick{clock, make("Quick", 5)};
    SimComponent steady{clock, make("Steady", 20)};
    SimComponent slow{clock, make("Slow", 21)};
    SimComponent vital{clock, make("Vital", 5, true)};
    std::unique_ptr<ComponentHost> host;
    plc::Memory memory;

    explicit Rig(ServiceLayout layout)
    {
        host.reset(new ComponentHost(clock, layout));
        TEST_ASSERT_TRUE(host->add("quick", quick));
        TEST_ASSERT_TRUE(host->add("slow", slow));
        TEST_ASSERT_TRUE(host->add("steady", steady));
        TEST_ASSERT_TRUE(host->add("vital", vital));
    }
};

}  // namespace

void setUp() {}
void tearDown() {}

static void test_one_task_serves_everything_by_default()
{
    FakeClock clock;
    SimComponent quick{clock, make("Quick", 5)};
    SimComponent vital{clock, make("Vital", 5, true)};
    std::unique_ptr<ComponentHost> host{new ComponentHost(clock)};
    TEST_ASSERT_EQUAL_size_t(0, host->groupCount());
    TEST_ASSERT_TRUE(host->add("quick", quick));
    TEST_ASSERT_TRUE(host->add("vital", vital));
    TEST_ASSERT_EQUAL_size_t(1, host->groupCount());
    TEST_ASSERT_EQUAL_UINT32(10, host->groupCallMs(0));
}

static void test_slow_and_critical_components_have_their_own_task()
{
    Rig rig(ServiceLayout::kSplit);
    // quick and steady share a task; slow and vital have one each.
    TEST_ASSERT_EQUAL_size_t(3, rig.host->groupCount());
    TEST_ASSERT_EQUAL_UINT32(25, rig.host->groupCallMs(0));
    TEST_ASSERT_EQUAL_UINT32(21, rig.host->groupCallMs(1));
    TEST_ASSERT_EQUAL_UINT32(5, rig.host->groupCallMs(2));
    TEST_ASSERT_EQUAL_UINT32(0, rig.host->groupCallMs(3));
}

static void test_a_group_serves_its_members_only()
{
    Rig rig(ServiceLayout::kSplit);
    rig.host->serviceGroup(0);
    TEST_ASSERT_EQUAL_size_t(1, rig.quick.begins());
    TEST_ASSERT_EQUAL_size_t(1, rig.steady.begins());
    TEST_ASSERT_EQUAL_size_t(0, rig.slow.begins());
    TEST_ASSERT_EQUAL_size_t(0, rig.vital.begins());
    rig.host->serviceGroup(1);
    TEST_ASSERT_EQUAL_size_t(1, rig.slow.begins());
    rig.host->serviceGroup(7);
    TEST_ASSERT_EQUAL_size_t(0, rig.vital.begins());
}

static void test_a_group_cannot_be_added_to_once_served()
{
    Rig rig(ServiceLayout::kSplit);
    rig.host->serviceGroup(0);
    SimComponent late{rig.clock, make("Late", 5)};
    TEST_ASSERT_FALSE(rig.host->add("late", late));
}

// The cycle waits for a task as long as all the calls it may have to make first.
static void silenceAfter(ServiceLayout layout, uint32_t limitMs, const char* instance,
                         const char* type)
{
    Rig rig(layout);
    namespace op = pb::op;
    const uint32_t key = cf::keyOf(type);
    pb::ProgramBuilder builder = pb::programWith({pb::end()});
    builder.blocks = {{key, 1, instance}};
    const std::vector<uint8_t> bytes = builder.build().bytes;
    plc::BlockRegistry blocks;
    std::unique_ptr<plc::Program> program{new plc::Program};
    TEST_ASSERT_TRUE(program->load(bytes.data(), bytes.size(), blocks, rig.host.get()).ok());
    rig.host->bind(*program);
    for (int i = 0; i < 4; ++i) rig.host->serviceGroup(i);
    const auto cycle = [&] {
        rig.host->beginScan(rig.memory);
        rig.host->endScan(rig.memory, false);
    };
    cycle();
    // Pins of a component without own pins: valid then error.
    TEST_ASSERT_EQUAL_INT32(0, rig.memory.pins[0][1]);
    rig.clock.advanceMs(limitMs);
    cycle();
    TEST_ASSERT_EQUAL_INT32_MESSAGE(0, rig.memory.pins[0][1], "silent too early");
    rig.clock.advanceMs(1);
    cycle();
    TEST_ASSERT_EQUAL_INT32_MESSAGE(3, rig.memory.pins[0][1], "silence not seen");
}

static void test_shared_task_waits_for_the_calls_of_all_its_members()
{
    // Two periods of 10 ms, 5 + 20 ms of calls, 1000 ms of margin.
    silenceAfter(ServiceLayout::kSplit, 20 + 25 + 1000, "quick", "Quick");
}

static void test_own_task_waits_for_its_own_calls()
{
    silenceAfter(ServiceLayout::kSplit, 20 + 5 + 1000, "vital", "Vital");
}

static void test_single_task_waits_for_every_call()
{
    silenceAfter(ServiceLayout::kSingleTask, 20 + 5 + 21 + 20 + 5 + 1000, "vital", "Vital");
}

static void test_long_safe_state_at_a_stop_fails_the_component()
{
    FakeClock clock;
    SimComponent motor{clock, make("Motor", 10)};
    std::unique_ptr<ComponentHost> host{new ComponentHost(clock)};
    TEST_ASSERT_TRUE(host->add("motor", motor));
    pb::ProgramBuilder builder = pb::programWith({pb::end()});
    builder.blocks = {{cf::keyOf("Motor"), 1, "motor"}};
    const std::vector<uint8_t> bytes = builder.build().bytes;
    plc::BlockRegistry blocks;
    std::unique_ptr<plc::Program> program{new plc::Program};
    TEST_ASSERT_TRUE(program->load(bytes.data(), bytes.size(), blocks, host.get()).ok());
    host->bind(*program);
    plc::Memory memory;
    const auto cycle = [&](bool running) {
        host->beginScan(memory);
        host->endScan(memory, running);
    };
    cycle(true);
    host->serviceAll();
    clock.advanceMs(10);
    cycle(true);
    host->serviceAll();
    motor.onSafeState = [&] { clock.advanceMs(11); };
    cycle(false);
    host->serviceAll();
    cycle(false);
    TEST_ASSERT_EQUAL_INT32(0, memory.pins[0][0]);
    TEST_ASSERT_EQUAL_INT32(3, memory.pins[0][1]);
    // Prepared again, but not at once.
    const size_t begins = motor.begins();
    motor.onSafeState = nullptr;
    clock.advanceMs(999);
    host->serviceAll();
    TEST_ASSERT_EQUAL_size_t(begins, motor.begins());
    clock.advanceMs(1);
    host->serviceAll();
    TEST_ASSERT_EQUAL_size_t(begins + 1, motor.begins());
}

static void test_long_safe_state_after_a_start_out_of_run_fails_too()
{
    FakeClock clock;
    SimComponent motor{clock, make("Motor", 10)};
    motor.onSafeState = [&] { clock.advanceMs(11); };
    std::unique_ptr<ComponentHost> host{new ComponentHost(clock)};
    TEST_ASSERT_TRUE(host->add("motor", motor));
    host->serviceAll();
    clock.advanceMs(500);
    host->serviceAll();
    TEST_ASSERT_EQUAL_size_t(1, motor.begins());
    TEST_ASSERT_EQUAL_size_t(0, motor.updates());
}

static void test_command_timeouts_must_exceed_two_cycles_and_a_period()
{
    FakeClock clock;
    // Period 10 ms.
    SimComponent unwatched{clock, make("A", 5, false, 0)};
    SimComponent wide{clock, make("B", 5, false, 31)};
    SimComponent tight{clock, make("C", 5, false, 30)};
    std::unique_ptr<ComponentHost> host{new ComponentHost(clock)};
    TEST_ASSERT_TRUE(host->add("a", unwatched));
    TEST_ASSERT_TRUE(host->add("b", wide));
    TEST_ASSERT_EQUAL_size_t(2, host->firstShortCommandTimeout(10));
    TEST_ASSERT_TRUE(host->add("c", tight));
    TEST_ASSERT_EQUAL_size_t(2, host->firstShortCommandTimeout(10));
    TEST_ASSERT_EQUAL_size_t(3, host->firstShortCommandTimeout(9));
    TEST_ASSERT_EQUAL_size_t(1, host->firstShortCommandTimeout(1000));
    // No overflow with the largest period.
    TEST_ASSERT_EQUAL_size_t(1, host->firstShortCommandTimeout(UINT32_MAX));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_one_task_serves_everything_by_default);
    RUN_TEST(test_slow_and_critical_components_have_their_own_task);
    RUN_TEST(test_a_group_serves_its_members_only);
    RUN_TEST(test_a_group_cannot_be_added_to_once_served);
    RUN_TEST(test_shared_task_waits_for_the_calls_of_all_its_members);
    RUN_TEST(test_own_task_waits_for_its_own_calls);
    RUN_TEST(test_single_task_waits_for_every_call);
    RUN_TEST(test_long_safe_state_at_a_stop_fails_the_component);
    RUN_TEST(test_long_safe_state_after_a_start_out_of_run_fails_too);
    RUN_TEST(test_command_timeouts_must_exceed_two_cycles_and_a_period);
    return UNITY_END();
}
