// Program: worst-case processor cycles computed at validation.
#include <plc/block.h>
#include <plc/program.h>
#include <plc/standard_blocks.h>
#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

#include "../common/guarded_buffer.h"
#include "../common/program_builder.h"
#include "../common/random.h"
#include "../common/test_blocks.h"

namespace op = pb::op;
using pb::ins;
using pb::push;

constexpr uint32_t kSimple = 140;
constexpr uint32_t kBasic = 210;  // memory access, integer, pin
constexpr uint32_t kRealCost = 340;
constexpr uint32_t kRealDivision = 420;
constexpr uint32_t kDefaultCall = 400;
constexpr size_t kOpCount = sizeof(pb::kOps) / sizeof(pb::kOps[0]);

static void nothing(void*, int32_t*, uint32_t) {}

// Types whose cost a test sets before loading.
static plc::BlockType costTypes[4] = {
    {0x300, 1, "COST0", nullptr, 0, 0, &nothing, 0},
    {0x301, 1, "COST1", nullptr, 0, 0, &nothing, 0},
    {0x302, 1, "COST2", nullptr, 0, 0, &nothing, 0},
    {0x303, 1, "COST3", nullptr, 0, 0, &nothing, 0},
};

static pb::BlockEntry costEntry(int index) { return {costTypes[index].typeKey, 1, ""}; }

struct Rig {
    plc::BlockRegistry blocks;
    fx::FakeResolver resolver;
    plc::Program program;
    GuardedBuffer buffer;

    Rig()
    {
        plc::registerStandardBlocks(blocks);
        blocks.add(fx::kProbe);
        for (const plc::BlockType& type : costTypes) blocks.add(type);
    }
};

static Rig& rig()
{
    static Rig instance;
    return instance;
}

void setUp()
{
    for (plc::BlockType& type : costTypes) type.costCycles = 0;
}
void tearDown() {}

static uint32_t cyclesOf(const pb::ProgramBuilder& builder, int line)
{
    const pb::Binary binary = builder.build();
    const uint8_t* data = rig().buffer.assign(binary.bytes.data(), binary.size());
    const plc::LoadResult result =
        rig().program.load(data, binary.size(), rig().blocks, &rig().resolver);
    char message[96];
    std::snprintf(message, sizeof(message), "program refused: error %d at %lu",
                  static_cast<int>(result.error), static_cast<unsigned long>(result.position));
    UNITY_TEST_ASSERT(result.ok(), static_cast<UNITY_LINE_TYPE>(line), message);
    return rig().program.worstCaseCycles();
}

#define EXPECT_CYCLES(expected, builder) \
    TEST_ASSERT_EQUAL_UINT32((expected), cyclesOf((builder), __LINE__))

// Cost of the instructions with a fixed cost.
static uint32_t fixedCost(uint8_t opcode)
{
    switch (opcode) {
        case op::NOP: case op::END: case op::PUSH: case op::DUP: case op::DROP:
        case op::SWAP: case op::SEL: case op::JMP: case op::JZ: case op::LOOP:
            return kSimple;
        case op::LOAD: case op::STORE: case op::SETPIN: case op::GETPIN:
        case op::AND: case op::OR: case op::XOR: case op::NOT:
        case op::ADD: case op::SUB: case op::MUL: case op::DIV: case op::MOD:
        case op::NEG: case op::ABS: case op::MIN: case op::MAX:
        case op::EQ: case op::NE: case op::LT: case op::LE: case op::GT: case op::GE:
        case op::ITOINT: case op::ITOBOOL:
            return kBasic;
        case op::FADD: case op::FSUB: case op::FMUL: case op::FNEG: case op::FABS:
        case op::FMIN: case op::FMAX:
        case op::FEQ: case op::FNE: case op::FLT: case op::FLE: case op::FGT: case op::FGE:
        case op::ITOF: case op::FTOI:
            return kRealCost;
        case op::FDIV:
            return kRealDivision;
    }
    return 0;
}

static pb::ProgramBuilder empty()
{
    pb::ProgramBuilder builder;
    builder.memoryBits = 1;
    return builder;
}

static void test_invalid_program_has_no_cycles()
{
    static plc::Program program;
    TEST_ASSERT_EQUAL_UINT32(0, program.worstCaseCycles());
}

static void test_minimal_program()
{
    EXPECT_CYCLES(kSimple, pb::minimalProgram());
}

static void test_refused_load_has_no_cycles()
{
    cyclesOf(pb::programWith({ins(op::NOP), pb::end()}), __LINE__);
    const pb::Binary bad = pb::programWith({ins(op::ADD), pb::end()}).build();
    TEST_ASSERT_FALSE(rig().program.load(bad.bytes.data(), bad.size(), rig().blocks).ok());
    TEST_ASSERT_EQUAL_UINT32(0, rig().program.worstCaseCycles());
}

static void test_a_new_load_does_not_add_up()
{
    const pb::ProgramBuilder builder = pb::programWith({ins(op::NOP), pb::end()});
    for (int i = 0; i < 3; ++i) EXPECT_CYCLES(2 * kSimple, builder);
    EXPECT_CYCLES(kSimple, pb::minimalProgram());
}

// Every instruction with a fixed cost, alone with what it needs on the stack.
static void test_cost_of_every_instruction()
{
    size_t checked = 0;
    for (const pb::OpInfo& info : pb::kOps) {
        const uint8_t code = info.code;
        if (code == op::END || code == op::CALL || code == op::SCOPY || code == op::SEQ) continue;
        if (code == op::LOOP) continue;  // goes back: see the loops below
        pb::ProgramBuilder builder = empty();
        builder.blocks = {fx::probeEntry()};
        for (int i = 0; i < info.pops; ++i) builder.code.push_back(push(1));
        pb::Instruction instruction = ins(code);
        const int32_t next = static_cast<int32_t>(builder.code.size() + 1);
        if (code == op::LOAD || code == op::STORE) instruction = ins(code, pb::kM, 0);
        if (code == op::SETPIN) instruction = pb::setPin(fx::kProbeValue, 0);
        if (code == op::GETPIN) instruction = pb::getPin(fx::kProbeSum, 0);
        if (code == op::JMP || code == op::JZ) instruction = ins(code, 0, 0, next);
        builder.code.push_back(instruction);
        for (int i = 0; i < info.pushes; ++i) builder.code.push_back(ins(op::DROP));
        builder.code.push_back(pb::end());
        const uint32_t expected =
            static_cast<uint32_t>(info.pops + info.pushes + 1) * kSimple + fixedCost(code);
        TEST_ASSERT_TRUE_MESSAGE(fixedCost(code) != 0, info.name);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(expected, cyclesOf(builder, __LINE__), info.name);
        ++checked;
    }
    TEST_ASSERT_EQUAL_UINT32(kOpCount - 5, checked);
}

// Both ways of a branch are counted, taken or not.
static void test_skipped_code_is_counted()
{
    EXPECT_CYCLES(2 * kSimple, pb::programWith({pb::jmp(1), pb::end()}));
    const pb::ProgramBuilder branches = pb::programWith(
        {push(1), pb::jz(4), ins(op::NOP), pb::jmp(6), ins(op::NOP), ins(op::NOP), pb::end()});
    EXPECT_CYCLES(7 * kSimple, branches);
}

// A loop costs its body as many times as it may go back, besides once.
static void test_loops_are_counted()
{
    // NOP, PUSH, JZ, LOOP, END: once 5 instructions, then 4 ten times.
    const auto looping = [](uint16_t limit) {
        return pb::programWith(
            {ins(op::NOP), push(0), pb::jz(4), pb::loop(0, limit, 0), pb::end()});
    };
    EXPECT_CYCLES(5 * kSimple, looping(0));
    EXPECT_CYCLES(45 * kSimple, looping(10));
    EXPECT_CYCLES((5 + 4 * 65535) * kSimple, looping(65535));
    // One loop inside another: the outer body holds the inner one once.
    const pb::ProgramBuilder nested = pb::programWith(
        {ins(op::NOP), push(0), pb::jz(4), pb::loop(0, 3, 1), push(0), pb::jz(7),
         pb::loop(1, 5, 0), pb::end()});
    // Once 8; the inner body is 1..3, the outer one 0..6.
    EXPECT_CYCLES((8 + 3 * 3 + 5 * 7) * kSimple, nested);
}

// A cost that no number holds stays at the largest one.
static void test_loops_cost_saturates()
{
    costTypes[0].costCycles = 65535;
    pb::ProgramBuilder builder = pb::programWith(
        {pb::call(0), pb::call(0), push(0), pb::jz(5), pb::loop(0, 65535, 0), pb::end()});
    builder.blocks = {costEntry(0)};
    EXPECT_CYCLES(UINT32_MAX, builder);
}

static pb::ProgramBuilder copying(uint8_t destination, uint8_t source, const char* text = "")
{
    pb::ProgramBuilder builder = pb::programWith({pb::scopy(0, 1), pb::end()});
    builder.strings = {{destination, text}, {source, text}};
    return builder;
}

static pb::ProgramBuilder comparing(uint8_t left, uint8_t right, const char* text = "")
{
    pb::ProgramBuilder builder = pb::programWith({pb::seq(0, 1), ins(op::DROP), pb::end()});
    builder.strings = {{left, text}, {right, text}};
    return builder;
}

// 200 + 12 per byte of the destination capacity.
static void test_scopy_cost()
{
    const uint8_t capacities[] = {1, 2, 17, 79, 80};
    for (uint8_t destination : capacities) {
        for (uint8_t source : capacities) {
            EXPECT_CYCLES(200u + 12u * destination + kSimple, copying(destination, source));
        }
    }
    EXPECT_CYCLES(200u + 12u * 80 + kSimple, copying(80, 80, "a"));  // not the length
    pb::ProgramBuilder self = pb::programWith({pb::scopy(1, 1), pb::end()});
    self.strings = {{1, ""}, {80, ""}};
    EXPECT_CYCLES(200u + 12u * 80 + kSimple, self);
}

// 200 + 14 per byte of the smallest capacity.
static void test_seq_cost()
{
    const uint8_t capacities[] = {1, 2, 17, 79, 80};
    for (uint8_t left : capacities) {
        for (uint8_t right : capacities) {
            const uint32_t smallest = left < right ? left : right;
            EXPECT_CYCLES(200u + 14u * smallest + 2 * kSimple, comparing(left, right));
        }
    }
    EXPECT_CYCLES(200u + 14u * 80 + 2 * kSimple, comparing(80, 80, "a"));
    pb::ProgramBuilder self = pb::programWith({pb::seq(1, 1), ins(op::DROP), pb::end()});
    self.strings = {{1, ""}, {33, ""}};
    EXPECT_CYCLES(200u + 14u * 33 + 2 * kSimple, self);
}

static void test_call_cost_comes_from_the_block()
{
    pb::ProgramBuilder builder = pb::programWith({pb::call(0), pb::end()});
    builder.blocks = {costEntry(0)};
    EXPECT_CYCLES(kDefaultCall + kSimple, builder);  // 0 means the default
    for (uint16_t cost : {1, 2, 330, 400, 401, 32768, 65535}) {
        costTypes[0].costCycles = cost;
        EXPECT_CYCLES(cost + kSimple, builder);
    }
}

static void test_every_call_counts_its_instance()
{
    costTypes[0].costCycles = 1000;
    costTypes[1].costCycles = 7;
    pb::ProgramBuilder builder = pb::programWith(
        {pb::call(1), pb::call(0), pb::call(1), pb::call(2), pb::call(3), pb::end()});
    builder.blocks = {costEntry(0), costEntry(1), costEntry(2), costEntry(0)};
    EXPECT_CYCLES(7 + 1000 + 7 + kDefaultCall + 1000 + kSimple, builder);
}

static void test_a_block_that_is_not_called_costs_nothing()
{
    costTypes[0].costCycles = 65535;
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.blocks.assign(64, costEntry(0));
    EXPECT_CYCLES(kSimple, builder);
}

static void test_standard_blocks_cost()
{
    for (uint32_t key = 1; key <= 9; ++key) {
        pb::ProgramBuilder builder = pb::programWith({pb::call(0), pb::end()});
        builder.blocks = {{key, 1, ""}};
        TEST_ASSERT_EQUAL_UINT32(330 + kSimple, cyclesOf(builder, __LINE__));
    }
}

static void test_component_pins_cost()
{
    pb::ProgramBuilder builder = pb::programWith(
        {push(1), pb::setPin(fx::kMotorSpeed, 0), pb::getPin(fx::kMotorActual, 0),
         ins(op::DROP), pb::end()});
    builder.blocks = {fx::motorEntry()};
    EXPECT_CYCLES(2 * kBasic + 3 * kSimple, builder);
}

// The largest sums stay exact. They are far below 32 bits: saturation cannot be reached.
static void test_largest_programs()
{
    costTypes[0].costCycles = 65535;
    pb::ProgramBuilder calls;
    calls.code.assign(3999, pb::call(0));
    calls.code.push_back(pb::end());
    calls.blocks = {costEntry(0)};
    EXPECT_CYCLES(3999u * 65535u + kSimple, calls);

    pb::ProgramBuilder copies;
    copies.code.assign(3999, pb::scopy(0, 1));
    copies.code.push_back(pb::end());
    copies.strings = {{80, ""}, {80, ""}};
    EXPECT_CYCLES(3999u * 1160u + kSimple, copies);
}

static void test_random_programs()
{
    Rng rng(testSeed(0x71313001u));
    for (int round = 0; round < 2000; ++round) {
        pb::ProgramBuilder builder = empty();
        const uint8_t capacities[3] = {static_cast<uint8_t>(1 + rng.below(80)),
                                       static_cast<uint8_t>(1 + rng.below(80)),
                                       static_cast<uint8_t>(1 + rng.below(80))};
        for (uint8_t capacity : capacities) builder.strings.push_back({capacity, ""});
        uint32_t costs[4];
        for (int i = 0; i < 4; ++i) {
            costTypes[i].costCycles =
                rng.percent(20) ? 0 : static_cast<uint16_t>(rng.below(65536));
            costs[i] = costTypes[i].costCycles == 0 ? kDefaultCall : costTypes[i].costCycles;
            builder.blocks.push_back(costEntry(i));
        }
        builder.blocks.push_back(fx::probeEntry());  // instance 4, for the pins

        uint64_t once = 0;    // every instruction before the END, once
        uint64_t again = 0;  // the bodies of the loops, as often as they may go back
        // Where a loop may go back to: the first instruction of a group, and what is
        // before it. The stack is empty there.
        std::vector<std::pair<int32_t, uint64_t>> groups;
        uint8_t counter = 0;
        const uint32_t count = 1 + rng.below(200);
        for (uint32_t n = 0; n < count; ++n) {
            const pb::OpInfo& info = pb::kOps[rng.below(static_cast<uint32_t>(kOpCount))];
            const uint8_t code = info.code;
            if (code == op::END) continue;
            groups.push_back({static_cast<int32_t>(builder.code.size()), once});
            if (code == op::LOOP) {
                if (counter == 64) continue;
                // A JZ around the LOOP, so that what follows is reached.
                const auto& group = groups[rng.below(static_cast<uint32_t>(groups.size()))];
                const uint16_t limit = static_cast<uint16_t>(rng.below(2000));
                builder.code.push_back(push(1));
                const int32_t next = static_cast<int32_t>(builder.code.size() + 2);
                builder.code.push_back(pb::jz(next));
                builder.code.push_back(pb::loop(counter++, limit, group.first));
                once += 3 * kSimple;
                again += limit * (once - group.second);
                continue;
            }
            for (int i = 0; i < info.pops; ++i) builder.code.push_back(push(1));
            pb::Instruction instruction = ins(code);
            uint32_t cost = fixedCost(code);
            if (code == op::LOAD || code == op::STORE) instruction = ins(code, pb::kM, 0);
            if (code == op::SETPIN) instruction = pb::setPin(fx::kProbeValue, 4);
            if (code == op::GETPIN) instruction = pb::getPin(fx::kProbeSum, 4);
            if (code == op::JMP || code == op::JZ) {
                instruction = ins(code, 0, 0, static_cast<int32_t>(builder.code.size() + 1));
            }
            if (code == op::CALL) {
                const uint16_t instance = static_cast<uint16_t>(rng.below(4));
                instruction = pb::call(instance);
                cost = costs[instance];
            }
            if (code == op::SCOPY || code == op::SEQ) {
                const uint16_t first = static_cast<uint16_t>(rng.below(3));
                const int32_t second = static_cast<int32_t>(rng.below(3));
                instruction = ins(code, 0, first, second);
                const uint32_t a = capacities[first];
                const uint32_t b = capacities[second];
                cost = code == op::SCOPY ? 200 + 12 * a : 200 + 14 * (a < b ? a : b);
            }
            builder.code.push_back(instruction);
            for (int i = 0; i < info.pushes; ++i) builder.code.push_back(ins(op::DROP));
            once += cost + static_cast<uint32_t>(info.pops + info.pushes) * kSimple;
        }
        builder.code.push_back(pb::end());
        const uint64_t total = once + again + kSimple;  // END
        const uint32_t expected =
            total < UINT32_MAX ? static_cast<uint32_t>(total) : UINT32_MAX;
        char message[48];
        std::snprintf(message, sizeof(message), "round %d", round);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(expected, cyclesOf(builder, __LINE__), message);
    }
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_invalid_program_has_no_cycles);
    RUN_TEST(test_minimal_program);
    RUN_TEST(test_refused_load_has_no_cycles);
    RUN_TEST(test_a_new_load_does_not_add_up);
    RUN_TEST(test_cost_of_every_instruction);
    RUN_TEST(test_skipped_code_is_counted);
    RUN_TEST(test_loops_are_counted);
    RUN_TEST(test_loops_cost_saturates);
    RUN_TEST(test_scopy_cost);
    RUN_TEST(test_seq_cost);
    RUN_TEST(test_call_cost_comes_from_the_block);
    RUN_TEST(test_every_call_counts_its_instance);
    RUN_TEST(test_a_block_that_is_not_called_costs_nothing);
    RUN_TEST(test_standard_blocks_cost);
    RUN_TEST(test_component_pins_cost);
    RUN_TEST(test_largest_programs);
    RUN_TEST(test_random_programs);
    return UNITY_END();
}
