// Memory::reset: zeroed areas, initial values, strings, block pins and state.
#include <plc/config.h>
#include <plc/memory.h>
#include <plc/program.h>
#include <plc/types.h>
#include <plc/vm.h>
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../common/vm_fixture.h"

using vmt::rig;

void setUp() {}
void tearDown() {}

// Fills every area with non-zero values.
static void dirty(plc::Memory& memory)
{
    std::memset(memory.output.bits, 1, sizeof(memory.output.bits));
    std::memset(memory.output.words, 0x5A, sizeof(memory.output.words));
    std::memset(memory.memoryBits, 1, sizeof(memory.memoryBits));
    std::memset(memory.data, 0x5A, sizeof(memory.data));
    for (plc::StringSlot& slot : memory.strings) {
        slot.capacity = 80;
        slot.length = 80;
        std::memset(slot.text, 'x', 80);
        slot.text[80] = '\0';
    }
    std::memset(memory.pins, 0x5A, sizeof(memory.pins));
}

// Everything is zero except the first `data` cells and the first `strings` strings.
static void expectZeroed(const plc::Memory& memory, size_t data, size_t strings, int line)
{
    for (size_t i = 0; i < 256; ++i) {
        UNITY_TEST_ASSERT_EQUAL_INT(0, memory.output.bits[i], line, "output bit");
        UNITY_TEST_ASSERT_EQUAL_INT(0, memory.memoryBits[i], line, "memory bit");
    }
    for (size_t i = 0; i < 64; ++i) {
        UNITY_TEST_ASSERT_EQUAL_INT(0, memory.output.words[i], line, "output word");
    }
    for (size_t i = data; i < 512; ++i) {
        UNITY_TEST_ASSERT_EQUAL_INT32(0, memory.data[i], line, "data cell");
    }
    for (size_t i = strings; i < 32; ++i) {
        UNITY_TEST_ASSERT_EQUAL_INT(0, memory.strings[i].capacity, line, "string capacity");
        UNITY_TEST_ASSERT_EQUAL_INT(0, memory.strings[i].length, line, "string length");
        UNITY_TEST_ASSERT_EQUAL_INT(0, memory.strings[i].text[0], line, "string text");
    }
    for (size_t i = 0; i < 64; ++i) {
        for (size_t pin = 0; pin < plc::kMaxPins; ++pin) {
            UNITY_TEST_ASSERT_EQUAL_INT32(0, memory.pins[i][pin], line, "pin");
        }
    }
}

static void test_array_sizes()
{
    const plc::Memory& memory = rig().memory;
    TEST_ASSERT_EQUAL_UINT32(256, sizeof(memory.input.bits));
    TEST_ASSERT_EQUAL_UINT32(64 * 2, sizeof(memory.input.words));
    TEST_ASSERT_EQUAL_UINT32(256, sizeof(memory.output.bits));
    TEST_ASSERT_EQUAL_UINT32(64 * 2, sizeof(memory.output.words));
    TEST_ASSERT_EQUAL_UINT32(256, sizeof(memory.memoryBits));
    TEST_ASSERT_EQUAL_UINT32(512 * 4, sizeof(memory.data));
    TEST_ASSERT_EQUAL_UINT32(32, sizeof(memory.strings) / sizeof(memory.strings[0]));
    TEST_ASSERT_EQUAL_UINT32(64 * 16 * 4, sizeof(memory.pins));
    TEST_ASSERT_EQUAL_UINT32(81, sizeof(memory.strings[0].text));
}

static void test_reset_zeroes_every_area()
{
    rig().load(pb::minimalProgram(), __LINE__);
    dirty(rig().memory);
    rig().memory.reset(rig().program);
    expectZeroed(rig().memory, 0, 0, __LINE__);
}

static void test_reset_zeroes_declared_areas()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.inputBits = builder.outputBits = builder.memoryBits = 256;
    builder.inputWords = builder.outputWords = 64;
    builder.data.assign(512, 0);
    rig().load(builder, __LINE__);
    dirty(rig().memory);
    rig().memory.reset(rig().program);
    expectZeroed(rig().memory, 0, 0, __LINE__);
}

static void test_initial_data()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.data = {0, 1, -1, INT32_MIN, INT32_MAX, 0x01020304, 0x7FC00000};
    rig().load(builder, __LINE__);
    for (int round = 0; round < 2; ++round) {
        TEST_ASSERT_EQUAL_INT32_ARRAY(builder.data.data(), rig().memory.data,
                                      builder.data.size());
        expectZeroed(rig().memory, builder.data.size(), 0, __LINE__);
        dirty(rig().memory);
        rig().memory.reset(rig().program);
    }
}

static void test_all_data_cells()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    for (int32_t i = 0; i < 512; ++i) {
        builder.data.push_back(i * 1000003 - 7);
    }
    rig().load(builder, __LINE__);
    TEST_ASSERT_EQUAL_INT32_ARRAY(builder.data.data(), rig().memory.data, 512);
}

static void expectStrings(const std::vector<pb::StringEntry>& expected, int line)
{
    for (size_t i = 0; i < expected.size(); ++i) {
        const plc::StringSlot& slot = rig().memory.strings[i];
        const std::string& text = expected[i].text;
        UNITY_TEST_ASSERT_EQUAL_INT(expected[i].capacity, slot.capacity, line, "capacity");
        UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(text.size()), slot.length, line, "length");
        if (!text.empty()) {
            UNITY_TEST_ASSERT_EQUAL_MEMORY(text.data(), slot.text, text.size(), line, "text");
        }
        UNITY_TEST_ASSERT_EQUAL_INT(0, slot.text[text.size()], line, "terminator");
    }
}

static void test_initial_strings()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.strings = {{1, ""}, {1, "a"}, {80, std::string(80, 'm')}, {10, "hello"}, {7, "abcd"}};
    rig().load(builder, __LINE__);
    for (int round = 0; round < 2; ++round) {
        expectStrings(builder.strings, __LINE__);
        expectZeroed(rig().memory, 0, builder.strings.size(), __LINE__);
        dirty(rig().memory);
        rig().memory.reset(rig().program);
    }
}

static void test_all_strings()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    for (int i = 0; i < 32; ++i) {
        const size_t length = static_cast<size_t>(80 - i);
        builder.strings.push_back(
            {static_cast<uint8_t>(length), std::string(length, static_cast<char>('A' + i % 26))});
    }
    rig().load(builder, __LINE__);
    expectStrings(builder.strings, __LINE__);
}

static void test_reset_after_a_run()
{
    pb::ProgramBuilder builder = pb::programWith(
        {pb::push(1), pb::store(pb::kQ, 0), pb::push(1), pb::store(pb::kM, 0), pb::push(9),
         pb::store(pb::kQW, 0), pb::push(9), pb::store(pb::kD, 0), pb::scopy(0, 1),
         pb::push(3), pb::setPin(fx::kProbeValue, 0), pb::call(0), pb::end()});
    builder.outputBits = builder.memoryBits = 1;
    builder.outputWords = 1;
    builder.data = {5};
    builder.strings = {{8, "first"}, {8, "second"}};
    builder.blocks = {fx::probeEntry()};
    rig().load(builder, __LINE__);
    vmt::runOk(__LINE__);
    rig().memory.reset(rig().program);
    TEST_ASSERT_EQUAL_INT32(5, rig().memory.data[0]);
    expectStrings(builder.strings, __LINE__);
    expectZeroed(rig().memory, 1, 2, __LINE__);
}

static void test_reset_clears_block_state()
{
    std::vector<pb::Instruction> code = {pb::call(0), pb::call(63), pb::end()};
    pb::ProgramBuilder builder = pb::programWith(code);
    builder.blocks.assign(64, fx::fullEntry());
    rig().load(builder, __LINE__);
    for (int i = 0; i < 3; ++i) {
        vmt::runOk(__LINE__);
    }
    TEST_ASSERT_EQUAL_INT32(3, rig().memory.pins[0][fx::kFullCount]);
    TEST_ASSERT_EQUAL_INT32(3, rig().memory.pins[63][fx::kFullCount]);
    rig().memory.reset(rig().program);
    vmt::runOk(__LINE__);
    for (int instance : {0, 63}) {
        TEST_ASSERT_EQUAL_INT32(1, rig().memory.pins[instance][fx::kFullCount]);
        TEST_ASSERT_EQUAL_INT32(1, rig().memory.pins[instance][fx::kFullConsistent]);
    }
}

// Nothing of a larger program remains after switching to a smaller one.
static void test_reset_for_another_program()
{
    pb::ProgramBuilder large = pb::programWith({pb::call(0), pb::end()});
    large.data.assign(100, -1);
    large.strings.assign(5, {20, "leftover"});
    large.blocks = {fx::probeEntry()};
    rig().load(large, __LINE__);
    vmt::runOk(__LINE__);
    pb::ProgramBuilder small = pb::programWith({pb::call(0), pb::end()});
    small.data = {4};
    small.strings = {{3, "ok"}};
    small.blocks = {fx::probeEntry()};
    rig().load(small, __LINE__);
    TEST_ASSERT_EQUAL_INT32(4, rig().memory.data[0]);
    expectStrings(small.strings, __LINE__);
    expectZeroed(rig().memory, 1, 1, __LINE__);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(1, rig().memory.pins[0][fx::kProbeCalls]);
}

// The input image belongs to the I/O.
static void test_reset_keeps_the_input_image()
{
    static const plc::Program invalid;
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.inputBits = 8;
    builder.inputWords = 4;
    rig().load(builder, __LINE__);
    plc::InputImage expected;
    for (size_t i = 0; i < 256; ++i) {
        expected.bits[i] = static_cast<uint8_t>(i * 7 + 1);
    }
    for (size_t i = 0; i < 64; ++i) {
        expected.words[i] = static_cast<int16_t>(i * 1021 - 30000);
    }
    for (const plc::Program* program :
         {static_cast<const plc::Program*>(&rig().program), &invalid}) {
        rig().memory.input = expected;
        rig().memory.reset(*program);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(expected.bits, rig().memory.input.bits, 256);
        TEST_ASSERT_EQUAL_INT16_ARRAY(expected.words, rig().memory.input.words, 64);
    }
}

static void test_reset_with_an_invalid_program()
{
    static const plc::Program invalid;
    dirty(rig().memory);
    rig().memory.reset(invalid);
    expectZeroed(rig().memory, 0, 0, __LINE__);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_array_sizes);
    RUN_TEST(test_reset_zeroes_every_area);
    RUN_TEST(test_reset_zeroes_declared_areas);
    RUN_TEST(test_initial_data);
    RUN_TEST(test_all_data_cells);
    RUN_TEST(test_initial_strings);
    RUN_TEST(test_all_strings);
    RUN_TEST(test_reset_after_a_run);
    RUN_TEST(test_reset_clears_block_state);
    RUN_TEST(test_reset_for_another_program);
    RUN_TEST(test_reset_keeps_the_input_image);
    RUN_TEST(test_reset_with_an_invalid_program);
    return UNITY_END();
}
