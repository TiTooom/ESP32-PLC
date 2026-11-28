// Virtual machine: block instances (SETPIN, GETPIN, CALL), components and strings.
#include <plc/config.h>
#include <plc/memory.h>
#include <plc/vm.h>
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../common/vm_fixture.h"

namespace op = pb::op;
using pb::ins;
using pb::push;
using pb::store;
using vmt::rig;

void setUp()
{
    rig().resolver.type = &fx::kMotor;  // one test replaces it
}
void tearDown() {}

static pb::ProgramBuilder withBlocks(std::vector<pb::Instruction> code,
                                     std::vector<pb::BlockEntry> blocks)
{
    code.push_back(pb::end());
    pb::ProgramBuilder builder = vmt::resources(std::move(code));
    builder.blocks = std::move(blocks);
    return builder;
}

static pb::ProgramBuilder withStrings(std::vector<pb::Instruction> code,
                                      std::vector<pb::StringEntry> strings)
{
    code.push_back(pb::end());
    pb::ProgramBuilder builder = vmt::resources(std::move(code));
    builder.strings = std::move(strings);
    return builder;
}

// ---- blocks

static void test_setpin_call_getpin()
{
    rig().load(withBlocks({push(40), pb::setPin(fx::kProbeValue, 0), push(1),
                           pb::setPin(fx::kProbeEnable, 0), pb::call(0),
                           pb::getPin(fx::kProbeSum, 0), store(pb::kD, 0),
                           pb::getPin(fx::kProbeCalls, 0), store(pb::kD, 1)},
                          {fx::probeEntry()}),
               __LINE__);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(41, rig().memory.data[0]);
    TEST_ASSERT_EQUAL_INT32(1, rig().memory.data[1]);
    TEST_ASSERT_EQUAL_INT32(40, rig().memory.pins[0][fx::kProbeValue]);
    TEST_ASSERT_EQUAL_INT32(41, rig().memory.pins[0][fx::kProbeSum]);
}

static void test_setpin_keeps_32_bits()
{
    for (int32_t value : {0, -1, INT32_MIN, INT32_MAX}) {
        rig().load(withBlocks({push(value), pb::setPin(fx::kProbeValue, 0)}, {fx::probeEntry()}),
                   __LINE__);
        vmt::runOk(__LINE__);
        TEST_ASSERT_EQUAL_INT32(value, rig().memory.pins[0][fx::kProbeValue]);
    }
}

// Stores `value` into a pin of the TYPED block (standard or component).
static int32_t setTyped(uint8_t pin, int32_t value, bool component, int line)
{
    rig().resolver.type = component ? &fx::kTypedComponent : &fx::kMotor;
    rig().load(withBlocks({push(1234), push(value), pb::setPin(pin, 0), store(pb::kD, 0)},
                          {component ? fx::motorEntry() : fx::typedEntry()}),
               line);
    vmt::runOk(line);
    UNITY_TEST_ASSERT_EQUAL_INT32(1234, rig().memory.data[0], line, "SETPIN popped too much");
    return rig().memory.pins[0][pin];
}

static void test_setpin_bool_stores_0_or_1()
{
    for (bool component : {false, true}) {
        for (int32_t value : {1, 2, -1, 0x100, 0x10000, static_cast<int>(INT32_MIN),
                              static_cast<int>(INT32_MAX)}) {
            TEST_ASSERT_EQUAL_INT32(1, setTyped(fx::kTypedBool, value, component, __LINE__));
        }
        TEST_ASSERT_EQUAL_INT32(0, setTyped(fx::kTypedBool, 0, component, __LINE__));
    }
}

static void test_setpin_int_is_clamped()
{
    const int32_t cases[][2] = {{0, 0},           {-1, -1},         {32767, 32767},
                                {32768, 32767},   {0x10000, 32767}, {INT32_MAX, 32767},
                                {-32768, -32768}, {-32769, -32768}, {-65536, -32768},
                                {INT32_MIN, -32768}};
    for (bool component : {false, true}) {
        for (const auto& item : cases) {
            TEST_ASSERT_EQUAL_INT32(item[1],
                                    setTyped(fx::kTypedInt, item[0], component, __LINE__));
        }
    }
}

static void test_setpin_other_types_keep_the_value()
{
    for (bool component : {false, true}) {
        for (uint8_t pin : {fx::kTypedDint, fx::kTypedReal, fx::kTypedTime}) {
            for (int32_t value : {0, 2, -1, 40000, 0x7FC00001, static_cast<int>(INT32_MIN),
                                  static_cast<int>(INT32_MAX)}) {
                TEST_ASSERT_EQUAL_INT32(value, setTyped(pin, value, component, __LINE__));
            }
        }
    }
}

// The block sees the converted value.
static void test_block_receives_a_converted_bool()
{
    rig().load(withBlocks({push(10), pb::setPin(fx::kProbeValue, 0), push(500),
                           pb::setPin(fx::kProbeEnable, 0), pb::call(0)},
                          {fx::probeEntry()}),
               __LINE__);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(11, rig().memory.pins[0][fx::kProbeSum]);
}

static void test_setpin_alone_does_not_run_the_block()
{
    rig().load(withBlocks({push(5), pb::setPin(fx::kProbeValue, 0),
                           pb::getPin(fx::kProbeCalls, 0), store(pb::kD, 0)},
                          {fx::probeEntry()}),
               __LINE__);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(0, rig().memory.data[0]);
    TEST_ASSERT_EQUAL_INT32(0, rig().memory.pins[0][fx::kProbeSum]);
}

static void test_getpin_reads_the_pin_memory()
{
    rig().load(withBlocks({pb::getPin(fx::kProbeNow, 0), store(pb::kD, 0)}, {fx::probeEntry()}),
               __LINE__);
    rig().memory.pins[0][fx::kProbeNow] = -777;
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(-777, rig().memory.data[0]);
}

static void test_call_receives_the_scan_time()
{
    rig().load(withBlocks({pb::call(0), pb::getPin(fx::kProbeNow, 0), store(pb::kD, 0)},
                          {fx::probeEntry()}),
               __LINE__);
    // Includes the wrap of the millisecond counter.
    for (uint32_t now : {0u, 1u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu, 0u, 5u}) {
        vmt::runOk(__LINE__, now);
        TEST_ASSERT_EQUAL_HEX32(now, static_cast<uint32_t>(rig().memory.data[0]));
    }
}

static void test_state_persists_between_scans()
{
    rig().load(withBlocks({pb::call(0)}, {fx::probeEntry()}), __LINE__);
    for (int i = 1; i <= 10; ++i) {
        vmt::runOk(__LINE__);
        TEST_ASSERT_EQUAL_INT32(i, rig().memory.pins[0][fx::kProbeCalls]);
    }
    rig().memory.reset(rig().program);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(1, rig().memory.pins[0][fx::kProbeCalls]);
}

static void test_pins_persist_between_scans()
{
    rig().load(withBlocks({pb::call(0)}, {fx::probeEntry()}), __LINE__);
    rig().memory.pins[0][fx::kProbeValue] = 12;
    vmt::runOk(__LINE__);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(12, rig().memory.pins[0][fx::kProbeValue]);
    TEST_ASSERT_EQUAL_INT32(12, rig().memory.pins[0][fx::kProbeSum]);
}

static void test_instances_are_independent()
{
    rig().load(withBlocks({push(10), pb::setPin(0, 0), push(20), pb::setPin(0, 1), pb::call(0),
                           pb::call(1), pb::call(0)},
                          {fx::probeEntry(), fx::probeEntry()}),
               __LINE__);
    vmt::runOk(__LINE__);
    vmt::runOk(__LINE__);
    const plc::Memory& memory = rig().memory;
    TEST_ASSERT_EQUAL_INT32(4, memory.pins[0][fx::kProbeCalls]);
    TEST_ASSERT_EQUAL_INT32(2, memory.pins[1][fx::kProbeCalls]);
    TEST_ASSERT_EQUAL_INT32(10, memory.pins[0][fx::kProbeSum]);
    TEST_ASSERT_EQUAL_INT32(20, memory.pins[1][fx::kProbeSum]);
}

static void test_skipped_call_does_not_run()
{
    rig().load(withBlocks({pb::load(pb::kM, 0), pb::jz(3), pb::call(0)}, {fx::probeEntry()}),
               __LINE__);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(0, rig().memory.pins[0][fx::kProbeCalls]);
    rig().memory.memoryBits[0] = 1;
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(1, rig().memory.pins[0][fx::kProbeCalls]);
}

static void test_all_eight_pins_and_full_state()
{
    rig().load(withBlocks({push(1), pb::setPin(0, 0), push(20), pb::setPin(1, 0), push(300),
                           pb::setPin(2, 0), push(4000), pb::setPin(3, 0), pb::call(0),
                           pb::getPin(fx::kFullTotal, 0), store(pb::kD, 0)},
                          {fx::fullEntry()}),
               __LINE__);
    for (int i = 1; i <= 3; ++i) {
        vmt::runOk(__LINE__);
        TEST_ASSERT_EQUAL_INT32(4321, rig().memory.data[0]);
        TEST_ASSERT_EQUAL_INT32(i, rig().memory.pins[0][fx::kFullCount]);
        TEST_ASSERT_EQUAL_INT32(1, rig().memory.pins[0][fx::kFullConsistent]);
        TEST_ASSERT_EQUAL_INT32(1, rig().memory.pins[0][fx::kFullAligned]);
    }
}

static void test_sixty_four_instances()
{
    std::vector<pb::Instruction> code;
    for (uint16_t i = 0; i < 64; ++i) {
        // Instance i is called once, or twice when i is odd.
        code.push_back(pb::call(i));
        if (i % 2 == 1) {
            code.push_back(pb::call(i));
        }
    }
    rig().load(withBlocks(code, std::vector<pb::BlockEntry>(64, fx::fullEntry())), __LINE__);
    for (int scan = 1; scan <= 3; ++scan) {
        vmt::runOk(__LINE__);
    }
    for (int i = 0; i < 64; ++i) {
        TEST_ASSERT_EQUAL_INT32(i % 2 == 1 ? 6 : 3, rig().memory.pins[i][fx::kFullCount]);
        TEST_ASSERT_EQUAL_INT32(1, rig().memory.pins[i][fx::kFullConsistent]);
        TEST_ASSERT_EQUAL_INT32(1, rig().memory.pins[i][fx::kFullAligned]);
    }
}

static void test_component_pins()
{
    fx::componentSteps = 0;
    rig().load(withBlocks({push(55), pb::setPin(fx::kMotorSpeed, 1),
                           pb::getPin(fx::kMotorActual, 1), store(pb::kD, 0), pb::call(0)},
                          {fx::probeEntry(), fx::motorEntry()}),
               __LINE__);
    rig().memory.pins[1][fx::kMotorActual] = 54;
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(55, rig().memory.pins[1][fx::kMotorSpeed]);
    TEST_ASSERT_EQUAL_INT32(54, rig().memory.data[0]);
    TEST_ASSERT_EQUAL_INT(0, fx::componentSteps);
}

// ---- strings

static void expectString(int index, const std::string& text, int capacity, int line)
{
    const plc::StringSlot& slot = rig().memory.strings[index];
    UNITY_TEST_ASSERT_EQUAL_INT(capacity, slot.capacity, line, "capacity changed");
    UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(text.size()), slot.length, line, "length");
    if (!text.empty()) {
        UNITY_TEST_ASSERT_EQUAL_MEMORY(text.data(), slot.text, text.size(), line, "text");
    }
    UNITY_TEST_ASSERT_EQUAL_INT(0, slot.text[text.size()], line, "missing terminator");
}

static void test_scopy()
{
    rig().load(withStrings({pb::scopy(0, 1)}, {{10, "old"}, {20, "newtext"}}), __LINE__);
    vmt::runOk(__LINE__);
    expectString(0, "newtext", 10, __LINE__);
    expectString(1, "newtext", 20, __LINE__);
}

static void test_scopy_truncates()
{
    rig().load(withStrings({pb::scopy(0, 2), pb::scopy(1, 2)},
                           {{3, ""}, {1, "z"}, {20, "abcdef"}, {5, "keep"}}),
               __LINE__);
    vmt::runOk(__LINE__);
    expectString(0, "abc", 3, __LINE__);
    expectString(1, "a", 1, __LINE__);
    expectString(2, "abcdef", 20, __LINE__);
    expectString(3, "keep", 5, __LINE__);
}

static void test_scopy_shorter_and_empty()
{
    rig().load(withStrings({pb::scopy(0, 1), pb::scopy(2, 3)},
                           {{10, "abcdefgh"}, {10, "xy"}, {10, "full"}, {10, ""}}),
               __LINE__);
    vmt::runOk(__LINE__);
    expectString(0, "xy", 10, __LINE__);
    expectString(2, "", 10, __LINE__);
}

static void test_scopy_on_itself()
{
    rig().load(withStrings({pb::scopy(0, 0), pb::scopy(1, 1)}, {{8, "same"}, {4, "full"}}),
               __LINE__);
    vmt::runOk(__LINE__);
    expectString(0, "same", 8, __LINE__);
    expectString(1, "full", 4, __LINE__);
}

static void test_scopy_full_capacity_in_the_last_slot()
{
    pb::ProgramBuilder builder = pb::programWith({pb::scopy(31, 30), pb::scopy(0, 31), pb::end()});
    builder.strings.assign(32, {80, ""});
    builder.strings[30] = {80, std::string(80, 'q')};
    rig().load(builder, __LINE__);
    vmt::runOk(__LINE__);
    expectString(31, std::string(80, 'q'), 80, __LINE__);
    expectString(0, std::string(80, 'q'), 80, __LINE__);
    expectString(1, "", 80, __LINE__);
}

// Copy onto itself at the extreme capacities, repeated, with its neighbours unchanged.
static void test_scopy_on_itself_at_extreme_capacities()
{
    const pb::StringEntry cases[] = {{1, ""},   {1, "x"},
                                     {80, ""},  {80, "x"},
                                     {80, std::string(79, 'm')}, {80, std::string(80, 'f')}};
    for (const pb::StringEntry& item : cases) {
        pb::ProgramBuilder builder = pb::programWith(
            {pb::scopy(1, 1), pb::scopy(1, 1), pb::scopy(31, 31), pb::end()});
        builder.strings.assign(32, {80, std::string(80, 'n')});
        builder.strings[1] = item;
        builder.strings[31] = item;
        rig().load(builder, __LINE__);
        for (int scan = 0; scan < 3; ++scan) {
            vmt::runOk(__LINE__);
            expectString(1, item.text, item.capacity, __LINE__);
            expectString(31, item.text, item.capacity, __LINE__);
            expectString(0, std::string(80, 'n'), 80, __LINE__);
            expectString(2, std::string(80, 'n'), 80, __LINE__);
            expectString(30, std::string(80, 'n'), 80, __LINE__);
        }
    }
}

static void test_scopy_between_extreme_capacities()
{
    const std::string full(80, 'F');
    rig().load(withStrings({pb::scopy(1, 0), pb::scopy(3, 2), pb::scopy(5, 4), pb::scopy(7, 6)},
                           {{80, full}, {1, ""},                   // 80 into 1
                            {1, "s"}, {80, std::string(80, 'o')},  // 1 into a full 80
                            {1, ""}, {80, std::string(80, 'o')},   // empty into a full 80
                            {80, full}, {80, ""}}),                // 80 into 80
               __LINE__);
    vmt::runOk(__LINE__);
    expectString(0, full, 80, __LINE__);
    expectString(1, "F", 1, __LINE__);
    expectString(2, "s", 1, __LINE__);
    expectString(3, "s", 80, __LINE__);
    expectString(5, "", 80, __LINE__);
    expectString(7, full, 80, __LINE__);
}

// Lengths and capacities damaged in memory never lead past a slot.
static void test_strings_damaged_in_memory()
{
    for (bool itself : {false, true}) {
        rig().load(withStrings({pb::scopy(1, itself ? 1 : 0), pb::seq(0, 1), store(pb::kD, 0)},
                               {{80, "abc"}, {80, "abc"}, {80, "guard"}}),
                   __LINE__);
        for (int i = 0; i < 2; ++i) {
            plc::StringSlot& slot = rig().memory.strings[i];
            std::memset(slot.text, 'd', plc::kMaxStringCapacity);
            slot.length = 255;
            slot.capacity = 255;
        }
        vmt::runOk(__LINE__);
        const plc::StringSlot& copy = rig().memory.strings[1];
        TEST_ASSERT_EQUAL_UINT8(80, copy.length);
        TEST_ASSERT_EQUAL_CHAR('\0', copy.text[80]);
        expectString(2, "guard", 80, __LINE__);
    }
}

static int32_t compare(const pb::StringEntry& left, const pb::StringEntry& right, int line)
{
    rig().load(withStrings({pb::seq(0, 1), store(pb::kD, 0)}, {left, right}), line);
    vmt::runOk(line);
    return rig().memory.data[0];
}

static void test_seq()
{
    TEST_ASSERT_EQUAL_INT32(1, compare({10, "hello"}, {10, "hello"}, __LINE__));
    TEST_ASSERT_EQUAL_INT32(1, compare({5, "hello"}, {80, "hello"}, __LINE__));
    TEST_ASSERT_EQUAL_INT32(1, compare({1, ""}, {80, ""}, __LINE__));
    TEST_ASSERT_EQUAL_INT32(0, compare({10, "hello"}, {10, "hellO"}, __LINE__));
    TEST_ASSERT_EQUAL_INT32(0, compare({10, "Hello"}, {10, "hello"}, __LINE__));
    TEST_ASSERT_EQUAL_INT32(0, compare({10, "hell"}, {10, "hello"}, __LINE__));
    TEST_ASSERT_EQUAL_INT32(0, compare({10, "hello"}, {10, "hell"}, __LINE__));
    TEST_ASSERT_EQUAL_INT32(0, compare({10, ""}, {10, "a"}, __LINE__));
    TEST_ASSERT_EQUAL_INT32(0, compare({10, "a\x80"}, {10, "a\x81"}, __LINE__));
    TEST_ASSERT_EQUAL_INT32(
        1, compare({80, std::string(80, 'k')}, {80, std::string(80, 'k')}, __LINE__));
    TEST_ASSERT_EQUAL_INT32(
        0, compare({80, std::string(80, 'k')}, {80, std::string(79, 'k') + "l"}, __LINE__));
}

static void test_seq_between_extreme_capacities()
{
    TEST_ASSERT_EQUAL_INT32(1, compare({1, "a"}, {80, "a"}, __LINE__));
    TEST_ASSERT_EQUAL_INT32(1, compare({80, "a"}, {1, "a"}, __LINE__));
    TEST_ASSERT_EQUAL_INT32(0, compare({1, "a"}, {80, std::string(80, 'a')}, __LINE__));
    TEST_ASSERT_EQUAL_INT32(0, compare({80, std::string(80, 'a')}, {1, "a"}, __LINE__));
}

static void test_seq_with_itself()
{
    rig().load(withStrings({pb::seq(0, 0), store(pb::kD, 0)}, {{4, "ab"}}), __LINE__);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(1, rig().memory.data[0]);
}

// Bytes left behind by a longer text do not count.
static void test_seq_after_a_shorter_copy()
{
    rig().load(withStrings({pb::scopy(0, 2), pb::scopy(1, 2), pb::seq(0, 1), store(pb::kD, 0)},
                           {{10, "abcdefgh"}, {10, "12345678"}, {10, "hi"}}),
               __LINE__);
    rig().memory.strings[0].text[5] = 'X';
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(1, rig().memory.data[0]);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_setpin_call_getpin);
    RUN_TEST(test_setpin_keeps_32_bits);
    RUN_TEST(test_setpin_bool_stores_0_or_1);
    RUN_TEST(test_setpin_int_is_clamped);
    RUN_TEST(test_setpin_other_types_keep_the_value);
    RUN_TEST(test_block_receives_a_converted_bool);
    RUN_TEST(test_setpin_alone_does_not_run_the_block);
    RUN_TEST(test_getpin_reads_the_pin_memory);
    RUN_TEST(test_call_receives_the_scan_time);
    RUN_TEST(test_state_persists_between_scans);
    RUN_TEST(test_pins_persist_between_scans);
    RUN_TEST(test_instances_are_independent);
    RUN_TEST(test_skipped_call_does_not_run);
    RUN_TEST(test_all_eight_pins_and_full_state);
    RUN_TEST(test_sixty_four_instances);
    RUN_TEST(test_component_pins);
    RUN_TEST(test_scopy);
    RUN_TEST(test_scopy_truncates);
    RUN_TEST(test_scopy_shorter_and_empty);
    RUN_TEST(test_scopy_on_itself);
    RUN_TEST(test_scopy_full_capacity_in_the_last_slot);
    RUN_TEST(test_scopy_on_itself_at_extreme_capacities);
    RUN_TEST(test_scopy_between_extreme_capacities);
    RUN_TEST(test_strings_damaged_in_memory);
    RUN_TEST(test_seq_between_extreme_capacities);
    RUN_TEST(test_seq);
    RUN_TEST(test_seq_with_itself);
    RUN_TEST(test_seq_after_a_shorter_copy);
    return UNITY_END();
}
