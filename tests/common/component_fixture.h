// A component host driven cycle by cycle, without a controller, and the component types
// the suites share.
#pragma once

#include <plc/block.h>
#include <plc/component_host.h>
#include <plc/memory.h>
#include <plc/program.h>
#include <plc/vm.h>
#include <unity.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "program_builder.h"
#include "sim_component.h"

namespace cf {

using sim::Call;
using sim::SimComponent;
using sim::Spec;

constexpr int32_t kNoError = 0, kBeginFailed = 1, kUpdateFailed = 2, kTimeout = 3,
                  kNoCommand = 4;

// ---- pins seen by a program (docs/program-format.md, "Component pins")

struct Layout {
    uint8_t inputs;
    uint8_t outputs;
    bool command;

    uint8_t in(int i) const { return static_cast<uint8_t>(i); }
    uint8_t execute() const { return inputs; }
    uint8_t out(int i) const { return static_cast<uint8_t>(inputs + (command ? 1 : 0) + i); }
    uint8_t busy() const { return static_cast<uint8_t>(inputs + 1 + outputs); }
    uint8_t done() const { return static_cast<uint8_t>(busy() + 1); }
    uint8_t valid() const { return static_cast<uint8_t>(inputs + outputs + (command ? 3 : 0)); }
    uint8_t error() const { return static_cast<uint8_t>(valid() + 1); }
    uint8_t total() const { return static_cast<uint8_t>(error() + 1); }
};

inline Layout layoutOf(const Spec& spec)
{
    return {static_cast<uint8_t>(spec.inputs.size()), static_cast<uint8_t>(spec.outputs.size()),
            spec.command};
}

// The longest call of a component: 100 ms when none is declared.
inline uint64_t longestCallMs(const Spec& spec)
{
    return spec.maxCallMs != 0 ? spec.maxCallMs : 100;
}

// How long the cycle waits for a sign of life of the service of a component: two periods,
// its longest call, those of the components served by the same task, and one second. A
// period of 0 is 1.
inline uint64_t silenceLimitMs(const Spec& spec, uint64_t otherCallsMs = 0)
{
    const uint64_t period = spec.periodMs != 0 ? spec.periodMs : 1;
    return 2 * period + longestCallMs(spec) + otherCallsMs + 1000;
}

inline uint32_t keyOf(const std::string& type)
{
    return pb::crc32(reinterpret_cast<const uint8_t*>(type.data()), type.size());
}

inline pb::BlockEntry entryOf(const Spec& spec, const std::string& instance)
{
    return {keyOf(spec.type), spec.version, instance};
}

// ---- component types

// A command component: two inputs, two outputs, period 10 ms, no limit.
inline Spec motorSpec()
{
    Spec spec;
    spec.type = "Motor";
    spec.version = 2;
    spec.inputs = {sim::in("SPEED"), sim::in("ENABLE", plc::ValueType::kBool)};
    spec.outputs = {sim::out("ACTUAL"), sim::out("TICKS")};
    spec.command = true;
    return spec;
}

// A sensor: no input, two outputs, no command.
inline Spec sensorSpec()
{
    Spec spec;
    spec.type = "Sensor";
    spec.outputs = {sim::out("VALUE", plc::ValueType::kInt),
                    sim::out("HIGH", plc::ValueType::kBool)};
    return spec;
}

// A fake clock that runs a hook during the n-th time reading from now, after the value
// has been taken: another task running right after the reading.
class HookClock : public FakeClock {
public:
    uint32_t nowMs() override
    {
        const uint32_t value = FakeClock::nowMs();
        fire();
        return value;
    }
    uint32_t nowUs() override
    {
        const uint32_t value = FakeClock::nowUs();
        fire();
        return value;
    }
    void arm(int reading, std::function<void()> hook)
    {
        countdown_ = reading;
        hook_ = std::move(hook);
    }

private:
    void fire()
    {
        if (countdown_ == 0 || --countdown_ != 0) return;
        const std::function<void()> hook = std::move(hook_);
        hook_ = nullptr;
        hook();
    }

    int countdown_ = 0;
    std::function<void()> hook_;
};

// ---- host bench

// The host, its components and a program with one instance of each. "scan" plays what the
// controller does around the program: pins are read and written through "pin".
struct Rig {
    HookClock clock;
    std::vector<std::unique_ptr<SimComponent>> parts;
    std::vector<std::string> names;
    std::vector<int> instances;  // block instance of each part, -1 if not in the program
    std::unique_ptr<plc::ComponentHost> host{new plc::ComponentHost(clock)};
    plc::BlockRegistry blocks;
    std::unique_ptr<plc::Program> program{new plc::Program};
    std::unique_ptr<plc::Memory> memory{new plc::Memory};
    std::vector<uint8_t> binary;

    Rig() { clock.setMs(5000); }

    SimComponent& add(const std::string& name, const Spec& spec)
    {
        parts.emplace_back(new SimComponent(clock, spec));
        names.push_back(name);
        instances.push_back(-1);
        TEST_ASSERT_TRUE_MESSAGE(host->add(name.c_str(), *parts.back()), name.c_str());
        return *parts.back();
    }
    SimComponent& part(size_t index) { return *parts.at(index); }
    Layout layout(size_t index) const { return layoutOf(parts.at(index)->spec); }

    // Loads and binds a program whose instance i is the component order[i].
    void bind(const std::vector<size_t>& order)
    {
        pb::ProgramBuilder builder = pb::minimalProgram();
        for (int& instance : instances) instance = -1;
        for (size_t i = 0; i < order.size(); ++i) {
            builder.blocks.push_back(entryOf(part(order[i]).spec, names.at(order[i])));
            instances.at(order[i]) = static_cast<int>(i);
        }
        load(builder);
    }
    void bind()
    {
        std::vector<size_t> order;
        for (size_t i = 0; i < parts.size(); ++i) order.push_back(i);
        bind(order);
    }
    void load(const pb::ProgramBuilder& builder)
    {
        binary = builder.build().bytes;
        const plc::LoadResult result =
            program->load(binary.data(), binary.size(), blocks, host.get());
        char message[96];
        std::snprintf(message, sizeof(message), "program refused: error %d at %lu",
                      static_cast<int>(result.error),
                      static_cast<unsigned long>(result.position));
        TEST_ASSERT_TRUE_MESSAGE(result.ok(), message);
        memory->reset(*program);
        host->bind(*program);
    }

    // ---- cycle side

    void look() { host->beginScan(*memory); }
    void end(bool running) { host->endScan(*memory, running); }
    // One cycle: afterwards the pins show what the program saw in it.
    void scan(bool running = true)
    {
        look();
        end(running);
    }
    // First cycle of a new run: the controller resets the memory before it.
    void enterRun()
    {
        memory->reset(*program);
        scan(true);
    }

    int32_t& pin(size_t index, uint8_t number)
    {
        TEST_ASSERT_TRUE_MESSAGE(instances.at(index) >= 0, "component not in the program");
        return memory->pins[instances[index]][number];
    }
    void input(size_t index, int number, int32_t value)
    {
        pin(index, layout(index).in(number)) = value;
    }
    void execute(size_t index, bool value)
    {
        pin(index, layout(index).execute()) = value ? 1 : 0;
    }
    int32_t out(size_t index, int number) { return pin(index, layout(index).out(number)); }
    int32_t busy(size_t index) { return pin(index, layout(index).busy()); }
    int32_t done(size_t index) { return pin(index, layout(index).done()); }
    int32_t valid(size_t index) { return pin(index, layout(index).valid()); }
    int32_t error(size_t index) { return pin(index, layout(index).error()); }

    // ---- service side

    void service(size_t index = 0) { host->service(index); }
    void serviceAfter(uint64_t ms, size_t index = 0)
    {
        clock.advanceMs(ms);
        service(index);
    }
    uint32_t period(size_t index) const
    {
        const uint32_t value = parts.at(index)->spec.periodMs;
        return value == 0 ? 1 : value;
    }
    // One period later, one service call.
    void step(size_t index = 0) { serviceAfter(period(index), index); }
    // A running cycle, one period later: for components with a command timeout.
    void runStep(size_t index = 0)
    {
        clock.advanceMs(period(index));
        scan(true);
        service(index);
    }
    // begin(), then the first update one period later.
    void ready(size_t index = 0)
    {
        service(index);
        step(index);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, static_cast<int>(part(index).begins()), "one begin");
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, static_cast<int>(part(index).updates()),
                                      "one update after one period");
    }
};

}  // namespace cf

#define EXPECT_CALLS(component, beginCount, updateCount)                              \
    do {                                                                              \
        TEST_ASSERT_EQUAL_INT_MESSAGE((beginCount),                                   \
                                      static_cast<int>((component).begins()), "begins"); \
        TEST_ASSERT_EQUAL_INT_MESSAGE((updateCount),                                  \
                                      static_cast<int>((component).updates()), "updates"); \
    } while (0)
#define EXPECT_SAFE_STATES(count, component) \
    TEST_ASSERT_EQUAL_INT_MESSAGE((count), static_cast<int>((component).safeStates()), \
                                  "safeState calls")
// Status pins of a component, as the last cycle saw them.
#define EXPECT_STATUS(rig, index, validValue, errorValue)                       \
    do {                                                                        \
        TEST_ASSERT_EQUAL_INT32_MESSAGE((validValue), (rig).valid(index), "valid"); \
        TEST_ASSERT_EQUAL_INT32_MESSAGE((errorValue), (rig).error(index), "error"); \
    } while (0)
#define EXPECT_COMMAND(rig, index, busyValue, doneValue)                     \
    do {                                                                     \
        TEST_ASSERT_EQUAL_INT32_MESSAGE((busyValue), (rig).busy(index), "busy"); \
        TEST_ASSERT_EQUAL_INT32_MESSAGE((doneValue), (rig).done(index), "done"); \
    } while (0)
