// Controller: loading programs. A refused load changes nothing, and the caller's buffer
// is never used after load returns.
#include <plc/config.h>
#include <plc/controller.h>
#include <plc/program.h>
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../common/controller_fixture.h"
#include "../common/guarded_buffer.h"

using ct::bench;
using Bytes = std::vector<uint8_t>;

void setUp() { ct::reset(); }
void tearDown() { ct::slot().reset(); }

static GuardedBuffer& guarded()
{
    static GuardedBuffer buffer;
    return buffer;
}

// Writes the tag to QW2 and 1 to Q1.
static pb::ProgramBuilder tagProgram(int32_t tag)
{
    pb::ProgramBuilder builder = pb::programWith(
        {pb::push(1), pb::store(pb::kQ, 1), pb::push(tag), pb::store(pb::kQW, 2), pb::end()});
    builder.outputBits = 8;
    builder.outputWords = 4;
    return builder;
}

// A program of exactly the maximum size.
static pb::ProgramBuilder largestProgram(int32_t tag)
{
    pb::ProgramBuilder builder = tagProgram(tag);
    builder.code.pop_back();
    while (builder.code.size() < plc::kMaxInstructions - 1) {
        builder.code.push_back(pb::ins(pb::op::NOP));
    }
    builder.code.push_back(pb::end());
    builder.data.assign(
        (plc::kMaxProgramSize - pb::header::kSize - plc::kMaxInstructions * 8) / 4, 7);
    return builder;
}

// From STOP: runs the loaded program for two cycles, checks its tag and stops.
static void expectRunningTag(int32_t tag, int line)
{
    bench().plc().requestRun();
    for (int i = 0; i < 2; ++i) {
        bench().scan();
        ct::expectState(plc::State::kRun, "running the loaded program", line);
        ct::expectPlantOutputs(tag, line);
    }
    bench().plc().requestStop();
    bench().scan();
    ct::expectState(plc::State::kStop, "stopping", line);
}

static void expectLoaded(const pb::ProgramBuilder& builder, int line)
{
    const plc::LoadResult result = bench().load(builder);
    char message[96];
    std::snprintf(message, sizeof(message), "load refused: %s at %lu",
                  plc::toString(result.error), static_cast<unsigned long>(result.position));
    UNITY_TEST_ASSERT(result.ok(), static_cast<UNITY_LINE_TYPE>(line), message);
}

struct Bad {
    std::string what;
    Bytes bytes;
};

// Binaries the engine must refuse, all derived from a program tagged 66.
static std::vector<Bad> badBinaries()
{
    std::vector<Bad> list;
    const pb::Binary good = ct::plant(66).build();
    const auto corrupt = [&list, &good](const char* what, size_t at, uint8_t value, bool seal) {
        pb::Binary copy = good;
        copy.setU8(at, value);
        if (seal) copy.fixCrc();
        list.push_back({what, copy.bytes});
    };
    corrupt("magic", 0, 'X', true);
    corrupt("format version", pb::header::kVersion, 2, true);
    corrupt("CRC", pb::header::kCrc, static_cast<uint8_t>(good.u8(pb::header::kCrc) ^ 1), false);
    corrupt("one byte of code", pb::Binary::instructionOffset(2) + 4, 99, false);
    corrupt("retained above the count", pb::header::kRetainedBits + 1, 1, true);
    corrupt("opcode", pb::Binary::instructionOffset(3), 0xEE, true);
    corrupt("unknown block", good.blockOffsets[0], 0x77, true);
    corrupt("block version", good.blockOffsets[1] + 4, 2, true);
    const auto built = [&list](const char* what, const pb::ProgramBuilder& builder) {
        list.push_back({what, builder.build().bytes});
    };
    built("backward jump", pb::programWith({pb::ins(pb::op::NOP), pb::jmp(0), pb::end()}));
    built("stack underflow", pb::programWith({pb::ins(pb::op::ADD), pb::end()}));
    built("no END", pb::programWith({pb::ins(pb::op::NOP)}));
    pb::ProgramBuilder component = tagProgram(66);
    component.blocks = {fx::motorEntry()};
    built("component", component);
    Bytes longer = good.bytes;
    longer.push_back(0);
    list.push_back({"one byte too long", longer});
    list.push_back({"too large", Bytes(plc::kMaxProgramSize + 1, 0)});
    list.push_back({"far too large", Bytes(100000, 0xFF)});
    return list;
}

// Loads from a guarded buffer and compares the result with the validation of lot A.
static void expectRefused(const Bad& bad, int line)
{
    static plc::Program reference;
    const uint8_t* data = guarded().assign(bad.bytes.data(), bad.bytes.size());
    const plc::LoadResult expected = reference.load(data, bad.bytes.size(), bench().blocks);
    const plc::LoadResult result = bench().plc().load(data, bad.bytes.size());
    char message[160];
    std::snprintf(message, sizeof(message), "%s: expected %s at %lu, got %s at %lu",
                  bad.what.c_str(), plc::toString(expected.error),
                  static_cast<unsigned long>(expected.position), plc::toString(result.error),
                  static_cast<unsigned long>(result.position));
    UNITY_TEST_ASSERT(!result.ok(), static_cast<UNITY_LINE_TYPE>(line), message);
    UNITY_TEST_ASSERT(result.error == expected.error && result.position == expected.position,
                      static_cast<UNITY_LINE_TYPE>(line), message);
}

static void expectBusy(const Bytes& bytes, int line);

// ---- accepted loads

static void test_load_before_the_first_cycle()
{
    expectLoaded(tagProgram(5), __LINE__);
    EXPECT_STATE(kStarting);
    bench().scan();
    expectRunningTag(5, __LINE__);
}

static void test_load_in_stop_replaces_the_program()
{
    bench().scan();
    for (int32_t tag = 1; tag <= 20; ++tag) {
        expectLoaded(tag % 2 == 0 ? ct::plant(tag) : tagProgram(tag), __LINE__);
        EXPECT_STATE(kStop);
        expectRunningTag(tag, __LINE__);
    }
}

static void test_the_second_load_before_the_first_cycle_wins()
{
    expectLoaded(tagProgram(5), __LINE__);
    expectLoaded(tagProgram(6), __LINE__);
    bench().scan();
    expectRunningTag(6, __LINE__);
}

static void test_load_does_not_touch_state_or_outputs()
{
    bench().scan();
    bench().io.clearLog();
    expectLoaded(tagProgram(5), __LINE__);
    EXPECT_STATE(kStop);
    EXPECT_NO_FAULT();
    for (const FakeIo::Write& write : bench().io.log) {
        TEST_ASSERT_TRUE(ct::sameImage(write.image, bench().config.safeOutputs));
    }
    bench().scan();
    EXPECT_SAFE_SCAN();
}

static void test_new_program_starts_from_its_initial_values()
{
    ct::bootRun(__LINE__);
    bench().scans(10);
    bench().plc().requestStop();
    bench().scan();
    pb::ProgramBuilder next = ct::plant(2);
    next.data[0] = 500;
    next.data[1] = -20;
    expectLoaded(next, __LINE__);
    ct::startRun(__LINE__);
    TEST_ASSERT_EQUAL_INT32(501, bench().data(0));
    TEST_ASSERT_EQUAL_INT32(-19, bench().data(1));
}

static void test_largest_program()
{
    const Bytes bytes = largestProgram(1).build().bytes;
    TEST_ASSERT_EQUAL_UINT32(plc::kMaxProgramSize, bytes.size());
    bench().scan();
    // Several times, to use every internal buffer.
    for (int32_t tag = 1; tag <= 4; ++tag) {
        expectLoaded(largestProgram(tag), __LINE__);
        expectRunningTag(tag, __LINE__);
        TEST_ASSERT_EQUAL_INT32(7, bench().data(0));
    }
}

// ---- refused loads

static void test_refused_loads_keep_the_program()
{
    bench().scan();
    expectLoaded(tagProgram(11), __LINE__);
    for (const Bad& bad : badBinaries()) {
        expectRefused(bad, __LINE__);
        EXPECT_STATE(kStop);
        EXPECT_NO_FAULT();
        expectRunningTag(11, __LINE__);
    }
}

// After two accepted programs, both internal buffers have been used.
static void test_refused_loads_keep_the_last_accepted_program()
{
    bench().scan();
    for (int32_t tag = 1; tag <= 5; ++tag) {
        expectLoaded(ct::plant(tag), __LINE__);
        for (const Bad& bad : badBinaries()) expectRefused(bad, __LINE__);
        expectRunningTag(tag, __LINE__);
    }
}

static void test_every_truncation_is_refused()
{
    bench().scan();
    expectLoaded(tagProgram(11), __LINE__);
    const Bytes full = ct::plant(66).build().bytes;
    for (size_t size = 0; size < full.size(); ++size) {
        const uint8_t* data = guarded().assign(full.data(), size);
        TEST_ASSERT_FALSE(bench().plc().load(data, size).ok());
    }
    expectRunningTag(11, __LINE__);
}

static void test_null_and_absurd_sizes()
{
    bench().scan();
    expectLoaded(tagProgram(11), __LINE__);
    TEST_ASSERT_FALSE(bench().plc().load(nullptr, 0).ok());
    TEST_ASSERT_FALSE(bench().plc().load(nullptr, 100).ok());
    TEST_ASSERT_FALSE(bench().plc().load(nullptr, SIZE_MAX).ok());
    const Bytes bytes = tagProgram(66).build().bytes;
    const uint8_t* data = guarded().assign(bytes.data(), bytes.size());
    for (size_t size : {static_cast<size_t>(0), plc::kMaxProgramSize + 1,
                        static_cast<size_t>(0x80000000u), SIZE_MAX - 1, SIZE_MAX}) {
        TEST_ASSERT_FALSE(bench().plc().load(data, size).ok());
    }
    const plc::LoadResult result = bench().plc().load(data, SIZE_MAX);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(plc::LoadError::kTooLarge),
                          static_cast<int>(result.error));
    expectRunningTag(11, __LINE__);
}

static void test_refused_load_without_a_program()
{
    for (const Bad& bad : badBinaries()) expectRefused(bad, __LINE__);
    bench().scan();
    for (const Bad& bad : badBinaries()) expectRefused(bad, __LINE__);
    bench().plc().requestRun();
    bench().scans(2);
    EXPECT_STATE(kStop);
    EXPECT_NO_FAULT();
}

static void test_refused_load_before_an_automatic_start()
{
    ct::reset(ct::autoStartConfig());
    expectLoaded(tagProgram(11), __LINE__);
    for (const Bad& bad : badBinaries()) expectRefused(bad, __LINE__);
    EXPECT_STATE(kStarting);
    bench().scans(2);
    EXPECT_STATE(kRun);
    EXPECT_PLANT_OUTPUTS(11);
}

// ---- hasProgram

static void test_has_program()
{
    TEST_ASSERT_FALSE(bench().plc().hasProgram());
    for (const Bad& bad : badBinaries()) expectRefused(bad, __LINE__);
    TEST_ASSERT_FALSE(bench().plc().load(nullptr, 0).ok());
    TEST_ASSERT_FALSE(bench().plc().hasProgram());
    bench().scan();
    TEST_ASSERT_FALSE(bench().plc().hasProgram());
    expectLoaded(tagProgram(1), __LINE__);
    TEST_ASSERT_TRUE(bench().plc().hasProgram());
    for (const Bad& bad : badBinaries()) {
        expectRefused(bad, __LINE__);
        TEST_ASSERT_TRUE(bench().plc().hasProgram());
    }
    TEST_ASSERT_FALSE(bench().plc().load(nullptr, 0).ok());
    TEST_ASSERT_TRUE(bench().plc().hasProgram());
    ct::startRun(__LINE__);
    expectBusy(tagProgram(2).build().bytes, __LINE__);
    TEST_ASSERT_TRUE(bench().plc().hasProgram());
    bench().io.failReads = 3;
    bench().scans(3);
    EXPECT_FAULT(kInputFailure);
    TEST_ASSERT_TRUE(bench().plc().hasProgram());
}

// ---- pending requests

static void test_accepted_load_drops_a_run_request()
{
    bench().scan();
    bench().plc().requestRun();
    expectLoaded(tagProgram(1), __LINE__);  // the first program
    bench().scans(3);
    EXPECT_STATE(kStop);
    bench().plc().requestRun();
    expectLoaded(tagProgram(2), __LINE__);  // a replacement
    bench().scans(3);
    EXPECT_STATE(kStop);
    EXPECT_SAFE_SCAN();
    expectRunningTag(2, __LINE__);  // a later request applies
}

static void test_run_requested_after_the_load()
{
    bench().scan();
    bench().plc().requestRun();
    expectLoaded(tagProgram(1), __LINE__);
    bench().plc().requestRun();
    bench().scan();
    EXPECT_STATE(kRun);
    EXPECT_PLANT_OUTPUTS(1);
}

// Only the run request is dropped: a pending stop still prevents the automatic start.
static void test_accepted_load_keeps_a_stop_request()
{
    for (bool run : {false, true}) {
        ct::reset(ct::autoStartConfig());
        bench().plc().requestStop();
        if (run) bench().plc().requestRun();
        expectLoaded(tagProgram(1), __LINE__);
        bench().scans(3);
        EXPECT_STATE(kStop);
    }
}

static void test_accepted_load_does_not_cancel_the_automatic_start()
{
    ct::reset(ct::autoStartConfig());
    bench().plc().requestRun();
    expectLoaded(tagProgram(1), __LINE__);
    bench().scans(2);
    EXPECT_STATE(kRun);
    EXPECT_PLANT_OUTPUTS(1);
}

static void test_refused_load_keeps_a_run_request()
{
    bench().scan();
    expectLoaded(tagProgram(11), __LINE__);
    for (const Bad& bad : badBinaries()) {
        bench().plc().requestRun();
        expectRefused(bad, __LINE__);
        bench().scan();
        EXPECT_STATE(kRun);
        EXPECT_PLANT_OUTPUTS(11);
        bench().plc().requestStop();
        bench().scan();
    }
    bench().plc().requestRun();
    TEST_ASSERT_FALSE(bench().plc().load(nullptr, 0).ok());
    bench().scan();
    EXPECT_STATE(kRun);
}

static void test_busy_load_keeps_the_requests()
{
    ct::bootRun(__LINE__);
    bench().plc().requestStop();
    expectBusy(tagProgram(2).build().bytes, __LINE__);
    bench().scan();
    EXPECT_STATE(kStop);
    ct::startRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    bench().plc().requestAcknowledge();
    expectBusy(tagProgram(2).build().bytes, __LINE__);
    bench().scan();
    EXPECT_STATE(kStop);
}

// ---- the memory after a load

// Writes into every area. `initial` and `text` set the initial values.
static pb::ProgramBuilder dirtyProgram(int32_t initial, const char* text)
{
    pb::ProgramBuilder builder = pb::programWith(
        {pb::push(1), pb::store(pb::kQ, 1), pb::push(1), pb::store(pb::kM, 3), pb::push(321),
         pb::store(pb::kQW, 2), pb::push(-5), pb::store(pb::kD, 1), pb::scopy(0, 1),
         pb::push(40), pb::setPin(fx::kProbeValue, 0), pb::call(0), pb::end()});
    builder.outputBits = 8;
    builder.memoryBits = 8;
    builder.outputWords = 4;
    builder.data = {initial, initial + 1};
    builder.strings = {{10, text}, {10, "copied"}};
    builder.blocks = {fx::probeEntry()};
    return builder;
}

// The memory holds the initial values of the program, and the inputs of the last read.
static void expectFreshMemory(const pb::ProgramBuilder& builder, int16_t input, int line)
{
    const plc::Memory& memory = bench().memory();
    const UNITY_LINE_TYPE at = static_cast<UNITY_LINE_TYPE>(line);
    UNITY_TEST_ASSERT(ct::sameImage(memory.output, plc::OutputImage{}), at, "outputs");
    for (size_t i = 0; i < plc::kMaxBits; ++i) {
        UNITY_TEST_ASSERT(memory.memoryBits[i] == 0, at, "memory bits");
    }
    for (size_t i = 0; i < plc::kMaxDataCells; ++i) {
        const int32_t expected = i < builder.data.size() ? builder.data[i] : 0;
        UNITY_TEST_ASSERT_EQUAL_INT32(expected, memory.data[i], at, "data");
    }
    for (size_t i = 0; i < plc::kMaxStrings; ++i) {
        const bool declared = i < builder.strings.size();
        const std::string text = declared ? builder.strings[i].text : std::string();
        const int capacity = declared ? builder.strings[i].capacity : 0;
        UNITY_TEST_ASSERT_EQUAL_INT(capacity, memory.strings[i].capacity, at, "capacity");
        UNITY_TEST_ASSERT(text == memory.strings[i].text, at, "string");
        UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(text.size()), memory.strings[i].length, at,
                                    "length");
    }
    for (size_t i = 0; i < plc::kMaxBlocks; ++i) {
        for (size_t pin = 0; pin < plc::kMaxPins; ++pin) {
            UNITY_TEST_ASSERT(memory.pins[i][pin] == 0, at, "pins");
        }
    }
    UNITY_TEST_ASSERT_EQUAL_INT16(input, memory.input.words[0], at, "inputs are kept");
    UNITY_TEST_ASSERT_EQUAL_UINT8(1, memory.input.bits[plc::kMaxBits - 1], at,
                                  "inputs are kept");
}

static void test_accepted_load_resets_the_memory()
{
    bench().scan();
    expectLoaded(dirtyProgram(100, "first"), __LINE__);
    bench().io.inputs.words[0] = 1234;
    bench().io.inputs.bits[plc::kMaxBits - 1] = 1;
    ct::startRun(__LINE__);
    bench().plc().requestStop();
    bench().scan();
    TEST_ASSERT_EQUAL_INT32(-5, bench().data(1));
    TEST_ASSERT_EQUAL_INT32(40, bench().memory().pins[0][fx::kProbeSum]);
    bench().io.inputs = plc::InputImage{};  // not read before the check
    const pb::ProgramBuilder next = dirtyProgram(200, "second");
    expectLoaded(next, __LINE__);
    expectFreshMemory(next, 1234, __LINE__);
    const pb::ProgramBuilder smaller = tagProgram(3);
    expectLoaded(smaller, __LINE__);
    expectFreshMemory(smaller, 1234, __LINE__);
}

static void test_load_before_the_first_cycle_sets_the_memory()
{
    expectLoaded(dirtyProgram(7, "boot"), __LINE__);
    TEST_ASSERT_EQUAL_INT32(7, bench().data(0));
    TEST_ASSERT_EQUAL_STRING("boot", bench().memory().strings[0].text);
}

static void test_refused_and_busy_loads_keep_the_memory()
{
    bench().scan();
    expectLoaded(dirtyProgram(100, "first"), __LINE__);
    ct::startRun(__LINE__);
    expectBusy(tagProgram(2).build().bytes, __LINE__);
    TEST_ASSERT_EQUAL_INT32(-5, bench().data(1));
    bench().plc().requestStop();
    bench().scan();
    for (const Bad& bad : badBinaries()) expectRefused(bad, __LINE__);
    TEST_ASSERT_FALSE(bench().plc().load(nullptr, 0).ok());
    TEST_ASSERT_EQUAL_INT32(100, bench().data(0));
    TEST_ASSERT_EQUAL_INT32(-5, bench().data(1));
    TEST_ASSERT_EQUAL_STRING("copied", bench().memory().strings[0].text);
    TEST_ASSERT_EQUAL_INT16(321, bench().memory().output.words[2]);
    TEST_ASSERT_EQUAL_UINT8(1, bench().memory().memoryBits[3]);
    TEST_ASSERT_EQUAL_INT32(40, bench().memory().pins[0][fx::kProbeSum]);
}

// ---- busy

static void expectBusy(const Bytes& bytes, int line)
{
    const plc::LoadResult result = bench().load(bytes);
    char message[96];
    std::snprintf(message, sizeof(message), "expected kBusy, got %s",
                  plc::toString(result.error));
    UNITY_TEST_ASSERT(result.error == plc::LoadError::kBusy,
                      static_cast<UNITY_LINE_TYPE>(line), message);
    UNITY_TEST_ASSERT(!result.ok(), static_cast<UNITY_LINE_TYPE>(line), message);
}

static void test_load_in_run_is_busy()
{
    ct::bootRun(__LINE__);
    bench().scans(3);
    expectBusy(tagProgram(66).build().bytes, __LINE__);
    expectBusy(largestProgram(66).build().bytes, __LINE__);
    for (const Bad& bad : badBinaries()) expectBusy(bad.bytes, __LINE__);
    TEST_ASSERT_TRUE(bench().plc().load(nullptr, 0).error == plc::LoadError::kBusy);
    EXPECT_STATE(kRun);
    EXPECT_NO_FAULT();
    bench().scan();
    EXPECT_PLANT_OUTPUTS(1);
    TEST_ASSERT_EQUAL_INT32(5, bench().data(0));  // not restarted
    bench().plc().requestStop();
    bench().scan();
    expectRunningTag(1, __LINE__);
}

static void test_load_in_fault_is_busy()
{
    ct::bootRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    expectBusy(tagProgram(66).build().bytes, __LINE__);
    expectBusy(Bytes(10, 0), __LINE__);
    EXPECT_FAULT(kDivisionByZero);
    bench().plc().requestAcknowledge();
    expectBusy(tagProgram(66).build().bytes, __LINE__);  // the cycle has not run yet
    bench().scan();
    expectRunningTag(1, __LINE__);
    expectLoaded(tagProgram(2), __LINE__);
    expectRunningTag(2, __LINE__);
}

static void test_load_is_busy_until_the_stop_is_done()
{
    ct::bootRun(__LINE__);
    bench().plc().requestStop();
    expectBusy(tagProgram(2).build().bytes, __LINE__);
    bench().scan();
    expectLoaded(tagProgram(2), __LINE__);
    expectRunningTag(2, __LINE__);
}

static void test_load_after_auto_start_is_busy()
{
    ct::reset(ct::autoStartConfig());
    expectLoaded(tagProgram(1), __LINE__);
    bench().scan();
    expectBusy(tagProgram(2).build().bytes, __LINE__);
    bench().scan();
    EXPECT_PLANT_OUTPUTS(1);
}

// ---- the caller's buffer

static void overwrite(Bytes& buffer, uint8_t value)
{
    std::memset(buffer.data(), value, buffer.size());
}

static void test_buffer_erased_after_load()
{
    bench().scan();
    int32_t tag = 0;
    for (uint8_t value : {0x00, 0xFF, 0xA5}) {
        for (int i = 0; i < 2; ++i) {
            Bytes buffer = ct::plant(++tag).build().bytes;
            TEST_ASSERT_TRUE(bench().plc().load(buffer.data(), buffer.size()).ok());
            overwrite(buffer, value);
            expectRunningTag(tag, __LINE__);
        }
    }
}

static void test_buffer_replaced_by_another_program_after_load()
{
    bench().scan();
    Bytes buffer = tagProgram(1).build().bytes;
    const Bytes other = tagProgram(2).build().bytes;
    TEST_ASSERT_EQUAL_UINT32(buffer.size(), other.size());
    TEST_ASSERT_TRUE(bench().plc().load(buffer.data(), buffer.size()).ok());
    std::memcpy(buffer.data(), other.data(), other.size());
    expectRunningTag(1, __LINE__);
}

static void test_buffer_erased_before_an_automatic_start()
{
    ct::reset(ct::autoStartConfig());
    Bytes buffer = ct::plant(3).build().bytes;
    TEST_ASSERT_TRUE(bench().plc().load(buffer.data(), buffer.size()).ok());
    overwrite(buffer, 0);
    bench().scans(2);
    EXPECT_STATE(kRun);
    EXPECT_PLANT_OUTPUTS(3);
}

static void test_buffer_rewritten_while_running()
{
    bench().scan();
    Bytes buffer = ct::plant(3).build().bytes;
    TEST_ASSERT_TRUE(bench().plc().load(buffer.data(), buffer.size()).ok());
    ct::startRun(__LINE__);
    for (int i = 0; i < 20; ++i) {
        overwrite(buffer, static_cast<uint8_t>(i * 37));
        bench().scan();
        EXPECT_STATE(kRun);
        EXPECT_PLANT_OUTPUTS(3);
    }
}

// The caller receives the next program in the same buffer and it is refused.
static void test_same_buffer_reused_for_a_refused_load()
{
    bench().scan();
    Bytes buffer = ct::plant(3).build().bytes;
    TEST_ASSERT_TRUE(bench().plc().load(buffer.data(), buffer.size()).ok());
    overwrite(buffer, 0x11);
    TEST_ASSERT_FALSE(bench().plc().load(buffer.data(), buffer.size()).ok());
    expectRunningTag(3, __LINE__);
}

static void test_same_buffer_reused_for_the_next_program()
{
    bench().scan();
    Bytes buffer;
    for (int32_t tag = 1; tag <= 6; ++tag) {
        const Bytes next = ct::plant(tag).build().bytes;
        buffer.resize(next.size());
        std::memcpy(buffer.data(), next.data(), next.size());
        TEST_ASSERT_TRUE(bench().plc().load(buffer.data(), buffer.size()).ok());
        overwrite(buffer, 0xEE);
        expectRunningTag(tag, __LINE__);
    }
}

// The binary may start at any address.
static void test_unaligned_buffer()
{
    bench().scan();
    const Bytes bytes = ct::plant(9).build().bytes;
    std::vector<uint8_t> shifted(bytes.size() + 8);
    for (size_t shift = 0; shift < 8; ++shift) {
        std::memcpy(shifted.data() + shift, bytes.data(), bytes.size());
        TEST_ASSERT_TRUE(bench().plc().load(shifted.data() + shift, bytes.size()).ok());
        std::memset(shifted.data(), 0, shifted.size());
        expectRunningTag(9, __LINE__);
    }
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_load_before_the_first_cycle);
    RUN_TEST(test_load_in_stop_replaces_the_program);
    RUN_TEST(test_the_second_load_before_the_first_cycle_wins);
    RUN_TEST(test_load_does_not_touch_state_or_outputs);
    RUN_TEST(test_new_program_starts_from_its_initial_values);
    RUN_TEST(test_largest_program);
    RUN_TEST(test_refused_loads_keep_the_program);
    RUN_TEST(test_refused_loads_keep_the_last_accepted_program);
    RUN_TEST(test_every_truncation_is_refused);
    RUN_TEST(test_null_and_absurd_sizes);
    RUN_TEST(test_refused_load_without_a_program);
    RUN_TEST(test_refused_load_before_an_automatic_start);
    RUN_TEST(test_has_program);
    RUN_TEST(test_accepted_load_drops_a_run_request);
    RUN_TEST(test_run_requested_after_the_load);
    RUN_TEST(test_accepted_load_keeps_a_stop_request);
    RUN_TEST(test_accepted_load_does_not_cancel_the_automatic_start);
    RUN_TEST(test_refused_load_keeps_a_run_request);
    RUN_TEST(test_busy_load_keeps_the_requests);
    RUN_TEST(test_accepted_load_resets_the_memory);
    RUN_TEST(test_load_before_the_first_cycle_sets_the_memory);
    RUN_TEST(test_refused_and_busy_loads_keep_the_memory);
    RUN_TEST(test_load_in_run_is_busy);
    RUN_TEST(test_load_in_fault_is_busy);
    RUN_TEST(test_load_is_busy_until_the_stop_is_done);
    RUN_TEST(test_load_after_auto_start_is_busy);
    RUN_TEST(test_buffer_erased_after_load);
    RUN_TEST(test_buffer_replaced_by_another_program_after_load);
    RUN_TEST(test_buffer_erased_before_an_automatic_start);
    RUN_TEST(test_buffer_rewritten_while_running);
    RUN_TEST(test_same_buffer_reused_for_a_refused_load);
    RUN_TEST(test_same_buffer_reused_for_the_next_program);
    RUN_TEST(test_unaligned_buffer);
    return UNITY_END();
}
