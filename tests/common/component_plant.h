// A controller linked to a component host with simulated components, and its program.
#pragma once

#include <plc/component_host.h>
#include <plc/controller.h>
#include <plc/standard_blocks.h>
#include <unity.h>

#include <cstdio>
#include <list>
#include <memory>
#include <vector>

#include "component_fixture.h"
#include "controller_fixture.h"

namespace cp {

inline cf::Spec levelSpec()
{
    cf::Spec spec = cf::sensorSpec();
    spec.type = "Level";
    return spec;
}

inline cf::Spec pumpSpec() { return cf::motorSpec(); }

// A critical component without own pins.
inline cf::Spec guardSpec()
{
    cf::Spec spec;
    spec.type = "Guard";
    spec.critical = true;
    return spec;
}

// COSTLY: does nothing and declares the largest cost, to make a program too slow.
constexpr uint32_t kCostlyKey = 0x300;
inline void costlyStep(void*, int32_t*, uint32_t) {}
inline const plc::BlockType kCostly = {kCostlyKey, 1, "COSTLY", nullptr, 0, 0, &costlyStep, 65535};

// Instances: 0 "level", 1 "pump", then "guard" if asked.
// Q0 = level.valid, QW0 = level.VALUE, QW1 = level.error.
// pump.SPEED = IW0, pump.ENABLE = I1, pump.execute = I0.
// Q1 = busy, Q2 = done, Q3 = valid, QW2 = error of the pump, D1 = pump.ACTUAL.
// D0 counts the runs, QW3 = tag, Q7 = 1. Then I2 divides by zero.
inline pb::ProgramBuilder program(int32_t tag = 1, bool withGuard = true)
{
    namespace op = pb::op;
    using pb::ins;
    using pb::load;
    using pb::push;
    using pb::store;
    const cf::Layout level = cf::layoutOf(levelSpec());
    const cf::Layout pump = cf::layoutOf(pumpSpec());

    std::vector<pb::Instruction> code = {
        load(pb::kD, 0), push(1), ins(op::ADD), store(pb::kD, 0),
        pb::getPin(level.valid(), 0), store(pb::kQ, 0),
        pb::getPin(level.out(0), 0), store(pb::kQW, 0),
        pb::getPin(level.error(), 0), store(pb::kQW, 1),
        load(pb::kIW, 0), pb::setPin(pump.in(0), 1),
        load(pb::kI, 1), pb::setPin(pump.in(1), 1),
        load(pb::kI, 0), pb::setPin(pump.execute(), 1),
        pb::getPin(pump.busy(), 1), store(pb::kQ, 1),
        pb::getPin(pump.done(), 1), store(pb::kQ, 2),
        pb::getPin(pump.valid(), 1), store(pb::kQ, 3),
        pb::getPin(pump.error(), 1), store(pb::kQW, 2),
        pb::getPin(pump.out(0), 1), store(pb::kD, 1),
        push(tag), store(pb::kQW, 3),
        push(1), store(pb::kQ, 7),
        load(pb::kI, 2),
    };
    const int32_t end = static_cast<int32_t>(code.size()) + 5;
    code.insert(code.end(),
                {pb::jz(end), push(1), push(0), ins(op::DIV), ins(op::DROP), pb::end()});

    pb::ProgramBuilder builder = pb::programWith(code);
    builder.inputBits = 8;
    builder.outputBits = 8;
    builder.inputWords = 4;
    builder.outputWords = 4;
    builder.data.assign(8, 0);
    builder.blocks = {cf::entryOf(levelSpec(), "level"), cf::entryOf(pumpSpec(), "pump")};
    if (withGuard) builder.blocks.push_back(cf::entryOf(guardSpec(), "guard"));
    return builder;
}

// Large object: allocated on the heap.
struct Plant {
    FakeClock clock;
    FakeIo io{clock};
    FakeWatchdog watchdog;
    plc::BlockRegistry blocks;
    sim::SimComponent level;
    sim::SimComponent pump;
    sim::SimComponent guard;
    std::unique_ptr<plc::ComponentHost> host{new plc::ComponentHost(clock)};
    plc::ControllerConfig config;
    std::unique_ptr<plc::Controller> controller;
    std::list<std::vector<uint8_t>> kept;

    explicit Plant(const plc::ControllerConfig& setup = ct::defaultConfig(),
                   const cf::Spec& levelSetup = levelSpec(),
                   const cf::Spec& pumpSetup = pumpSpec(),
                   const cf::Spec& guardSetup = guardSpec())
        : level(clock, levelSetup), pump(clock, pumpSetup), guard(clock, guardSetup),
          config(setup)
    {
        clock.setMs(5000);
        level.outputs = {1234, 1};
        pump.outputs = {55, 66};
        TEST_ASSERT_TRUE(plc::registerStandardBlocks(blocks) && blocks.add(kCostly));
        TEST_ASSERT_TRUE(host->add("level", level));
        TEST_ASSERT_TRUE(host->add("pump", pump));
        TEST_ASSERT_TRUE(host->add("guard", guard));
        controller.reset(
            new plc::Controller(clock, io, watchdog, blocks, config, host.get()));
    }

    plc::Controller& plc() { return *controller; }

    plc::LoadResult load(const std::vector<uint8_t>& bytes)
    {
        kept.push_back(bytes);
        return controller->load(kept.back().data(), kept.back().size());
    }
    plc::LoadResult load(const pb::ProgramBuilder& builder) { return load(builder.build().bytes); }

    // One cycle of the controller alone; io.log holds the writes of this cycle.
    void scan()
    {
        io.clearLog();
        controller->scan();
    }
    // One period later: a cycle, then one service pass.
    void cycle(int count = 1)
    {
        for (int i = 0; i < count; ++i) {
            clock.advanceMs(config.periodMs);
            scan();
            host->serviceAll();
        }
    }
    // One period later: a service pass, then a cycle which sees its results.
    void serviceThenScan()
    {
        clock.advanceMs(config.periodMs);
        host->serviceAll();
        scan();
    }

    // Loads the program, prepares the components in STOP and starts.
    void bootStop(const pb::ProgramBuilder& builder = program())
    {
        const plc::LoadResult result = load(builder);
        char message[96];
        std::snprintf(message, sizeof(message), "program refused: error %d at %lu",
                      static_cast<int>(result.error),
                      static_cast<unsigned long>(result.position));
        TEST_ASSERT_TRUE_MESSAGE(result.ok(), message);
        cycle(3);
        expect(plc::State::kStop, __LINE__);
    }
    void bootRun(const pb::ProgramBuilder& builder = program())
    {
        bootStop(builder);
        controller->requestRun();
        cycle(3);
        expect(plc::State::kRun, __LINE__);
    }

    void expect(plc::State state, int line)
    {
        char message[96];
        std::snprintf(message, sizeof(message), "expected %s, got %s (fault %d)",
                      ct::stateName(state), ct::stateName(controller->state()),
                      static_cast<int>(controller->fault().code));
        UNITY_TEST_ASSERT(controller->state() == state, static_cast<UNITY_LINE_TYPE>(line),
                          message);
    }

    uint8_t q(int index) const { return io.outputs.bits[index]; }
    int16_t qw(int index) const { return io.outputs.words[index]; }
    int32_t data(int index) const { return controller->memory().data[index]; }
    int32_t pin(int instance, int number) const
    {
        return controller->memory().pins[instance][number];
    }
};

}  // namespace cp
