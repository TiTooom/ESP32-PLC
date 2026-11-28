// Controller: what one cycle does with the inputs, the outputs, the watchdog and time.
#include <plc/config.h>
#include <plc/controller.h>
#include <unity.h>

#include <cstring>
#include <string>

#include "../common/controller_fixture.h"

using ct::bench;
namespace op = pb::op;

void setUp() { ct::reset(); }
void tearDown() { ct::slot().reset(); }

static bool sameInputs(const plc::InputImage& a, const plc::InputImage& b)
{
    return std::memcmp(a.bits, b.bits, sizeof(a.bits)) == 0 &&
           std::memcmp(a.words, b.words, sizeof(a.words)) == 0;
}

// Distinct values in the whole input image, with the plant fault inputs off.
static plc::InputImage pattern(int seed)
{
    plc::InputImage image = {};
    for (size_t i = 0; i < plc::kMaxBits; ++i) {
        image.bits[i] = static_cast<uint8_t>((i * 7 + static_cast<size_t>(seed)) % 3 == 0);
    }
    image.bits[1] = image.bits[2] = 0;
    for (size_t i = 0; i < plc::kMaxWords; ++i) {
        image.words[i] = static_cast<int16_t>(seed * 1000 + static_cast<int>(i));
    }
    image.words[1] = 0;  // duration of the plant SLOW block
    return image;
}

// Brings the controller to each state in turn and runs `check` after one more cycle.
static void inEveryState(void (*check)(const char* state))
{
    ct::reset();
    ct::loadPlant(1, __LINE__);
    check("STARTING");
    check("STOP");
    ct::startRun(__LINE__);
    check("RUN");
    ct::provokeDivisionFault(__LINE__);
    check("FAULT");
}

// ---- once per cycle

static void test_one_read_and_one_write_per_cycle()
{
    inEveryState([](const char* state) {
        const uint32_t reads = bench().io.reads;
        for (int i = 1; i <= 5; ++i) {
            bench().scan();
            TEST_ASSERT_EQUAL_UINT32_MESSAGE(reads + static_cast<uint32_t>(i), bench().io.reads,
                                             state);
            if (std::strcmp(state, "STARTING") == 0 && i == 1) {
                TEST_ASSERT_TRUE_MESSAGE(!bench().io.log.empty(), state);
            } else {
                TEST_ASSERT_EQUAL_INT_MESSAGE(1, static_cast<int>(bench().io.log.size()), state);
            }
        }
    });
}

static void test_watchdog_fed_every_cycle()
{
    inEveryState([](const char* state) {
        for (int i = 0; i < 5; ++i) {
            const uint32_t feeds = bench().watchdog.feeds;
            bench().scan();
            TEST_ASSERT_TRUE_MESSAGE(bench().watchdog.feeds > feeds, state);
        }
    });
}

static void test_watchdog_fed_with_failing_io()
{
    bench().io.failReads = FakeIo::kForever;
    bench().io.failWrites = FakeIo::kForever;
    for (int i = 0; i < 20; ++i) {
        const uint32_t feeds = bench().watchdog.feeds;
        bench().scan();
        TEST_ASSERT_TRUE(bench().watchdog.feeds > feeds);
    }
}

static void test_order_watchdog_read_write()
{
    static std::string events;
    ct::bootRun(__LINE__);
    bench().watchdog.onFeed = [] { events += 'F'; };
    bench().io.onRead = [] { events += 'R'; };
    bench().io.onWrite = [] { events += 'W'; };
    for (int i = 0; i < 3; ++i) {
        events.clear();
        bench().scan();
        TEST_ASSERT_EQUAL_STRING("FRW", events.c_str());
    }
}

static void test_nothing_outside_a_cycle()
{
    ct::bootRun(__LINE__);
    const uint32_t reads = bench().io.reads;
    const uint32_t writes = bench().io.writes;
    const uint32_t feeds = bench().watchdog.feeds;
    bench().plc().requestRun();
    bench().plc().requestStop();
    bench().plc().requestAcknowledge();
    (void)bench().state();
    (void)bench().plc().fault();
    (void)bench().stats();
    (void)bench().memory();
    TEST_ASSERT_EQUAL_UINT32(reads, bench().io.reads);
    TEST_ASSERT_EQUAL_UINT32(writes, bench().io.writes);
    TEST_ASSERT_EQUAL_UINT32(feeds, bench().watchdog.feeds);
}

// ---- outputs

static void test_stop_writes_the_safe_image()
{
    ct::loadPlant(1, __LINE__);
    bench().io.inputs.bits[0] = 1;
    bench().io.inputs.words[0] = 99;
    for (int i = 0; i < 10; ++i) {
        bench().scan();
        EXPECT_SAFE_SCAN();
    }
}

static void test_run_writes_the_program_image()
{
    ct::bootPlant(__LINE__);
    bench().io.inputs.bits[0] = 1;
    bench().io.inputs.words[0] = -4321;
    ct::startRun(__LINE__);
    for (int scan = 1; scan <= 5; ++scan) {
        plc::OutputImage expected = {};
        expected.bits[0] = 1;
        expected.bits[1] = 1;
        expected.words[0] = -4321;
        expected.words[1] = static_cast<int16_t>(scan);
        expected.words[2] = 1;
        EXPECT_PLANT_OUTPUTS(1);
        TEST_ASSERT_TRUE_MESSAGE(ct::sameImage(expected, bench().io.outputs),
                                 "no safe value may stay in the program image");
        bench().scan();
    }
}

static void test_fault_keeps_writing_the_safe_image()
{
    ct::bootRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    EXPECT_SAFE_SCAN();
    for (int i = 0; i < 20; ++i) {
        bench().io.inputs = pattern(i);
        bench().scan();
        EXPECT_SAFE_SCAN();
    }
}

// An output written once stays set until the program changes it or restarts.
static void test_output_image_lasts_from_cycle_to_cycle()
{
    pb::ProgramBuilder builder = pb::programWith(
        {pb::load(pb::kI, 0), pb::jz(4), pb::push(1), pb::store(pb::kQ, 2), pb::end()});
    builder.inputBits = 1;
    builder.outputBits = 3;
    TEST_ASSERT_TRUE(bench().load(builder).ok());
    bench().scan();
    ct::startRun(__LINE__);
    TEST_ASSERT_EQUAL_UINT8(0, bench().io.outputs.bits[2]);
    bench().io.inputs.bits[0] = 1;
    bench().scan();
    bench().io.inputs.bits[0] = 0;
    bench().scans(3);
    TEST_ASSERT_EQUAL_UINT8(1, bench().io.outputs.bits[2]);
    bench().plc().requestStop();
    bench().scan();
    EXPECT_SAFE_SCAN();
    ct::startRun(__LINE__);
    TEST_ASSERT_EQUAL_UINT8(0, bench().io.outputs.bits[2]);
}

// ---- inputs

static void test_inputs_are_read_in_every_state()
{
    inEveryState([](const char* state) {
        static int seed = 0;
        bench().io.inputs = pattern(++seed);
        bench().scan();
        TEST_ASSERT_TRUE_MESSAGE(sameInputs(bench().io.inputs, bench().memory().input), state);
    });
}

static void test_inputs_seen_on_the_first_run_cycle()
{
    ct::bootPlant(__LINE__);
    bench().io.inputs.bits[0] = 1;
    bench().io.inputs.bits[3] = 1;
    bench().io.inputs.words[0] = 1234;
    ct::startRun(__LINE__);
    TEST_ASSERT_EQUAL_UINT8(1, bench().io.outputs.bits[0]);
    TEST_ASSERT_EQUAL_INT16(1234, bench().io.outputs.words[0]);
    TEST_ASSERT_EQUAL_INT32(1, bench().data(2));  // rising edge seen at once
    TEST_ASSERT_TRUE(sameInputs(bench().io.inputs, bench().memory().input));
}

static void test_inputs_seen_on_the_first_cycle_of_an_automatic_start()
{
    ct::reset(ct::autoStartConfig());
    ct::loadPlant(1, __LINE__);
    bench().io.inputs.bits[0] = 1;
    bench().io.inputs.words[0] = 1234;
    bench().scans(2);
    TEST_ASSERT_EQUAL_UINT8(1, bench().io.outputs.bits[0]);
    TEST_ASSERT_EQUAL_INT16(1234, bench().io.outputs.words[0]);
}

static void test_input_changes_are_seen_at_the_next_cycle()
{
    ct::bootRun(__LINE__);
    for (int i = 0; i < 20; ++i) {
        bench().io.inputs.bits[0] = static_cast<uint8_t>(i & 1);
        bench().io.inputs.words[0] = static_cast<int16_t>(i * 11);
        bench().scan();
        TEST_ASSERT_EQUAL_UINT8(i & 1, bench().io.outputs.bits[0]);
        TEST_ASSERT_EQUAL_INT16(i * 11, bench().io.outputs.words[0]);
    }
}

static void test_failed_read_keeps_the_last_inputs()
{
    ct::bootRun(__LINE__);
    const plc::InputImage last = pattern(1);
    bench().io.inputs = last;
    bench().scan();
    bench().io.inputs = pattern(2);
    bench().io.failReads = 2;
    for (int i = 0; i < 2; ++i) {
        bench().scan();
        EXPECT_STATE(kRun);
        TEST_ASSERT_TRUE(sameInputs(last, bench().memory().input));
        TEST_ASSERT_EQUAL_UINT8(last.bits[0], bench().io.outputs.bits[0]);
        TEST_ASSERT_EQUAL_INT16(last.words[0], bench().io.outputs.words[0]);
    }
    bench().scan();
    TEST_ASSERT_TRUE(sameInputs(pattern(2), bench().memory().input));
}

static void test_failed_read_on_the_first_run_cycle()
{
    ct::bootPlant(__LINE__);
    bench().io.inputs.bits[0] = 1;
    bench().io.inputs.words[0] = 1234;
    bench().scan();
    bench().io.inputs = plc::InputImage{};
    bench().io.failReads = 1;
    ct::startRun(__LINE__);
    TEST_ASSERT_EQUAL_UINT8(1, bench().io.outputs.bits[0]);
    TEST_ASSERT_EQUAL_INT16(1234, bench().io.outputs.words[0]);
}

static void test_inputs_are_zero_until_a_read_succeeds()
{
    ct::reset(ct::autoStartConfig());
    ct::loadPlant(1, __LINE__);
    bench().io.failReads = 2;
    for (int i = 0; i < 2; ++i) {
        bench().scan();
        TEST_ASSERT_TRUE(sameInputs(plc::InputImage{}, bench().memory().input));
    }
    EXPECT_STATE(kRun);
    TEST_ASSERT_EQUAL_UINT8(0, bench().io.outputs.bits[0]);
    TEST_ASSERT_EQUAL_INT16(0, bench().io.outputs.words[0]);
}

// ---- time

static void test_blocks_see_the_time_of_the_cycle_start()
{
    ct::bootRun(__LINE__);
    bench().io.readUs = 3000;
    bench().io.inputs.words[1] = 4000;  // execution time between the two probes
    bench().clock.setMs(5000000);
    for (int i = 0; i < 5; ++i) {
        bench().clock.advanceMs(20);
        const uint32_t start = bench().clock.nowMs();
        bench().scan();
        EXPECT_STATE(kRun);
        TEST_ASSERT_EQUAL_UINT32(start, static_cast<uint32_t>(bench().data(3)));
        TEST_ASSERT_EQUAL_UINT32(start, static_cast<uint32_t>(bench().data(4)));
    }
}

// Q2 = TON(I0, 50 ms).Q, QW0 = ET.
static pb::ProgramBuilder tonProgram()
{
    pb::ProgramBuilder builder = pb::programWith(
        {pb::load(pb::kI, 0), pb::setPin(0, 0), pb::push(50), pb::setPin(1, 0), pb::call(0),
         pb::getPin(2, 0), pb::store(pb::kQ, 2), pb::getPin(3, 0), pb::store(pb::kQW, 0),
         pb::end()});
    builder.inputBits = 1;
    builder.outputBits = 3;
    builder.outputWords = 1;
    builder.blocks = {{1, 1, ""}};
    return builder;
}

static void test_timer_in_a_running_controller()
{
    // Starting points around the wrap of both counters.
    const uint64_t starts[] = {0, 0x100000000ull * 1000 - 25000, 0x100000000ull - 25000};
    for (uint64_t start : starts) {
        ct::reset();
        bench().clock.setUs(start);
        TEST_ASSERT_TRUE(bench().load(tonProgram()).ok());
        bench().scan();
        bench().io.inputs.bits[0] = 1;
        ct::startRun(__LINE__);
        for (int i = 1; i <= 8; ++i) {
            bench().clock.advanceMs(10);
            bench().scan();
            TEST_ASSERT_EQUAL_UINT8(i >= 5 ? 1 : 0, bench().io.outputs.bits[2]);
            TEST_ASSERT_EQUAL_INT16(i >= 5 ? 50 : i * 10, bench().io.outputs.words[0]);
        }
    }
}

static void test_timer_restarts_with_a_new_run()
{
    TEST_ASSERT_TRUE(bench().load(tonProgram()).ok());
    bench().scan();
    bench().io.inputs.bits[0] = 1;
    ct::startRun(__LINE__);
    bench().clock.advanceMs(100);
    bench().scan();
    TEST_ASSERT_EQUAL_UINT8(1, bench().io.outputs.bits[2]);
    bench().plc().requestStop();
    bench().scan();
    bench().clock.advanceMs(100);
    ct::startRun(__LINE__);
    TEST_ASSERT_EQUAL_UINT8(0, bench().io.outputs.bits[2]);
    TEST_ASSERT_EQUAL_INT16(0, bench().io.outputs.words[0]);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_one_read_and_one_write_per_cycle);
    RUN_TEST(test_watchdog_fed_every_cycle);
    RUN_TEST(test_watchdog_fed_with_failing_io);
    RUN_TEST(test_order_watchdog_read_write);
    RUN_TEST(test_nothing_outside_a_cycle);
    RUN_TEST(test_stop_writes_the_safe_image);
    RUN_TEST(test_run_writes_the_program_image);
    RUN_TEST(test_fault_keeps_writing_the_safe_image);
    RUN_TEST(test_output_image_lasts_from_cycle_to_cycle);
    RUN_TEST(test_inputs_are_read_in_every_state);
    RUN_TEST(test_inputs_seen_on_the_first_run_cycle);
    RUN_TEST(test_inputs_seen_on_the_first_cycle_of_an_automatic_start);
    RUN_TEST(test_input_changes_are_seen_at_the_next_cycle);
    RUN_TEST(test_failed_read_keeps_the_last_inputs);
    RUN_TEST(test_failed_read_on_the_first_run_cycle);
    RUN_TEST(test_inputs_are_zero_until_a_read_succeeds);
    RUN_TEST(test_blocks_see_the_time_of_the_cycle_start);
    RUN_TEST(test_timer_in_a_running_controller);
    RUN_TEST(test_timer_restarts_with_a_new_run);
    return UNITY_END();
}
