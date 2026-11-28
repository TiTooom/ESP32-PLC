// Reading a loaded Program: counts, instructions, initial values and symbols.
// Accessor names are those of <plc/program.h>.
#include <plc/memory.h>
#include <plc/program.h>
#include <plc/types.h>
#include <unity.h>

#include <cstdio>
#include <string>
#include <vector>

#include "../common/load_check.h"

void setUp() {}
void tearDown() {}

// Different counts everywhere, so that no accessor can return another one's.
static pb::ProgramBuilder sample()
{
    pb::ProgramBuilder builder = pb::programWith(
        {pb::push(-123456), pb::store(pb::kD, 4), pb::scopy(1, 2), pb::end()});
    builder.inputBits = 11;
    builder.outputBits = 12;
    builder.memoryBits = 13;
    builder.inputWords = 14;
    builder.outputWords = 15;
    builder.data = {INT32_MIN, -1, 0, 1, INT32_MAX};
    builder.strings = {{5, "abc"}, {80, ""}, {7, "1234567"}};
    builder.blocks = {fx::probeEntry(), fx::motorEntry()};
    builder.symbols = {{pb::kQ, pb::kBool, pb::kExternalWrite, 11, "zulu"},
                       {pb::kD, pb::kReal, pb::kExternalRead, 4, "alpha"},
                       {pb::kS, pb::kString, pb::kInternal, 2, "m"},
                       {pb::kIW, pb::kInt, pb::kExternalRead, 13, "alphabet"}};
    return builder;
}

static void expectSymbols(const plc::Program& program,
                          const std::vector<pb::SymbolEntry>& expected, int line)
{
    UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(expected.size()), program.symbolCount(), line,
                                "symbol count");
    for (size_t i = 0; i < expected.size(); ++i) {
        const plc::SymbolInfo info = program.symbol(i);
        char message[48];
        std::snprintf(message, sizeof(message), "symbol %lu", static_cast<unsigned long>(i));
        UNITY_TEST_ASSERT_EQUAL_INT(expected[i].area, static_cast<int>(info.area), line, message);
        UNITY_TEST_ASSERT_EQUAL_INT(expected[i].type, static_cast<int>(info.type), line, message);
        UNITY_TEST_ASSERT_EQUAL_INT(expected[i].access, static_cast<int>(info.access), line,
                                    message);
        UNITY_TEST_ASSERT_EQUAL_INT(expected[i].index, info.index, line, message);
        UNITY_TEST_ASSERT(std::string(info.name, info.nameLength) == expected[i].name,
                          static_cast<UNITY_LINE_TYPE>(line), message);
    }
}

static void test_counts()
{
    EXPECT_ACCEPTED(sample().build(), "sample");
    const plc::Program& program = check::loader().program;
    TEST_ASSERT_EQUAL_INT(11, program.inputBitCount());
    TEST_ASSERT_EQUAL_INT(12, program.outputBitCount());
    TEST_ASSERT_EQUAL_INT(13, program.memoryBitCount());
    TEST_ASSERT_EQUAL_INT(14, program.inputWordCount());
    TEST_ASSERT_EQUAL_INT(15, program.outputWordCount());
    TEST_ASSERT_EQUAL_INT(5, program.dataCount());
    TEST_ASSERT_EQUAL_INT(3, program.stringCount());
    TEST_ASSERT_EQUAL_INT(2, program.blockCount());
    TEST_ASSERT_EQUAL_INT(4, program.symbolCount());
    TEST_ASSERT_EQUAL_INT(4, program.instructionCount());
    const int sizes[] = {11, 12, 13, 14, 15, 5, 3};
    for (int area = 0; area < 7; ++area) {
        TEST_ASSERT_EQUAL_INT(sizes[area], program.areaSize(static_cast<plc::Area>(area)));
    }
}

static void test_instructions()
{
    const pb::ProgramBuilder builder = sample();
    EXPECT_ACCEPTED(builder.build(), "sample");
    for (size_t i = 0; i < builder.code.size(); ++i) {
        const plc::Instruction instruction = check::loader().program.instruction(i);
        TEST_ASSERT_EQUAL_HEX8(builder.code[i].opcode,
                               static_cast<uint8_t>(instruction.opcode));
        TEST_ASSERT_EQUAL_UINT8(builder.code[i].a, instruction.a);
        TEST_ASSERT_EQUAL_UINT16(builder.code[i].b, instruction.b);
        TEST_ASSERT_EQUAL_INT32(builder.code[i].c, instruction.c);
    }
}

static void test_initial_values()
{
    const pb::ProgramBuilder builder = sample();
    EXPECT_ACCEPTED(builder.build(), "sample");
    const plc::Program& program = check::loader().program;
    for (size_t i = 0; i < builder.data.size(); ++i) {
        TEST_ASSERT_EQUAL_INT32(builder.data[i], program.initialData(i));
    }
    for (size_t i = 0; i < builder.strings.size(); ++i) {
        const plc::StringInit init = program.initialString(i);
        TEST_ASSERT_EQUAL_UINT8(builder.strings[i].capacity, init.capacity);
        TEST_ASSERT_TRUE(std::string(init.text, init.length) == builder.strings[i].text);
    }
}

static void test_symbols()
{
    const pb::ProgramBuilder builder = sample();
    EXPECT_ACCEPTED(builder.build(), "sample");
    expectSymbols(check::loader().program, builder.symbols, __LINE__);
}

// Validation may reorder its own tables, but symbol i stays the i-th of the file.
static void test_symbols_keep_the_file_order()
{
    for (int count : {1, 2, 3, 17, 255, 256}) {
        for (int step : {1, 97, 255}) {  // ascending, scrambled, nearly descending
            pb::ProgramBuilder builder = pb::minimalProgram();
            builder.data.assign(256, 0);
            for (int i = 0; i < count; ++i) {
                const int k = (i * step) % 256;
                builder.symbols.push_back(
                    {pb::kD, pb::kDint, static_cast<uint8_t>(k % 3), static_cast<uint16_t>(k),
                     pb::numberedName(k, 4 + static_cast<size_t>(k % 13))});
            }
            EXPECT_ACCEPTED(builder.build(), "many symbols");
            expectSymbols(check::loader().program, builder.symbols, __LINE__);
        }
    }
}

static void expectEmpty(const plc::Program& program, int line)
{
    const int total = program.inputBitCount() + program.outputBitCount() +
                      program.memoryBitCount() + program.inputWordCount() +
                      program.outputWordCount() + program.dataCount() + program.stringCount() +
                      program.blockCount() + program.symbolCount() + program.instructionCount();
    UNITY_TEST_ASSERT_EQUAL_INT(0, total, line, "counts of an invalid program");
    UNITY_TEST_ASSERT(program.blockType(0) == nullptr, static_cast<UNITY_LINE_TYPE>(line),
                      "block");
    UNITY_TEST_ASSERT(!program.isComponent(1), static_cast<UNITY_LINE_TYPE>(line), "component");
    UNITY_TEST_ASSERT_EQUAL_INT32(0, program.initialData(0), line, "data");
    UNITY_TEST_ASSERT_EQUAL_INT(0, program.initialString(0).length, line, "string");
    UNITY_TEST_ASSERT_EQUAL_INT(0, program.symbol(0).nameLength, line, "symbol");
}

static void test_invalid_program_is_empty()
{
    static const plc::Program never;
    expectEmpty(never, __LINE__);
    pb::Binary bad = sample().build();
    bad.setU8(bad.symbolOffsets[3] + 6, 1);  // refused at the very end of the file
    bad.fixCrc();
    EXPECT_ERROR(bad, kReserved, "last symbol");
    expectEmpty(check::loader().program, __LINE__);
}

static void test_out_of_range_accesses()
{
    EXPECT_ACCEPTED(sample().build(), "sample");
    const plc::Program& program = check::loader().program;
    for (size_t index : {static_cast<size_t>(5), static_cast<size_t>(64),
                         static_cast<size_t>(100000), static_cast<size_t>(-1)}) {
        TEST_ASSERT_NULL(program.blockType(index));
        TEST_ASSERT_FALSE(program.isComponent(index));
        TEST_ASSERT_EQUAL_INT32(0, program.initialData(index));
        TEST_ASSERT_EQUAL_INT(0, program.initialString(index).length);
        TEST_ASSERT_EQUAL_INT(0, program.symbol(index).nameLength);
        const uint8_t code = static_cast<uint8_t>(program.instruction(index).opcode);
        for (const pb::OpInfo& info : pb::kOps) {
            TEST_ASSERT_TRUE(info.code != code);
        }
    }
}

// Fault injection: lengths changed after the load must not lead past the end of the
// buffer, which ends before an inaccessible page.
static void test_lengths_changed_after_the_load()
{
    static GuardedBuffer buffer;
    static plc::Program program;
    static plc::Memory memory;

    pb::ProgramBuilder strings = pb::minimalProgram();
    strings.strings = {{4, "ab"}};
    pb::Binary binary = strings.build();
    uint8_t* live = buffer.assign(binary.bytes.data(), binary.size());
    TEST_ASSERT_TRUE(program.load(live, binary.size(), check::loader().blocks).ok());
    live[binary.stringOffsets[0]] = 255;
    live[binary.stringOffsets[0] + 1] = 255;
    const plc::StringInit init = program.initialString(0);
    TEST_ASSERT_TRUE(init.capacity <= 80 && init.length <= init.capacity);
    TEST_ASSERT_TRUE(reinterpret_cast<const uint8_t*>(init.text) + init.length <=
                     live + binary.size());
    memory.reset(program);
    TEST_ASSERT_TRUE(memory.strings[0].length <= memory.strings[0].capacity);
    TEST_ASSERT_TRUE(memory.strings[0].capacity <= 80);
    TEST_ASSERT_EQUAL_INT(0, memory.strings[0].text[memory.strings[0].length]);

    pb::ProgramBuilder symbols = pb::minimalProgram();
    symbols.data = {0};
    symbols.symbols = {{pb::kD, pb::kDint, 0, 0, "ab"}};
    binary = symbols.build();
    live = buffer.assign(binary.bytes.data(), binary.size());
    TEST_ASSERT_TRUE(program.load(live, binary.size(), check::loader().blocks).ok());
    live[binary.symbolOffsets[0] + 3] = 255;
    const plc::SymbolInfo info = program.symbol(0);
    TEST_ASSERT_TRUE(info.nameLength <= 47);
    TEST_ASSERT_TRUE(reinterpret_cast<const uint8_t*>(info.name) + info.nameLength <=
                     live + binary.size());
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_counts);
    RUN_TEST(test_instructions);
    RUN_TEST(test_initial_values);
    RUN_TEST(test_symbols);
    RUN_TEST(test_symbols_keep_the_file_order);
    RUN_TEST(test_invalid_program_is_empty);
    RUN_TEST(test_out_of_range_accesses);
    RUN_TEST(test_lengths_changed_after_the_load);
    return UNITY_END();
}
