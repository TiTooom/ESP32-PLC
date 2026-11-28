// A controller on fake ports, test blocks and the programs the controller suites run.
#pragma once

#include <plc/controller.h>
#include <plc/standard_blocks.h>
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <list>
#include <memory>
#include <vector>

#include "fake_ports.h"
#include "program_builder.h"
#include "test_blocks.h"

namespace ct {

// ---- test blocks

inline FakeClock*& slowClock()
{
    static FakeClock* clock = nullptr;
    return clock;
}

// SLOW: advances the clock by DUR microseconds, to simulate execution time.
constexpr uint32_t kSlowKey = 0x200;
inline void slowStep(void*, int32_t* pins, uint32_t)
{
    if (slowClock() != nullptr && pins[0] > 0) {
        slowClock()->advanceUs(static_cast<uint32_t>(pins[0]));
    }
}
inline const plc::PinInfo kSlowPins[] = {{"DUR", fx::valueType(pb::kDint), fx::kIn}};
inline const plc::BlockType kSlow = {kSlowKey, 1, "SLOW", kSlowPins, 1, 0, &slowStep, 0};

// FRAGILE: a test may remove its step function to provoke an internal fault.
constexpr uint32_t kFragileKey = 0x201;
inline void fragileStep(void*, int32_t*, uint32_t) {}
inline plc::BlockType& fragileType()
{
    static plc::BlockType type = {kFragileKey, 1, "FRAGILE", nullptr, 0, 0, &fragileStep, 0};
    return type;
}

// ---- configuration

// Safe values no test program produces, up to the last bit and word.
inline plc::OutputImage safeImage()
{
    plc::OutputImage image = {};
    image.bits[5] = 1;
    image.bits[plc::kMaxBits - 1] = 1;
    image.words[2] = -123;
    image.words[plc::kMaxWords - 1] = 777;
    return image;
}

// Period 10 ms, overrun limit 3, I/O failure limit 3, no automatic start.
inline plc::ControllerConfig defaultConfig()
{
    plc::ControllerConfig config;
    config.periodMs = 10;
    config.overrunLimit = 3;
    config.ioFailureLimit = 3;
    config.autoStart = false;
    config.safeOutputs = safeImage();
    return config;
}

inline plc::ControllerConfig autoStartConfig()
{
    plc::ControllerConfig config = defaultConfig();
    config.autoStart = true;
    return config;
}

inline bool sameImage(const plc::OutputImage& a, const plc::OutputImage& b)
{
    return std::memcmp(a.bits, b.bits, sizeof(a.bits)) == 0 &&
           std::memcmp(a.words, b.words, sizeof(a.words)) == 0;
}

// ---- the plant program
//
// Q0 = I0, Q1 = 1, QW0 = IW0, QW1 = D0 (scans run since the start), QW2 = tag,
// QW3 = D2 (rising edges of I3).
// D1 starts at 1000 and counts like D0. D3 and D4 are the time seen by a block before
// and after SLOW, which lasts IW1 microseconds.
// Then: I1 divides by zero, I2 overflows a REAL.
inline pb::ProgramBuilder plant(int32_t tag = 1)
{
    namespace op = pb::op;
    using pb::ins;
    using pb::load;
    using pb::push;
    using pb::store;

    std::vector<pb::Instruction> code = {
        load(pb::kI, 0), store(pb::kQ, 0), push(1), store(pb::kQ, 1),
        load(pb::kIW, 0), store(pb::kQW, 0),
        load(pb::kD, 0), push(1), ins(op::ADD), store(pb::kD, 0),
        load(pb::kD, 1), push(1), ins(op::ADD), store(pb::kD, 1),
        load(pb::kD, 0), store(pb::kQW, 1),
        push(tag), store(pb::kQW, 2),
        // CTU on I3
        load(pb::kI, 3), pb::setPin(0, 1), push(30000), pb::setPin(2, 1), pb::call(1),
        pb::getPin(4, 1), store(pb::kD, 2), load(pb::kD, 2), store(pb::kQW, 3),
        // probe, slow block, probe
        pb::call(2), pb::getPin(fx::kProbeNow, 2), store(pb::kD, 3),
        load(pb::kIW, 1), pb::setPin(0, 0), pb::call(0),
        pb::call(3), pb::getPin(fx::kProbeNow, 3), store(pb::kD, 4),
    };
    const auto skipUnless = [&code](uint16_t input, std::vector<pb::Instruction> body) {
        code.push_back(load(pb::kI, input));
        code.push_back(pb::jz(static_cast<int32_t>(code.size() + 1 + body.size())));
        code.insert(code.end(), body.begin(), body.end());
    };
    skipUnless(1, {push(1), push(0), ins(op::DIV), ins(op::DROP)});
    skipUnless(2, {pb::pushReal(3.0e38f), pb::pushReal(10.0f), ins(op::FMUL), ins(op::DROP)});
    code.push_back(pb::end());

    pb::ProgramBuilder builder = pb::programWith(code);
    builder.inputBits = 8;
    builder.outputBits = 8;
    builder.memoryBits = 8;
    builder.inputWords = 4;
    builder.outputWords = 4;
    builder.data = {0, 1000, 0, 0, 0, 0, 0, 0};
    builder.blocks = {{kSlowKey, 1, ""}, {4 /* CTU */, 1, ""}, fx::probeEntry(),
                      fx::probeEntry()};
    return builder;
}

// Index of the first instruction with this opcode.
inline uint16_t indexOf(const pb::ProgramBuilder& builder, uint8_t opcode)
{
    for (size_t i = 0; i < builder.code.size(); ++i) {
        if (builder.code[i].opcode == opcode) return static_cast<uint16_t>(i);
    }
    return 0xFFFF;
}

// ---- bench

inline const char* stateName(plc::State state)
{
    switch (state) {
        case plc::State::kStarting: return "STARTING";
        case plc::State::kStop: return "STOP";
        case plc::State::kRun: return "RUN";
        case plc::State::kFault: return "FAULT";
    }
    return "?";
}

// Large object: allocated on the heap.
struct Bench {
    FakeClock clock;
    FakeIo io{clock};
    FakeWatchdog watchdog;
    plc::BlockRegistry blocks;
    plc::ControllerConfig config;
    std::unique_ptr<plc::Controller> controller;
    // Buffers given to load stay alive: only some tests overwrite them.
    std::list<std::vector<uint8_t>> kept;

    explicit Bench(const plc::ControllerConfig& setup) : config(setup)
    {
        slowClock() = &clock;
        fragileType().step = &fragileStep;
        const bool registered = plc::registerStandardBlocks(blocks) && blocks.add(fx::kProbe) &&
                                blocks.add(kSlow) && blocks.add(fragileType());
        TEST_ASSERT_TRUE_MESSAGE(registered, "block registration failed");
        controller.reset(new plc::Controller(clock, io, watchdog, blocks, config));
    }
    ~Bench() { slowClock() = nullptr; }

    plc::Controller& plc() { return *controller; }

    plc::LoadResult load(const std::vector<uint8_t>& bytes)
    {
        kept.push_back(bytes);
        return controller->load(kept.back().data(), kept.back().size());
    }
    plc::LoadResult load(const pb::ProgramBuilder& builder) { return load(builder.build().bytes); }

    // One cycle; io.log holds the writes of this cycle only.
    void scan()
    {
        io.clearLog();
        controller->scan();
    }
    void scans(int count)
    {
        for (int i = 0; i < count; ++i) scan();
    }

    plc::State state() const { return controller->state(); }
    plc::FaultCode faultCode() const { return controller->fault().code; }
    const plc::Memory& memory() const { return controller->memory(); }
    plc::ScanStats stats() const { return controller->stats(); }
    int32_t data(size_t index) const { return controller->memory().data[index]; }
};

inline std::unique_ptr<Bench>& slot()
{
    static std::unique_ptr<Bench> instance;
    return instance;
}

inline Bench& reset(const plc::ControllerConfig& config = defaultConfig())
{
    slot().reset();
    slot().reset(new Bench(config));
    return *slot();
}

inline Bench& bench() { return *slot(); }

// ---- assertions

inline void expectState(plc::State expected, const char* what, int line)
{
    const plc::State actual = bench().state();
    char message[200];
    std::snprintf(message, sizeof(message), "%s: expected %s, got %s (fault code %d)", what,
                  stateName(expected), stateName(actual), static_cast<int>(bench().faultCode()));
    UNITY_TEST_ASSERT(actual == expected, static_cast<UNITY_LINE_TYPE>(line), message);
}

inline void expectFault(plc::FaultCode expected, int line)
{
    expectState(plc::State::kFault, "fault expected", line);
    UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(expected),
                                static_cast<int>(bench().faultCode()),
                                static_cast<UNITY_LINE_TYPE>(line), "wrong fault code");
}

inline void expectNoFault(int line)
{
    const plc::Fault fault = bench().plc().fault();
    UNITY_TEST_ASSERT(fault.code == plc::FaultCode::kNone, static_cast<UNITY_LINE_TYPE>(line),
                      "a fault code is set");
    UNITY_TEST_ASSERT_EQUAL_UINT16(0, fault.instruction, static_cast<UNITY_LINE_TYPE>(line),
                                   "a fault instruction is set");
}

// The cycle wrote something, only safe values, and the last write succeeded.
inline void expectSafeScan(int line)
{
    const FakeIo& io = bench().io;
    UNITY_TEST_ASSERT(!io.log.empty(), static_cast<UNITY_LINE_TYPE>(line),
                      "the cycle wrote no output");
    for (const FakeIo::Write& write : io.log) {
        UNITY_TEST_ASSERT(sameImage(write.image, bench().config.safeOutputs),
                          static_cast<UNITY_LINE_TYPE>(line), "outputs written are not safe");
    }
    UNITY_TEST_ASSERT(sameImage(io.outputs, bench().config.safeOutputs),
                      static_cast<UNITY_LINE_TYPE>(line), "the physical outputs are not safe");
}

// The last write attempted in this cycle holds the safe values (it may have failed).
inline void expectLastWriteSafe(int line)
{
    const FakeIo& io = bench().io;
    UNITY_TEST_ASSERT(!io.log.empty(), static_cast<UNITY_LINE_TYPE>(line),
                      "the cycle wrote no output");
    UNITY_TEST_ASSERT(sameImage(io.log.back().image, bench().config.safeOutputs),
                      static_cast<UNITY_LINE_TYPE>(line), "the last write is not safe");
}

// The cycle wrote the plant image once, with this tag.
inline void expectPlantOutputs(int32_t tag, int line)
{
    const FakeIo& io = bench().io;
    UNITY_TEST_ASSERT_EQUAL_INT(1, static_cast<int>(io.log.size()),
                                static_cast<UNITY_LINE_TYPE>(line), "one write expected");
    const plc::OutputImage& image = io.log.back().image;
    UNITY_TEST_ASSERT_EQUAL_INT(tag, image.words[2], static_cast<UNITY_LINE_TYPE>(line),
                                "tag of the running program");
    UNITY_TEST_ASSERT_EQUAL_INT(1, image.bits[1], static_cast<UNITY_LINE_TYPE>(line),
                                "Q1 of the plant program");
    UNITY_TEST_ASSERT(sameImage(image, bench().memory().output),
                      static_cast<UNITY_LINE_TYPE>(line),
                      "the written image is not the program image");
}

// ---- scenarios

inline void loadPlant(int32_t tag, int line)
{
    const plc::LoadResult result = bench().load(plant(tag));
    char message[96];
    std::snprintf(message, sizeof(message), "plant refused: error %d at %lu",
                  static_cast<int>(result.error), static_cast<unsigned long>(result.position));
    UNITY_TEST_ASSERT(result.ok(), static_cast<UNITY_LINE_TYPE>(line), message);
}

// Load the plant and make the first cycle: STOP.
inline void bootPlant(int line)
{
    loadPlant(1, line);
    bench().scan();
    expectState(plc::State::kStop, "after the first cycle", line);
}

// Request RUN and make one cycle.
inline void startRun(int line)
{
    bench().plc().requestRun();
    bench().scan();
    expectState(plc::State::kRun, "after a run request", line);
}

inline void bootRun(int line)
{
    bootPlant(line);
    startRun(line);
}

// From RUN to FAULT through a division by zero; the input is cleared afterwards.
inline void provokeDivisionFault(int line)
{
    bench().io.inputs.bits[1] = 1;
    bench().scan();
    bench().io.inputs.bits[1] = 0;
    expectFault(plc::FaultCode::kDivisionByZero, line);
}

}  // namespace ct

#define EXPECT_STATE(expected) ct::expectState(plc::State::expected, "state", __LINE__)
#define EXPECT_FAULT(expected) ct::expectFault(plc::FaultCode::expected, __LINE__)
#define EXPECT_NO_FAULT() ct::expectNoFault(__LINE__)
#define EXPECT_SAFE_SCAN() ct::expectSafeScan(__LINE__)
#define EXPECT_LAST_WRITE_SAFE() ct::expectLastWriteSafe(__LINE__)
#define EXPECT_PLANT_OUTPUTS(tag) ct::expectPlantOutputs((tag), __LINE__)
