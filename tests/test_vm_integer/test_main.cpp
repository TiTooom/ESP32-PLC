// Virtual machine: data movement, logic, integer arithmetic, comparisons and jumps.
#include <plc/config.h>
#include <plc/memory.h>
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

static constexpr int32_t kMin = INT32_MIN;
static constexpr int32_t kMax = INT32_MAX;

void setUp() {}
void tearDown() {}

static void runProgram(std::vector<pb::Instruction> code, int line)
{
    code.push_back(pb::end());
    rig().load(vmt::resources(code), line);
    vmt::runOk(line);
}

static void test_nop_and_end()
{
    runProgram({ins(op::NOP), ins(op::NOP)}, __LINE__);
    TEST_ASSERT_EQUAL_INT32(0, rig().memory.data[0]);
}

static void test_end_stops_the_scan()
{
    // The first exit is taken; the code behind it must not run.
    rig().load(vmt::resources({push(1), pb::jz(5), push(1), store(pb::kD, 0), pb::end(), push(2),
                               store(pb::kD, 0), pb::end()}),
               __LINE__);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(1, rig().memory.data[0]);
}

static void test_push()
{
    for (int32_t value : {0, 1, -1, 0x12345678, kMin, kMax}) {
        vmt::expectValue(value, {push(value)}, "PUSH", __LINE__);
    }
}

// ---- LOAD and STORE

static void test_load_bits()
{
    rig().load(vmt::resources({load(pb::kI, 7), store(pb::kD, 0), load(pb::kQ, 7),
                               store(pb::kD, 1), load(pb::kM, 7), store(pb::kD, 2),
                               load(pb::kI, 0), store(pb::kD, 3), pb::end()}),
               __LINE__);
    plc::Memory& memory = rig().memory;
    memory.input.bits[7] = 1;
    memory.output.bits[7] = 1;
    memory.memoryBits[7] = 1;
    memory.data[3] = 99;
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(1, memory.data[0]);
    TEST_ASSERT_EQUAL_INT32(1, memory.data[1]);
    TEST_ASSERT_EQUAL_INT32(1, memory.data[2]);
    TEST_ASSERT_EQUAL_INT32(0, memory.data[3]);
}

static void test_load_bits_push_0_or_1()
{
    rig().load(vmt::resources({load(pb::kI, 1), store(pb::kD, 0), load(pb::kQ, 1),
                               store(pb::kD, 1), load(pb::kM, 1), store(pb::kD, 2), pb::end()}),
               __LINE__);
    plc::Memory& memory = rig().memory;
    for (int raw : {0, 1, 2, 0x7F, 0x80, 0xFF, 0}) {
        const uint8_t byte = static_cast<uint8_t>(raw);
        memory.input.bits[1] = byte;
        memory.output.bits[1] = byte;
        memory.memoryBits[1] = byte;
        vmt::runOk(__LINE__);
        for (int cell = 0; cell < 3; ++cell) {
            TEST_ASSERT_EQUAL_INT32(raw != 0 ? 1 : 0, memory.data[cell]);
        }
    }
}

static void test_load_words_are_sign_extended()
{
    rig().load(vmt::resources({load(pb::kIW, 0), store(pb::kD, 0), load(pb::kIW, 3),
                               store(pb::kD, 1), load(pb::kQW, 0), store(pb::kD, 2),
                               load(pb::kQW, 3), store(pb::kD, 3), pb::end()}),
               __LINE__);
    plc::Memory& memory = rig().memory;
    memory.input.words[0] = -1;
    memory.input.words[3] = INT16_MIN;
    memory.output.words[0] = -2;
    memory.output.words[3] = INT16_MAX;
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(-1, memory.data[0]);
    TEST_ASSERT_EQUAL_INT32(-32768, memory.data[1]);
    TEST_ASSERT_EQUAL_INT32(-2, memory.data[2]);
    TEST_ASSERT_EQUAL_INT32(32767, memory.data[3]);
}

static void test_load_data_keeps_32_bits()
{
    rig().load(vmt::resources({load(pb::kD, 7), store(pb::kD, 0), pb::end()}), __LINE__);
    rig().memory.data[7] = kMin + 5;
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(kMin + 5, rig().memory.data[0]);
}

static void test_store_bits_become_0_or_1()
{
    for (int32_t value : {1, 2, -1, 0x100, 0x10000, kMin, kMax, 0}) {
        runProgram({push(value), store(pb::kQ, 3), push(value), store(pb::kM, 3)}, __LINE__);
        const uint8_t expected = value != 0 ? 1 : 0;
        TEST_ASSERT_EQUAL_UINT8(expected, rig().memory.output.bits[3]);
        TEST_ASSERT_EQUAL_UINT8(expected, rig().memory.memoryBits[3]);
        TEST_ASSERT_EQUAL_UINT8(0, rig().memory.output.bits[2]);
        TEST_ASSERT_EQUAL_UINT8(0, rig().memory.output.bits[4]);
        TEST_ASSERT_EQUAL_UINT8(0, rig().memory.memoryBits[2]);
        TEST_ASSERT_EQUAL_UINT8(0, rig().memory.memoryBits[4]);
    }
}

static void test_store_false_clears_a_bit()
{
    rig().load(vmt::resources({push(0), store(pb::kQ, 0), pb::end()}), __LINE__);
    rig().memory.output.bits[0] = 1;
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_UINT8(0, rig().memory.output.bits[0]);
}

static void test_store_words_are_clamped()
{
    const int32_t values[][2] = {{0, 0},           {-1, -1},          {32766, 32766},
                                 {32767, 32767},   {32768, 32767},    {65536, 32767},
                                 {kMax, 32767},    {-32767, -32767},  {-32768, -32768},
                                 {-32769, -32768}, {-65536, -32768},  {kMin, -32768}};
    for (const auto& value : values) {
        runProgram({push(value[0]), store(pb::kQW, 1)}, __LINE__);
        char message[32];
        std::snprintf(message, sizeof(message), "value %ld", static_cast<long>(value[0]));
        TEST_ASSERT_EQUAL_INT16_MESSAGE(value[1], rig().memory.output.words[1], message);
        TEST_ASSERT_EQUAL_INT16(0, rig().memory.output.words[0]);
        TEST_ASSERT_EQUAL_INT16(0, rig().memory.output.words[2]);
    }
}

static void test_store_data_touches_one_cell()
{
    runProgram({push(kMin), store(pb::kD, 3)}, __LINE__);
    TEST_ASSERT_EQUAL_INT32(kMin, rig().memory.data[3]);
    TEST_ASSERT_EQUAL_INT32(0, rig().memory.data[2]);
    TEST_ASSERT_EQUAL_INT32(0, rig().memory.data[4]);
}

static void test_inputs_are_not_modified()
{
    rig().load(vmt::resources({load(pb::kI, 0), store(pb::kQ, 0), load(pb::kIW, 0),
                               store(pb::kQW, 0), push(0), store(pb::kM, 0), pb::end()}),
               __LINE__);
    plc::InputImage expected;
    for (size_t i = 0; i < 256; ++i) {
        expected.bits[i] = static_cast<uint8_t>(i + 2);
    }
    for (size_t i = 0; i < 64; ++i) {
        expected.words[i] = static_cast<int16_t>(i * 513 - 9000);
    }
    rig().memory.input = expected;
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected.bits, rig().memory.input.bits, 256);
    TEST_ASSERT_EQUAL_INT16_ARRAY(expected.words, rig().memory.input.words, 64);
}

static void test_highest_indexes()
{
    pb::ProgramBuilder builder = pb::programWith(
        {load(pb::kI, 255), store(pb::kQ, 255), load(pb::kQ, 255), store(pb::kM, 255),
         load(pb::kIW, 63), store(pb::kQW, 63), load(pb::kQW, 63), store(pb::kD, 511),
         pb::end()});
    builder.inputBits = builder.outputBits = builder.memoryBits = 256;
    builder.inputWords = builder.outputWords = 64;
    builder.data.assign(512, 0);
    rig().load(builder, __LINE__);
    rig().memory.input.bits[255] = 1;
    rig().memory.input.words[63] = -123;
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_UINT8(1, rig().memory.output.bits[255]);
    TEST_ASSERT_EQUAL_UINT8(1, rig().memory.memoryBits[255]);
    TEST_ASSERT_EQUAL_INT16(-123, rig().memory.output.words[63]);
    TEST_ASSERT_EQUAL_INT32(-123, rig().memory.data[511]);
}

// ---- stack

static void test_dup()
{
    vmt::expectValue(14, {push(7), ins(op::DUP), ins(op::ADD)}, "DUP", __LINE__);
}

static void test_drop()
{
    vmt::expectValue(1, {push(1), push(2), ins(op::DROP)}, "DROP", __LINE__);
}

static void test_swap()
{
    vmt::expectValue(-7, {push(10), push(3), ins(op::SWAP), ins(op::SUB)}, "SWAP", __LINE__);
    runProgram({push(1), push(2), ins(op::SWAP), store(pb::kD, 0), store(pb::kD, 1)}, __LINE__);
    TEST_ASSERT_EQUAL_INT32(1, rig().memory.data[0]);
    TEST_ASSERT_EQUAL_INT32(2, rig().memory.data[1]);
}

static void test_sel()
{
    // Pushed in the order f, t, condition.
    for (int32_t condition : {1, -1, 2, 0x100, kMin}) {
        vmt::expectValue(20, {push(10), push(20), push(condition), ins(op::SEL)}, "SEL true",
                         __LINE__);
    }
    vmt::expectValue(10, {push(10), push(20), push(0), ins(op::SEL)}, "SEL false", __LINE__);
    runProgram({push(5), push(10), push(20), push(1), ins(op::SEL), store(pb::kD, 0),
                store(pb::kD, 1)},
               __LINE__);
    TEST_ASSERT_EQUAL_INT32(20, rig().memory.data[0]);
    TEST_ASSERT_EQUAL_INT32(5, rig().memory.data[1]);
}

static void test_full_stack()
{
    std::vector<pb::Instruction> code;
    for (int i = 1; i <= 32; ++i) {
        code.push_back(push(i));
    }
    for (int i = 0; i < 31; ++i) {
        code.push_back(ins(op::ADD));
    }
    vmt::expectValue(528, code, "32 values", __LINE__);
}

// ---- logic

static void test_logic_truth_tables()
{
    const int32_t values[] = {0, 1, 2, 4, -1, 0x100, kMin};
    for (int32_t x : values) {
        for (int32_t y : values) {
            const bool a = x != 0;
            const bool b = y != 0;
            EXPECT_BINARY(AND, x, y, a && b ? 1 : 0);
            EXPECT_BINARY(OR, x, y, a || b ? 1 : 0);
            EXPECT_BINARY(XOR, x, y, a != b ? 1 : 0);
        }
        EXPECT_UNARY(NOT, x, x == 0 ? 1 : 0);
        EXPECT_UNARY(ITOBOOL, x, x != 0 ? 1 : 0);
    }
}

// ---- integer arithmetic

static void test_add()
{
    EXPECT_BINARY(ADD, 2, 3, 5);
    EXPECT_BINARY(ADD, -2, -3, -5);
    EXPECT_BINARY(ADD, kMax, 1, kMin);
    EXPECT_BINARY(ADD, kMin, -1, kMax);
    EXPECT_BINARY(ADD, kMin, kMin, 0);
    EXPECT_BINARY(ADD, kMax, kMax, -2);
}

static void test_sub()
{
    EXPECT_BINARY(SUB, 10, 3, 7);
    EXPECT_BINARY(SUB, 3, 10, -7);
    EXPECT_BINARY(SUB, kMin, 1, kMax);
    EXPECT_BINARY(SUB, kMax, -1, kMin);
    EXPECT_BINARY(SUB, 0, kMin, kMin);
}

static void test_mul()
{
    EXPECT_BINARY(MUL, 6, -7, -42);
    EXPECT_BINARY(MUL, 65536, 65536, 0);
    EXPECT_BINARY(MUL, 65535, 65535, -131071);
    EXPECT_BINARY(MUL, kMax, kMax, 1);
    EXPECT_BINARY(MUL, kMax, 2, -2);
    EXPECT_BINARY(MUL, kMin, -1, kMin);
    EXPECT_BINARY(MUL, kMin, kMin, 0);
}

static void test_div()
{
    EXPECT_BINARY(DIV, 20, 4, 5);
    EXPECT_BINARY(DIV, 7, 2, 3);
    EXPECT_BINARY(DIV, -7, 2, -3);
    EXPECT_BINARY(DIV, 7, -2, -3);
    EXPECT_BINARY(DIV, -7, -2, 3);
    EXPECT_BINARY(DIV, 0, 5, 0);
    EXPECT_BINARY(DIV, kMin, -1, kMin);
    EXPECT_BINARY(DIV, kMin, 1, kMin);
    EXPECT_BINARY(DIV, kMax, -1, -kMax);
    EXPECT_BINARY(DIV, kMin, kMin, 1);
}

static void test_mod()
{
    EXPECT_BINARY(MOD, 7, 2, 1);
    EXPECT_BINARY(MOD, -7, 2, -1);
    EXPECT_BINARY(MOD, 7, -2, 1);
    EXPECT_BINARY(MOD, -7, -2, -1);
    EXPECT_BINARY(MOD, 6, 3, 0);
    EXPECT_BINARY(MOD, kMin, -1, 0);
    EXPECT_BINARY(MOD, kMin, kMax, -1);
}

static void test_neg_and_abs()
{
    EXPECT_UNARY(NEG, 5, -5);
    EXPECT_UNARY(NEG, -5, 5);
    EXPECT_UNARY(NEG, 0, 0);
    EXPECT_UNARY(NEG, kMax, kMin + 1);
    EXPECT_UNARY(NEG, kMin, kMin);
    EXPECT_UNARY(ABS, 5, 5);
    EXPECT_UNARY(ABS, -5, 5);
    EXPECT_UNARY(ABS, 0, 0);
    EXPECT_UNARY(ABS, kMin + 1, kMax);
    EXPECT_UNARY(ABS, kMin, kMin);
}

static void test_min_and_max_are_signed()
{
    EXPECT_BINARY(MIN, -1, 1, -1);
    EXPECT_BINARY(MIN, 1, -1, -1);
    EXPECT_BINARY(MIN, kMin, kMax, kMin);
    EXPECT_BINARY(MIN, 4, 4, 4);
    EXPECT_BINARY(MAX, -1, 1, 1);
    EXPECT_BINARY(MAX, 1, -1, 1);
    EXPECT_BINARY(MAX, kMin, kMax, kMax);
    EXPECT_BINARY(MAX, -4, -9, -4);
}

static void test_comparisons_are_signed()
{
    const int32_t values[] = {kMin, kMin + 1, -1, 0, 1, kMax - 1, kMax};
    for (int32_t x : values) {
        for (int32_t y : values) {
            EXPECT_BINARY(EQ, x, y, x == y ? 1 : 0);
            EXPECT_BINARY(NE, x, y, x != y ? 1 : 0);
            EXPECT_BINARY(LT, x, y, x < y ? 1 : 0);
            EXPECT_BINARY(LE, x, y, x <= y ? 1 : 0);
            EXPECT_BINARY(GT, x, y, x > y ? 1 : 0);
            EXPECT_BINARY(GE, x, y, x >= y ? 1 : 0);
        }
    }
}

static void test_binary_operations_leave_lower_values()
{
    runProgram({push(99), push(8), push(2), ins(op::DIV), store(pb::kD, 0), store(pb::kD, 1)},
               __LINE__);
    TEST_ASSERT_EQUAL_INT32(4, rig().memory.data[0]);
    TEST_ASSERT_EQUAL_INT32(99, rig().memory.data[1]);
}

static void test_itoint_clamps()
{
    EXPECT_UNARY(ITOINT, 0, 0);
    EXPECT_UNARY(ITOINT, -1, -1);
    EXPECT_UNARY(ITOINT, 32767, 32767);
    EXPECT_UNARY(ITOINT, 32768, 32767);
    EXPECT_UNARY(ITOINT, 40000, 32767);
    EXPECT_UNARY(ITOINT, kMax, 32767);
    EXPECT_UNARY(ITOINT, -32768, -32768);
    EXPECT_UNARY(ITOINT, -32769, -32768);
    EXPECT_UNARY(ITOINT, -40000, -32768);
    EXPECT_UNARY(ITOINT, kMin, -32768);
}

// ---- jumps

static void test_jmp()
{
    // Skips the store of 2.
    runProgram({push(1), store(pb::kD, 0), push(1), pb::jz(5), pb::jmp(7), push(2),
                store(pb::kD, 1)},
               __LINE__);
    TEST_ASSERT_EQUAL_INT32(1, rig().memory.data[0]);
    TEST_ASSERT_EQUAL_INT32(0, rig().memory.data[1]);
}

static void test_jz_jumps_on_zero_only()
{
    for (int32_t condition : {0, 1, -1, 0x100, 0x10000, kMin}) {
        runProgram({push(condition), pb::jz(4), push(1), store(pb::kD, 0)}, __LINE__);
        TEST_ASSERT_EQUAL_INT32(condition == 0 ? 0 : 1, rig().memory.data[0]);
    }
}

static void test_jz_pops_the_condition()
{
    for (int32_t condition : {0, 1}) {
        runProgram({push(42), push(condition), pb::jz(3), store(pb::kD, 0)}, __LINE__);
        TEST_ASSERT_EQUAL_INT32(42, rig().memory.data[0]);
    }
}

static void test_if_else()
{
    for (int32_t condition : {0, 1}) {
        rig().load(vmt::resources({load(pb::kD, 1), pb::jz(4), push(100), pb::jmp(5), push(200),
                                   store(pb::kD, 0), pb::end()}),
                   __LINE__);
        rig().memory.data[1] = condition;
        vmt::runOk(__LINE__);
        TEST_ASSERT_EQUAL_INT32(condition != 0 ? 100 : 200, rig().memory.data[0]);
    }
}

static void test_longest_program_runs_to_the_end()
{
    std::vector<pb::Instruction> code = {push(0)};
    for (int i = 0; i < 1998; ++i) {
        code.push_back(push(1));
        code.push_back(ins(op::ADD));
    }
    code.push_back(store(pb::kD, 0));
    code.push_back(pb::end());
    TEST_ASSERT_EQUAL_UINT32(3999, code.size());
    code.insert(code.begin(), ins(op::NOP));
    rig().load(vmt::resources(code), __LINE__);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(1998, rig().memory.data[0]);
}

static void test_scans_keep_memory()
{
    rig().load(vmt::resources({load(pb::kD, 0), push(1), ins(op::ADD), store(pb::kD, 0),
                               pb::end()}),
               __LINE__);
    for (int i = 0; i < 5; ++i) {
        vmt::runOk(__LINE__);
    }
    TEST_ASSERT_EQUAL_INT32(5, rig().memory.data[0]);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_nop_and_end);
    RUN_TEST(test_end_stops_the_scan);
    RUN_TEST(test_push);
    RUN_TEST(test_load_bits);
    RUN_TEST(test_load_bits_push_0_or_1);
    RUN_TEST(test_load_words_are_sign_extended);
    RUN_TEST(test_load_data_keeps_32_bits);
    RUN_TEST(test_store_bits_become_0_or_1);
    RUN_TEST(test_store_false_clears_a_bit);
    RUN_TEST(test_store_words_are_clamped);
    RUN_TEST(test_store_data_touches_one_cell);
    RUN_TEST(test_inputs_are_not_modified);
    RUN_TEST(test_highest_indexes);
    RUN_TEST(test_dup);
    RUN_TEST(test_drop);
    RUN_TEST(test_swap);
    RUN_TEST(test_sel);
    RUN_TEST(test_full_stack);
    RUN_TEST(test_logic_truth_tables);
    RUN_TEST(test_add);
    RUN_TEST(test_sub);
    RUN_TEST(test_mul);
    RUN_TEST(test_div);
    RUN_TEST(test_mod);
    RUN_TEST(test_neg_and_abs);
    RUN_TEST(test_min_and_max_are_signed);
    RUN_TEST(test_comparisons_are_signed);
    RUN_TEST(test_binary_operations_leave_lower_values);
    RUN_TEST(test_itoint_clamps);
    RUN_TEST(test_jmp);
    RUN_TEST(test_jz_jumps_on_zero_only);
    RUN_TEST(test_jz_pops_the_condition);
    RUN_TEST(test_if_else);
    RUN_TEST(test_longest_program_runs_to_the_end);
    RUN_TEST(test_scans_keep_memory);
    return UNITY_END();
}
