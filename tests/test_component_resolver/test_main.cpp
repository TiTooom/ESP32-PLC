// ComponentHost as resolver: pins seen by a program (order, types, directions), program
// validation against them, and binding of the instances.
#include <plc/component_host.h>
#include <plc/program.h>
#include <plc/vm.h>
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "../common/component_fixture.h"
#include "../common/guarded_buffer.h"
#include "../common/test_blocks.h"

using cf::Layout;
using cf::Rig;
using cf::Spec;

static std::unique_ptr<Rig> bench;

void setUp() { bench.reset(new Rig); }
void tearDown() { bench.reset(); }

static const plc::BlockType* find(const std::string& type, const std::string& name)
{
    return bench->host->find(cf::keyOf(type), name.data(), name.size());
}

struct Expected {
    const char* name;
    plc::ValueType type;
    plc::PinDirection direction;
};

static void expectPins(const plc::BlockType* type, const std::vector<Expected>& pins, int line)
{
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT(type != nullptr, at, "component not found");
    UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(pins.size()), type->pinCount, at, "pin count");
    for (size_t i = 0; i < pins.size(); ++i) {
        char message[64];
        std::snprintf(message, sizeof(message), "pin %u (%s)", static_cast<unsigned>(i),
                      pins[i].name);
        UNITY_TEST_ASSERT_EQUAL_STRING(pins[i].name, type->pins[i].name, at, message);
        UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(pins[i].type),
                                    static_cast<int>(type->pins[i].type), at, message);
        UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(pins[i].direction),
                                    static_cast<int>(type->pins[i].direction), at, message);
    }
}

constexpr auto kBool = plc::ValueType::kBool;
constexpr auto kInt = plc::ValueType::kInt;
constexpr auto kDint = plc::ValueType::kDint;
constexpr auto kReal = plc::ValueType::kReal;
constexpr auto kTime = plc::ValueType::kTime;
constexpr auto kIn = plc::PinDirection::kInput;
constexpr auto kOut = plc::PinDirection::kOutput;

static Spec fullSpec()
{
    Spec spec;
    spec.type = "Full";
    spec.version = 7;
    spec.inputs = {sim::in("a", kBool), sim::in("b", kInt), sim::in("c", kDint),
                   sim::in("d", kReal), sim::in("e", kTime)};
    spec.outputs = {sim::out("f", kBool), sim::out("g", kInt),  sim::out("h", kDint),
                    sim::out("i", kReal), sim::out("j", kTime), sim::out("k", kDint)};
    spec.command = true;
    return spec;
}

// ---- pin layout

static void test_pins_with_a_command()
{
    bench->add("m", cf::motorSpec());
    expectPins(find("Motor", "m"),
               {{"SPEED", kDint, kIn},
                {"ENABLE", kBool, kIn},
                {"execute", kBool, kIn},
                {"ACTUAL", kDint, kOut},
                {"TICKS", kDint, kOut},
                {"busy", kBool, kOut},
                {"done", kBool, kOut},
                {"valid", kBool, kOut},
                {"error", kInt, kOut}},
               __LINE__);
}

static void test_pins_without_a_command()
{
    bench->add("s", cf::sensorSpec());
    expectPins(find("Sensor", "s"),
               {{"VALUE", kInt, kOut},
                {"HIGH", kBool, kOut},
                {"valid", kBool, kOut},
                {"error", kInt, kOut}},
               __LINE__);
}

static void test_pins_without_own_pins()
{
    Spec bare;
    bare.type = "Bare";
    bench->add("bare", bare);
    bare.type = "Pulse";
    bare.command = true;
    bench->add("pulse", bare);
    expectPins(find("Bare", "bare"), {{"valid", kBool, kOut}, {"error", kInt, kOut}}, __LINE__);
    expectPins(find("Pulse", "pulse"),
               {{"execute", kBool, kIn},
                {"busy", kBool, kOut},
                {"done", kBool, kOut},
                {"valid", kBool, kOut},
                {"error", kInt, kOut}},
               __LINE__);
}

static void test_sixteen_pins()
{
    bench->add("full", fullSpec());
    expectPins(find("Full", "full"),
               {{"a", kBool, kIn},       {"b", kInt, kIn},      {"c", kDint, kIn},
                {"d", kReal, kIn},       {"e", kTime, kIn},     {"execute", kBool, kIn},
                {"f", kBool, kOut},      {"g", kInt, kOut},     {"h", kDint, kOut},
                {"i", kReal, kOut},      {"j", kTime, kOut},    {"k", kDint, kOut},
                {"busy", kBool, kOut},   {"done", kBool, kOut}, {"valid", kBool, kOut},
                {"error", kInt, kOut}},
               __LINE__);
}

static void test_block_type_fields()
{
    bench->add("full", fullSpec());
    const plc::BlockType* type = find("Full", "full");
    TEST_ASSERT_NOT_NULL(type);
    TEST_ASSERT_EQUAL_HEX32(plc::componentTypeKey("Full"), type->typeKey);
    TEST_ASSERT_EQUAL_UINT16(7, type->version);
    TEST_ASSERT_TRUE(plc::fitsEngine(*type));
}

// ---- find

static void test_find_needs_the_key_and_the_exact_name()
{
    bench->add("motor1", cf::motorSpec());
    bench->add("level", cf::sensorSpec());
    TEST_ASSERT_NOT_NULL(find("Motor", "motor1"));
    TEST_ASSERT_NULL_MESSAGE(find("Sensor", "motor1"), "key of another type");
    TEST_ASSERT_NULL_MESSAGE(find("Motor", "level"), "name of another type");
    TEST_ASSERT_NULL_MESSAGE(find("Motor", "motor"), "prefix");
    TEST_ASSERT_NULL_MESSAGE(find("Motor", "motor12"), "longer");
    TEST_ASSERT_NULL_MESSAGE(find("Motor", "Motor1"), "case");
    TEST_ASSERT_NULL_MESSAGE(find("Motor", ""), "empty name");
    TEST_ASSERT_NULL_MESSAGE(find("Motor", std::string("motor1\0", 7)), "zero byte");
    TEST_ASSERT_NULL(bench->host->find(0, "motor1", 6));
}

static void test_find_reads_only_the_given_length()
{
    bench->add("motor1", cf::motorSpec());
    const char text[] = {'m', 'o', 't', 'o', 'r', '1', 'X', 'Y'};
    TEST_ASSERT_NOT_NULL(bench->host->find(cf::keyOf("Motor"), text, 6));
    TEST_ASSERT_NULL(bench->host->find(cf::keyOf("Motor"), text, 5));
    TEST_ASSERT_NULL(bench->host->find(cf::keyOf("Motor"), text, 8));
    GuardedBuffer guarded;
    const uint8_t* name = guarded.assign(reinterpret_cast<const uint8_t*>(text), 6);
    TEST_ASSERT_NOT_NULL(
        bench->host->find(cf::keyOf("Motor"), reinterpret_cast<const char*>(name), 6));
}

static void test_find_is_stable_and_calls_nothing()
{
    cf::SimComponent& motor = bench->add("motor1", cf::motorSpec());
    const plc::BlockType* first = find("Motor", "motor1");
    for (int i = 0; i < 5; ++i) TEST_ASSERT_EQUAL_PTR(first, find("Motor", "motor1"));
    TEST_ASSERT_TRUE(motor.log.empty());
}

// ---- program validation

static plc::LoadResult tryLoad(const std::vector<pb::Instruction>& code,
                               const std::vector<pb::BlockEntry>& blocks)
{
    pb::ProgramBuilder builder = pb::programWith(code);
    builder.blocks = blocks;
    bench->binary = builder.build().bytes;
    return bench->program->load(bench->binary.data(), bench->binary.size(), bench->blocks,
                                bench->host.get());
}

static void test_setpin_and_getpin_follow_the_directions()
{
    bench->add("full", fullSpec());
    const std::vector<pb::BlockEntry> blocks = {cf::entryOf(fullSpec(), "full")};
    const Layout layout = cf::layoutOf(fullSpec());
    TEST_ASSERT_EQUAL_INT(16, layout.total());
    for (uint8_t pin = 0; pin < 18; ++pin) {
        const bool input = pin <= layout.execute();
        const bool output = pin > layout.execute() && pin < 16;
        const plc::LoadResult set =
            tryLoad({pb::push(0), pb::setPin(pin, 0), pb::end()}, blocks);
        const plc::LoadResult get =
            tryLoad({pb::getPin(pin, 0), pb::ins(pb::op::DROP), pb::end()}, blocks);
        char message[32];
        std::snprintf(message, sizeof(message), "pin %u", pin);
        TEST_ASSERT_EQUAL_INT_MESSAGE(
            static_cast<int>(input ? plc::LoadError::kNone : plc::LoadError::kBadOperand),
            static_cast<int>(set.error), message);
        TEST_ASSERT_EQUAL_INT_MESSAGE(
            static_cast<int>(output ? plc::LoadError::kNone : plc::LoadError::kBadOperand),
            static_cast<int>(get.error), message);
    }
}

static void test_component_cannot_be_called()
{
    bench->add("m", cf::motorSpec());
    const plc::LoadResult result =
        tryLoad({pb::call(0), pb::end()}, {cf::entryOf(cf::motorSpec(), "m")});
    TEST_ASSERT_EQUAL_INT(static_cast<int>(plc::LoadError::kBadOperand),
                          static_cast<int>(result.error));
}

static void expectLoadError(const pb::BlockEntry& entry, plc::LoadError expected, int line)
{
    const plc::LoadResult result = tryLoad({pb::end()}, {entry});
    UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(expected), static_cast<int>(result.error),
                                static_cast<UNITY_LINE_TYPE>(line), plc::toString(result.error));
}

static void test_missing_component_or_other_version()
{
    bench->add("m", cf::motorSpec());
    pb::BlockEntry entry = cf::entryOf(cf::motorSpec(), "m");
    expectLoadError(entry, plc::LoadError::kNone, __LINE__);
    entry.name = "other";
    expectLoadError(entry, plc::LoadError::kUnknownBlock, __LINE__);
    entry = cf::entryOf(cf::sensorSpec(), "m");
    expectLoadError(entry, plc::LoadError::kUnknownBlock, __LINE__);
    for (uint16_t version : {0, 1, 3, 65535}) {
        entry = cf::entryOf(cf::motorSpec(), "m");
        entry.version = version;
        expectLoadError(entry, plc::LoadError::kBlockVersion, __LINE__);
    }
}

// A refused component is unknown to programs.
static void test_refused_component_is_unknown()
{
    Spec spec = cf::motorSpec();
    spec.inputs.assign(20, sim::in("x"));
    cf::SimComponent component(bench->clock, spec);
    TEST_ASSERT_FALSE(bench->host->add("m", component));
    expectLoadError(cf::entryOf(spec, "m"), plc::LoadError::kUnknownBlock, __LINE__);
}

// ---- binding

static Spec numberedSpec()
{
    Spec spec;
    spec.type = "Numbered";
    spec.inputs = {sim::in("IN")};
    spec.outputs = {sim::out("OUT")};
    return spec;
}

// Instances are bound by name, whatever their order in the program and the host, and
// standard blocks in between are left alone.
static void test_instances_are_bound_by_name()
{
    for (int i = 0; i < 4; ++i) {
        bench->add("n" + std::to_string(i), numberedSpec()).outputs[0] = 100 + i;
    }
    bench->blocks.add(fx::kProbe);
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.blocks = {cf::entryOf(numberedSpec(), "n2"), fx::probeEntry(),
                      cf::entryOf(numberedSpec(), "n0"), fx::probeEntry(),
                      cf::entryOf(numberedSpec(), "n3"), cf::entryOf(numberedSpec(), "n1")};
    bench->load(builder);
    bench->instances = {2, 5, 0, 4};
    for (int i = 0; i < 4; ++i) bench->input(static_cast<size_t>(i), 0, 200 + i);
    for (int pin = 0; pin < 16; ++pin) {
        bench->memory->pins[1][pin] = bench->memory->pins[3][pin] = -5 - pin;
    }
    bench->scan(true);
    bench->host->serviceAll();
    bench->clock.advanceMs(10);
    bench->host->serviceAll();
    bench->scan(true);
    for (int i = 0; i < 4; ++i) {
        const size_t index = static_cast<size_t>(i);
        TEST_ASSERT_EQUAL_INT32(100 + i, bench->out(index, 0));
        TEST_ASSERT_EQUAL_INT32(200 + i, bench->part(index).lastUpdate().inputs[0]);
    }
    for (int pin = 0; pin < 16; ++pin) {
        TEST_ASSERT_EQUAL_INT32(-5 - pin, bench->memory->pins[1][pin]);
        TEST_ASSERT_EQUAL_INT32(-5 - pin, bench->memory->pins[3][pin]);
    }
}

// beginScan writes the output pins of bound instances and nothing else.
static void test_only_output_pins_are_written()
{
    bench->add("m", cf::motorSpec());
    bench->add("unused", cf::sensorSpec());
    bench->bind({0});
    for (auto& instance : bench->memory->pins) {
        for (int32_t& pin : instance) pin = 0x5A5A;
    }
    bench->look();
    const Layout layout = bench->layout(0);
    for (size_t instance = 0; instance < plc::kMaxBlocks; ++instance) {
        for (size_t pin = 0; pin < plc::kMaxPins; ++pin) {
            const bool output = instance == 0 && pin > layout.execute() && pin < layout.total();
            TEST_ASSERT_EQUAL_INT32(output ? 0 : 0x5A5A, bench->memory->pins[instance][pin]);
        }
    }
}

static void test_endscan_changes_no_pin()
{
    bench->add("m", cf::motorSpec());
    bench->bind();
    for (int32_t& pin : bench->memory->pins[0]) pin = 7;
    bench->end(true);
    bench->end(false);
    for (int32_t pin : bench->memory->pins[0]) TEST_ASSERT_EQUAL_INT32(7, pin);
}

static void test_program_without_components_unbinds()
{
    bench->add("m", cf::motorSpec()).outputs[0] = 5;
    bench->bind();
    bench->bind({});
    for (auto& instance : bench->memory->pins) {
        for (int32_t& pin : instance) pin = 77;
    }
    bench->scan(true);
    bench->service();
    bench->step();
    bench->scan(true);
    for (const auto& instance : bench->memory->pins) {
        for (int32_t pin : instance) TEST_ASSERT_EQUAL_INT32(77, pin);
    }
}

static void test_rebinding_moves_the_pins()
{
    bench->add("a", numberedSpec()).outputs[0] = 11;
    bench->add("b", numberedSpec()).outputs[0] = 22;
    bench->bind({0, 1});
    bench->host->serviceAll();
    bench->clock.advanceMs(10);
    bench->scan(false);
    bench->bind({1});
    bench->instances = {-1, 0};
    bench->scan(true);
    bench->host->serviceAll();
    bench->clock.advanceMs(10);
    bench->host->serviceAll();
    for (auto& instance : bench->memory->pins) {
        for (int32_t& pin : instance) pin = 0;
    }
    bench->scan(true);
    TEST_ASSERT_EQUAL_INT32(22, bench->out(1, 0));
    for (int32_t pin : bench->memory->pins[1]) TEST_ASSERT_EQUAL_INT32(0, pin);
}

// ---- through the virtual machine

static void run()
{
    TEST_ASSERT_TRUE(plc::run(*bench->program, *bench->memory, 0).ok());
}

static void test_values_through_a_program()
{
    cf::SimComponent& full = bench->add("full", fullSpec());
    const Layout layout = cf::layoutOf(fullSpec());
    std::vector<pb::Instruction> code;
    for (int i = 0; i < 5; ++i) {
        code.push_back(pb::load(pb::kD, static_cast<uint16_t>(i)));
        code.push_back(pb::setPin(layout.in(i), 0));
    }
    for (int i = 0; i < 6; ++i) {
        code.push_back(pb::getPin(layout.out(i), 0));
        code.push_back(pb::store(pb::kD, static_cast<uint16_t>(10 + i)));
    }
    code.push_back(pb::getPin(layout.valid(), 0));
    code.push_back(pb::store(pb::kD, 20));
    code.push_back(pb::getPin(layout.error(), 0));
    code.push_back(pb::store(pb::kD, 21));
    code.push_back(pb::end());
    pb::ProgramBuilder builder = pb::programWith(code);
    builder.blocks = {cf::entryOf(fullSpec(), "full")};
    builder.data = {42,  100000, -2000000000, pb::realBits(1.5f), 123456};
    builder.data.resize(24, 0);
    bench->load(builder);
    bench->instances = {0};
    // BOOL and INT values out of range are normalized on both sides.
    full.outputs = {9, -100000, 2000000000, pb::realBits(-2.5f), 654321, -1};

    run();
    bench->end(true);
    bench->service();
    bench->step();
    bench->look();
    run();

    const std::vector<int32_t> received = full.lastUpdate().inputs;
    const std::vector<int32_t> expected = {1, 32767, -2000000000, pb::realBits(1.5f), 123456};
    TEST_ASSERT_EQUAL_INT(5, static_cast<int>(received.size()));
    for (size_t i = 0; i < 5; ++i) TEST_ASSERT_EQUAL_INT32(expected[i], received[i]);
    const int32_t outputs[] = {1, -32768, 2000000000, pb::realBits(-2.5f), 654321, -1};
    for (size_t i = 0; i < 6; ++i) {
        TEST_ASSERT_EQUAL_INT32(outputs[i], bench->memory->data[10 + i]);
    }
    TEST_ASSERT_EQUAL_INT32(1, bench->memory->data[20]);
    TEST_ASSERT_EQUAL_INT32(0, bench->memory->data[21]);
}

static void test_sixteen_components_of_sixteen_pins()
{
    for (int i = 0; i < 16; ++i) {
        cf::SimComponent& part = bench->add("f" + std::to_string(i), fullSpec());
        for (size_t k = 0; k < part.outputs.size(); ++k) {
            part.outputs[k] = i * 100 + static_cast<int32_t>(k);
        }
    }
    bench->bind();
    for (size_t i = 0; i < 16; ++i) bench->input(i, 4, static_cast<int32_t>(1000 + i));
    bench->scan(true);
    bench->host->serviceAll();
    bench->clock.advanceMs(10);
    bench->host->serviceAll();
    bench->scan(true);
    for (size_t i = 0; i < 16; ++i) {
        TEST_ASSERT_EQUAL_INT32(1000 + static_cast<int32_t>(i),
                                bench->part(i).lastUpdate().inputs[4]);
        for (int k = 0; k < 6; ++k) {
            TEST_ASSERT_EQUAL_INT32(static_cast<int32_t>(i) * 100 + k, bench->out(i, k));
        }
        EXPECT_STATUS(*bench, i, 1, 0);
    }
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_pins_with_a_command);
    RUN_TEST(test_pins_without_a_command);
    RUN_TEST(test_pins_without_own_pins);
    RUN_TEST(test_sixteen_pins);
    RUN_TEST(test_block_type_fields);
    RUN_TEST(test_find_needs_the_key_and_the_exact_name);
    RUN_TEST(test_find_reads_only_the_given_length);
    RUN_TEST(test_find_is_stable_and_calls_nothing);
    RUN_TEST(test_setpin_and_getpin_follow_the_directions);
    RUN_TEST(test_component_cannot_be_called);
    RUN_TEST(test_missing_component_or_other_version);
    RUN_TEST(test_refused_component_is_unknown);
    RUN_TEST(test_instances_are_bound_by_name);
    RUN_TEST(test_only_output_pins_are_written);
    RUN_TEST(test_endscan_changes_no_pin);
    RUN_TEST(test_program_without_components_unbinds);
    RUN_TEST(test_rebinding_moves_the_pins);
    RUN_TEST(test_values_through_a_program);
    RUN_TEST(test_sixteen_components_of_sixteen_pins);
    return UNITY_END();
}
