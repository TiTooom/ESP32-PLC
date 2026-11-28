// Virtual machine: execution faults, invalid programs and binaries corrupted after load.
#include <plc/memory.h>
#include <plc/program.h>
#include <plc/vm.h>
#include <unity.h>

#include <cstdio>
#include <vector>

#include "../common/vm_fixture.h"

namespace op = pb::op;
using pb::ins;
using pb::load;
using pb::push;
using pb::store;
using vmt::rig;

void setUp() {}
void tearDown() {}

static void test_division_by_zero()
{
    for (int32_t x : {0, 1, -1, static_cast<int>(INT32_MIN)}) {
        vmt::expectFault({push(x), push(0), ins(op::DIV)}, plc::ExecError::kDivisionByZero,
                         plc::ExecError::kDivisionByZero, "DIV by zero", __LINE__);
        vmt::expectFault({push(x), push(0), ins(op::MOD)}, plc::ExecError::kDivisionByZero,
                         plc::ExecError::kDivisionByZero, "MOD by zero", __LINE__);
    }
}

static void test_fault_stops_blocks_too()
{
    pb::ProgramBuilder builder = vmt::resources(
        {push(1), push(0), ins(op::DIV), ins(op::DROP), pb::call(0), push(1), store(pb::kQ, 0),
         pb::end()});
    builder.blocks = {fx::probeEntry()};
    rig().load(builder, __LINE__);
    const plc::ExecResult result = rig().run();
    TEST_ASSERT_TRUE(result.error == plc::ExecError::kDivisionByZero);
    TEST_ASSERT_EQUAL_UINT16(2, result.instruction);
    TEST_ASSERT_EQUAL_INT32(0, rig().memory.pins[0][fx::kProbeCalls]);
    TEST_ASSERT_EQUAL_UINT8(0, rig().memory.output.bits[0]);
}

static void test_fault_deep_in_a_program()
{
    std::vector<pb::Instruction> code(3995, ins(op::NOP));
    for (const pb::Instruction& instruction :
         {push(1), push(0), ins(op::DIV), ins(op::DROP), pb::end()}) {
        code.push_back(instruction);
    }
    TEST_ASSERT_EQUAL_UINT32(4000, code.size());
    rig().load(vmt::resources(code), __LINE__);
    const plc::ExecResult result = rig().run();
    TEST_ASSERT_TRUE(result.error == plc::ExecError::kDivisionByZero);
    TEST_ASSERT_EQUAL_UINT16(3997, result.instruction);
}

static void test_fault_on_a_branch_not_taken()
{
    rig().load(vmt::resources({push(0), pb::jz(6), push(1), push(0), ins(op::DIV),
                               ins(op::DROP), pb::end()}),
               __LINE__);
    vmt::runOk(__LINE__);
}

static void test_scan_works_again_after_a_fault()
{
    rig().load(vmt::resources({push(100), load(pb::kIW, 0), ins(op::DIV), store(pb::kD, 0),
                               pb::end()}),
               __LINE__);
    plc::ExecResult result = rig().run();
    TEST_ASSERT_FALSE(result.ok());
    TEST_ASSERT_EQUAL_UINT16(2, result.instruction);
    rig().memory.input.words[0] = 5;
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(20, rig().memory.data[0]);
}

// ---- no valid program

static void test_program_never_loaded()
{
    static plc::Memory memory;
    const plc::Program program;
    const plc::ExecResult result = plc::run(program, memory, 0);
    TEST_ASSERT_TRUE(result.error == plc::ExecError::kInternal);
    TEST_ASSERT_FALSE(result.ok());
}

static void test_program_with_a_refused_load()
{
    rig().load(vmt::resources({push(1), store(pb::kQ, 0), pb::end()}), __LINE__);
    pb::Binary bad = vmt::resources({push(1), store(pb::kQ, 0), pb::end()}).build();
    bad.setU8(pb::header::kRetainedBits + 1, 1);  // more than the memory bits
    bad.fixCrc();
    const uint8_t* data = rig().buffer.assign(bad.bytes.data(), bad.size());
    TEST_ASSERT_FALSE(rig().program.load(data, bad.size(), rig().blocks).ok());
    const plc::ExecResult result = rig().run();
    TEST_ASSERT_TRUE(result.error == plc::ExecError::kInternal);
    TEST_ASSERT_EQUAL_UINT8(0, rig().memory.output.bits[0]);
}

// ---- binary changed after a successful load
// The program is a view on the binary: run() must report kInternal, not leave bounds.

static void patch(size_t index, const pb::Instruction& instruction)
{
    uint8_t* at = rig().live + pb::Binary::instructionOffset(index);
    const uint32_t c = static_cast<uint32_t>(instruction.c);
    at[0] = instruction.opcode;
    at[1] = instruction.a;
    at[2] = static_cast<uint8_t>(instruction.b & 0xFFu);
    at[3] = static_cast<uint8_t>(instruction.b >> 8);
    for (int i = 0; i < 4; ++i) {
        at[4 + i] = static_cast<uint8_t>(c >> (8 * i));
    }
}

static void expectInternal(const pb::ProgramBuilder& builder, size_t index,
                           const pb::Instruction& corrupted, int line)
{
    rig().load(builder, line);
    patch(index, corrupted);
    const plc::ExecResult result = rig().run();
    char message[128];
    std::snprintf(message, sizeof(message),
                  "opcode 0x%02X a=%u b=%u c=%ld at %lu: got error %d", corrupted.opcode,
                  corrupted.a, corrupted.b, static_cast<long>(corrupted.c),
                  static_cast<unsigned long>(index), static_cast<int>(result.error));
    UNITY_TEST_ASSERT(result.error == plc::ExecError::kInternal,
                      static_cast<UNITY_LINE_TYPE>(line), message);
}

#define EXPECT_INTERNAL(builder, index, instruction) \
    expectInternal((builder), (index), (instruction), __LINE__)

static pb::ProgramBuilder oneBlock(std::vector<pb::Instruction> code)
{
    pb::ProgramBuilder builder = vmt::resources(std::move(code));
    builder.blocks = {fx::probeEntry()};
    builder.strings = {{4, "ab"}, {4, "cd"}};
    return builder;
}

static void test_corrupted_opcode()
{
    const pb::ProgramBuilder builder = oneBlock({ins(op::NOP), pb::end()});
    for (uint8_t code : {0x02, 0x17, 0x54, 0x93, 0xA2, 0xFF}) {
        EXPECT_INTERNAL(builder, 0, ins(code));
    }
}

static void test_corrupted_load()
{
    const pb::ProgramBuilder builder =
        oneBlock({load(pb::kD, 0), ins(op::DROP), pb::end()});
    for (uint8_t area : {6, 7, 255}) {
        EXPECT_INTERNAL(builder, 0, load(area, 0));
    }
    for (uint8_t area = 0; area <= 5; ++area) {
        EXPECT_INTERNAL(builder, 0, load(area, 512));
        EXPECT_INTERNAL(builder, 0, load(area, 0xFFFF));
    }
}

static void test_corrupted_store()
{
    const pb::ProgramBuilder builder = oneBlock({push(1), store(pb::kD, 0), pb::end()});
    for (uint8_t area : {pb::kI, pb::kIW, pb::kS, static_cast<uint8_t>(255)}) {
        EXPECT_INTERNAL(builder, 1, store(area, 0));
    }
    for (uint8_t area : {pb::kQ, pb::kM, pb::kQW, pb::kD}) {
        EXPECT_INTERNAL(builder, 1, store(area, 512));
        EXPECT_INTERNAL(builder, 1, store(area, 0xFFFF));
    }
}

static void test_corrupted_block_operands()
{
    const pb::ProgramBuilder set = oneBlock({push(1), pb::setPin(0, 0), pb::end()});
    const pb::ProgramBuilder get = oneBlock({pb::getPin(2, 0), ins(op::DROP), pb::end()});
    const pb::ProgramBuilder call = oneBlock({pb::call(0), pb::end()});
    for (uint8_t pin : {8, 16, 255}) {
        EXPECT_INTERNAL(set, 1, pb::setPin(pin, 0));
        EXPECT_INTERNAL(get, 0, pb::getPin(pin, 0));
    }
    for (uint16_t instance : {64, 0xFFFF}) {
        EXPECT_INTERNAL(set, 1, pb::setPin(0, instance));
        EXPECT_INTERNAL(get, 0, pb::getPin(2, instance));
        EXPECT_INTERNAL(call, 0, pb::call(instance));
    }
}

static void test_corrupted_string_operands()
{
    const pb::ProgramBuilder copy = oneBlock({pb::scopy(0, 1), pb::end()});
    const pb::ProgramBuilder equal = oneBlock({pb::seq(0, 1), ins(op::DROP), pb::end()});
    for (int32_t index : {32, 0xFFFF, -1, static_cast<int>(INT32_MIN),
                          static_cast<int>(INT32_MAX)}) {
        EXPECT_INTERNAL(copy, 0, pb::scopy(0, index));
        EXPECT_INTERNAL(equal, 0, pb::seq(0, index));
    }
    for (uint16_t index : {32, 0xFFFF}) {
        EXPECT_INTERNAL(copy, 0, pb::scopy(index, 1));
        EXPECT_INTERNAL(equal, 0, pb::seq(index, 1));
    }
}

static void test_corrupted_stack_underflow()
{
    const pb::ProgramBuilder builder = oneBlock({push(1), ins(op::DROP), pb::end()});
    for (const pb::OpInfo& info : pb::kOps) {
        if (info.pops == 0) {
            continue;
        }
        pb::Instruction instruction = ins(info.code);
        if (info.code == op::STORE) {
            instruction = store(pb::kD, 0);
        } else if (info.code == op::JZ) {
            instruction = pb::jz(2);
        } else if (info.code == op::SETPIN) {
            instruction = pb::setPin(0, 0);
        }
        // The first instruction now pops from an empty stack.
        EXPECT_INTERNAL(builder, 0, instruction);
        if (info.pops > 1) {
            // One value on the stack where more are needed.
            EXPECT_INTERNAL(builder, 1, instruction);
        }
    }
}

static void test_corrupted_stack_overflow()
{
    std::vector<pb::Instruction> code(33, ins(op::NOP));
    code.push_back(pb::end());
    const pb::Instruction growing[] = {push(1), load(pb::kD, 0), pb::getPin(2, 0),
                                       pb::seq(0, 1)};
    for (const pb::Instruction& instruction : growing) {
        rig().load(oneBlock(code), __LINE__);
        for (size_t i = 0; i < 33; ++i) {
            patch(i, instruction);
        }
        TEST_ASSERT_TRUE(rig().run().error == plc::ExecError::kInternal);
    }
    rig().load(oneBlock(code), __LINE__);
    patch(0, push(1));
    for (size_t i = 1; i < 33; ++i) {
        patch(i, ins(op::DUP));
    }
    TEST_ASSERT_TRUE(rig().run().error == plc::ExecError::kInternal);
}

static void test_corrupted_missing_end()
{
    EXPECT_INTERNAL(oneBlock({ins(op::NOP), pb::end()}), 1, ins(op::NOP));
}

static void test_corrupted_jump_out_of_code()
{
    const pb::ProgramBuilder jump = oneBlock({pb::jmp(1), pb::end()});
    const pb::ProgramBuilder branch = oneBlock({push(0), pb::jz(2), pb::end()});
    for (int32_t target : {2, 3, 4000, 0x10001, -1, static_cast<int>(INT32_MIN),
                           static_cast<int>(INT32_MAX)}) {
        EXPECT_INTERNAL(jump, 0, pb::jmp(target));
        if (target != 2) {  // 2 is the END of the second program
            EXPECT_INTERNAL(branch, 1, pb::jz(target));
        }
    }
}

// Both loops end by themselves after three turns, so a machine that follows a backward
// jump fails the test without hanging.
static void test_corrupted_backward_jump()
{
    // D0 += 1; while D0 < 3 go back.
    const pb::ProgramBuilder loop = oneBlock(
        {load(pb::kD, 0), push(1), ins(op::ADD), ins(op::DUP), store(pb::kD, 0), push(3),
         ins(op::LT), pb::jz(9), pb::jmp(9), pb::end()});
    EXPECT_INTERNAL(loop, 8, pb::jmp(0));
    // D0 += 1; go back while D0 >= 3 is false.
    const pb::ProgramBuilder branch = oneBlock(
        {load(pb::kD, 0), push(1), ins(op::ADD), ins(op::DUP), store(pb::kD, 0), push(3),
         ins(op::GE), pb::jz(8), pb::end()});
    EXPECT_INTERNAL(branch, 7, pb::jz(0));
}

static void test_corrupted_jump_to_itself()
{
    // A self jump with a false condition would pop an empty stack on the second turn.
    EXPECT_INTERNAL(oneBlock({push(0), pb::jz(2), pb::end()}), 1, pb::jz(1));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_division_by_zero);
    RUN_TEST(test_fault_stops_blocks_too);
    RUN_TEST(test_fault_deep_in_a_program);
    RUN_TEST(test_fault_on_a_branch_not_taken);
    RUN_TEST(test_scan_works_again_after_a_fault);
    RUN_TEST(test_program_never_loaded);
    RUN_TEST(test_program_with_a_refused_load);
    RUN_TEST(test_corrupted_opcode);
    RUN_TEST(test_corrupted_load);
    RUN_TEST(test_corrupted_store);
    RUN_TEST(test_corrupted_block_operands);
    RUN_TEST(test_corrupted_string_operands);
    RUN_TEST(test_corrupted_stack_underflow);
    RUN_TEST(test_corrupted_stack_overflow);
    RUN_TEST(test_corrupted_missing_end);
    RUN_TEST(test_corrupted_jump_out_of_code);
    RUN_TEST(test_corrupted_backward_jump);
    RUN_TEST(test_corrupted_jump_to_itself);
    return UNITY_END();
}
