// Loads a built program and runs it on a fresh memory image.
#pragma once

#include <plc/block.h>
#include <plc/memory.h>
#include <plc/program.h>
#include <plc/vm.h>
#include <unity.h>

#include <cstdio>
#include <vector>

#include "guarded_buffer.h"
#include "program_builder.h"
#include "test_blocks.h"

namespace vmt {

struct Rig {
    plc::BlockRegistry blocks;
    fx::FakeResolver resolver;
    plc::Program program;
    plc::Memory memory;
    GuardedBuffer buffer;
    uint8_t* live = nullptr;  // the loaded binary, which the program reads

    Rig()
    {
        blocks.add(fx::kProbe);
        blocks.add(fx::kFull);
        blocks.add(fx::kTyped);
    }

    void load(const pb::ProgramBuilder& builder, int line)
    {
        const pb::Binary binary = builder.build();
        live = buffer.assign(binary.bytes.data(), binary.size());
        const plc::LoadResult result = program.load(live, binary.size(), blocks, &resolver);
        char message[96];
        std::snprintf(message, sizeof(message), "program refused: error %d at position %lu",
                      static_cast<int>(result.error),
                      static_cast<unsigned long>(result.position));
        UNITY_TEST_ASSERT(result.ok(), static_cast<UNITY_LINE_TYPE>(line), message);
        memory.reset(program);
        memory.input = plc::InputImage{};  // reset keeps it: clear what a test left
    }

    plc::ExecResult run(uint32_t nowMs = 0) { return plc::run(program, memory, nowMs); }
};

inline Rig& rig()
{
    static Rig instance;
    return instance;
}

// A program with a few cells in every area.
inline pb::ProgramBuilder resources(std::vector<pb::Instruction> code)
{
    pb::ProgramBuilder builder = pb::programWith(std::move(code));
    builder.inputBits = 8;
    builder.outputBits = 8;
    builder.memoryBits = 8;
    builder.inputWords = 4;
    builder.outputWords = 4;
    builder.data.assign(8, 0);
    return builder;
}

inline void runOk(int line, uint32_t nowMs = 0)
{
    const plc::ExecResult result = rig().run(nowMs);
    char message[80];
    std::snprintf(message, sizeof(message), "execution fault %d at instruction %u",
                  static_cast<int>(result.error), static_cast<unsigned>(result.instruction));
    UNITY_TEST_ASSERT(result.ok() && result.error == plc::ExecError::kNone,
                      static_cast<UNITY_LINE_TYPE>(line), message);
}

// Runs the instructions and returns the value left on top of the stack.
// The instructions must leave exactly one value.
inline int32_t eval(std::vector<pb::Instruction> code, int line)
{
    code.push_back(pb::store(pb::kD, 0));
    code.push_back(pb::end());
    rig().load(resources(std::move(code)), line);
    runOk(line);
    return rig().memory.data[0];
}

inline void expectValue(int32_t expected, std::vector<pb::Instruction> code, const char* what,
                        int line)
{
    const int32_t actual = eval(std::move(code), line);
    UNITY_TEST_ASSERT_EQUAL_INT32(expected, actual, static_cast<UNITY_LINE_TYPE>(line), what);
}

inline void expectUnary(uint8_t opcode, int32_t x, int32_t expected, int line)
{
    char what[96];
    std::snprintf(what, sizeof(what), "opcode 0x%02X on %ld", opcode, static_cast<long>(x));
    expectValue(expected, {pb::push(x), pb::ins(opcode)}, what, line);
}

// y is the top of the stack.
inline void expectBinary(uint8_t opcode, int32_t x, int32_t y, int32_t expected, int line)
{
    char what[96];
    std::snprintf(what, sizeof(what), "opcode 0x%02X on x=%ld y=%ld", opcode,
                  static_cast<long>(x), static_cast<long>(y));
    expectValue(expected, {pb::push(x), pb::push(y), pb::ins(opcode)}, what, line);
}

// The program must fault on the last of the instructions and do nothing afterwards.
inline void expectFault(std::vector<pb::Instruction> code, plc::ExecError first,
                        plc::ExecError second, const char* what, int line)
{
    const uint16_t expectedIndex = static_cast<uint16_t>(code.size() + 1);
    std::vector<pb::Instruction> all = {pb::push(111), pb::store(pb::kD, 1)};
    all.insert(all.end(), code.begin(), code.end());
    // The faulting instruction would leave one value; this store must not happen.
    all.push_back(pb::store(pb::kD, 2));
    all.push_back(pb::end());
    rig().load(resources(all), line);
    rig().memory.data[2] = 222;
    const plc::ExecResult result = rig().run();
    char message[160];
    std::snprintf(message, sizeof(message), "%s: got error %d at instruction %u", what,
                  static_cast<int>(result.error), static_cast<unsigned>(result.instruction));
    UNITY_TEST_ASSERT(result.error == first || result.error == second,
                      static_cast<UNITY_LINE_TYPE>(line), message);
    UNITY_TEST_ASSERT(!result.ok(), static_cast<UNITY_LINE_TYPE>(line), message);
    UNITY_TEST_ASSERT(result.instruction == expectedIndex, static_cast<UNITY_LINE_TYPE>(line),
                      message);
    UNITY_TEST_ASSERT(rig().memory.data[1] == 111, static_cast<UNITY_LINE_TYPE>(line),
                      "instructions before the fault were lost");
    UNITY_TEST_ASSERT(rig().memory.data[2] == 222, static_cast<UNITY_LINE_TYPE>(line),
                      "the program continued after the fault");
}

}  // namespace vmt

#define EXPECT_UNARY(opcode, x, expected) \
    vmt::expectUnary(pb::op::opcode, (x), (expected), __LINE__)
#define EXPECT_BINARY(opcode, x, y, expected) \
    vmt::expectBinary(pb::op::opcode, (x), (y), (expected), __LINE__)
