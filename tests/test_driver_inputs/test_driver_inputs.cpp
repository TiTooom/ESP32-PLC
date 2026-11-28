// Digital inputs: pull, activeLow and filter.
#include <unity.h>

#include <plc/digital_inputs.h>

#include <cstring>

#include "../common/fake_hardware.h"

using plc::BoardInput;
using plc::BoardPull;
using plc::DigitalInputs;

namespace {

const BoardInput kPoints[] = {
    {"plain", 4, false, BoardPull::kNone, 0},
    {"low", 5, true, BoardPull::kUp, 0},
    {"slow", 6, false, BoardPull::kDown, 10},
    {"slowLow", 7, true, BoardPull::kUp, 10},
};
constexpr size_t kCount = 4;

FakePins* pins;
DigitalInputs* inputs;
uint8_t bits[plc::kMaxBits];

bool readAt(uint32_t nowMs)
{
    return inputs->read(bits, nowMs);
}

// Pins at rest: every input false.
void rest()
{
    pins->levels[4] = false;
    pins->levels[5] = true;
    pins->levels[6] = false;
    pins->levels[7] = true;
}

void start(uint32_t nowMs = 0)
{
    TEST_ASSERT_TRUE(inputs->begin(kPoints, kCount, *pins));
    TEST_ASSERT_TRUE(readAt(nowMs));
}

}  // namespace

void setUp()
{
    pins = new FakePins;
    inputs = new DigitalInputs;
    std::memset(bits, 0, sizeof(bits));
    rest();
}

void tearDown()
{
    delete inputs;
    delete pins;
}

static void test_begin_configures_each_pin_with_its_pull()
{
    TEST_ASSERT_TRUE(inputs->begin(kPoints, kCount, *pins));
    TEST_ASSERT_EQUAL_size_t(4, pins->inputs.size());
    TEST_ASSERT_TRUE(pins->inputs[4] == BoardPull::kNone);
    TEST_ASSERT_TRUE(pins->inputs[5] == BoardPull::kUp);
    TEST_ASSERT_TRUE(pins->inputs[6] == BoardPull::kDown);
}

static void test_active_low_inverts()
{
    start();
    for (size_t i = 0; i < kCount; ++i) TEST_ASSERT_EQUAL_UINT8(0, bits[i]);
    pins->levels[4] = true;
    pins->levels[5] = false;
    TEST_ASSERT_TRUE(readAt(1));
    TEST_ASSERT_EQUAL_UINT8(1, bits[0]);
    TEST_ASSERT_EQUAL_UINT8(1, bits[1]);
    TEST_ASSERT_EQUAL_UINT8(0, bits[2]);
    TEST_ASSERT_FALSE(pins->misused);
}

static void test_only_the_board_inputs_are_written()
{
    std::memset(bits, 7, sizeof(bits));
    start();
    TEST_ASSERT_EQUAL_UINT8(0, bits[3]);
    TEST_ASSERT_EQUAL_UINT8(7, bits[4]);
    TEST_ASSERT_EQUAL_UINT8(7, bits[plc::kMaxBits - 1]);
}

static void test_first_read_takes_the_level_without_filter()
{
    pins->levels[6] = true;
    pins->levels[7] = false;
    start(5);
    TEST_ASSERT_EQUAL_UINT8(1, bits[2]);
    TEST_ASSERT_EQUAL_UINT8(1, bits[3]);
}

static void test_filter_accepts_a_level_once_it_has_held()
{
    start(100);
    pins->levels[6] = true;
    TEST_ASSERT_TRUE(readAt(101));  // first seen
    TEST_ASSERT_EQUAL_UINT8(0, bits[2]);
    TEST_ASSERT_TRUE(readAt(110));  // held 9 ms
    TEST_ASSERT_EQUAL_UINT8(0, bits[2]);
    TEST_ASSERT_TRUE(readAt(111));  // held 10 ms
    TEST_ASSERT_EQUAL_UINT8(1, bits[2]);
}

static void test_filter_works_in_both_directions()
{
    pins->levels[6] = true;
    start(0);
    pins->levels[6] = false;
    TEST_ASSERT_TRUE(readAt(10));
    TEST_ASSERT_TRUE(readAt(19));
    TEST_ASSERT_EQUAL_UINT8(1, bits[2]);
    TEST_ASSERT_TRUE(readAt(20));
    TEST_ASSERT_EQUAL_UINT8(0, bits[2]);
}

static void test_bounce_restarts_the_filter()
{
    start(0);
    pins->levels[6] = true;
    TEST_ASSERT_TRUE(readAt(10));
    pins->levels[6] = false;
    TEST_ASSERT_TRUE(readAt(15));
    pins->levels[6] = true;
    TEST_ASSERT_TRUE(readAt(18));
    TEST_ASSERT_TRUE(readAt(27));
    TEST_ASSERT_EQUAL_UINT8(0, bits[2]);
    TEST_ASSERT_TRUE(readAt(28));
    TEST_ASSERT_EQUAL_UINT8(1, bits[2]);
}

static void test_one_sample_is_never_enough_with_a_filter()
{
    start(0);
    pins->levels[6] = true;
    // A long time without reading does not count as time held.
    TEST_ASSERT_TRUE(readAt(5000));
    TEST_ASSERT_EQUAL_UINT8(0, bits[2]);
    TEST_ASSERT_TRUE(readAt(5010));
    TEST_ASSERT_EQUAL_UINT8(1, bits[2]);
}

static void test_filter_across_the_clock_wrap()
{
    start(0xFFFFFFF0u);
    pins->levels[6] = true;
    TEST_ASSERT_TRUE(readAt(0xFFFFFFFAu));
    TEST_ASSERT_TRUE(readAt(3));  // 9 ms later
    TEST_ASSERT_EQUAL_UINT8(0, bits[2]);
    TEST_ASSERT_TRUE(readAt(4));
    TEST_ASSERT_EQUAL_UINT8(1, bits[2]);
}

static void test_each_input_has_its_own_filter()
{
    start(0);
    pins->levels[6] = true;
    TEST_ASSERT_TRUE(readAt(10));
    pins->levels[7] = false;
    TEST_ASSERT_TRUE(readAt(15));
    TEST_ASSERT_TRUE(readAt(20));
    TEST_ASSERT_EQUAL_UINT8(1, bits[2]);
    TEST_ASSERT_EQUAL_UINT8(0, bits[3]);
    TEST_ASSERT_TRUE(readAt(25));
    TEST_ASSERT_EQUAL_UINT8(1, bits[3]);
}

static void test_read_before_begin_fails()
{
    TEST_ASSERT_FALSE(readAt(0));
    TEST_ASSERT_EQUAL_UINT32(0, pins->reads);
}

static void test_pin_that_cannot_be_set_up_makes_reads_fail()
{
    pins->failConfigure.insert(5);
    TEST_ASSERT_FALSE(inputs->begin(kPoints, kCount, *pins));
    TEST_ASSERT_EQUAL_size_t(3, pins->inputs.size());  // the others are still set up
    TEST_ASSERT_FALSE(readAt(0));
}

static void test_bad_description_is_refused()
{
    TEST_ASSERT_FALSE(inputs->begin(nullptr, 1, *pins));
    TEST_ASSERT_FALSE(readAt(0));
    static BoardInput many[plc::kMaxBits + 1] = {};
    TEST_ASSERT_FALSE(inputs->begin(many, plc::kMaxBits + 1, *pins));
    TEST_ASSERT_EQUAL_size_t(0, pins->inputs.size());
    TEST_ASSERT_FALSE(readAt(0));
}

static void test_board_without_inputs()
{
    TEST_ASSERT_TRUE(inputs->begin(nullptr, 0, *pins));
    TEST_ASSERT_TRUE(readAt(0));
    TEST_ASSERT_EQUAL_UINT32(0, pins->reads);
}

static void test_begin_again_forgets_the_filtered_levels()
{
    pins->levels[6] = true;
    start(0);
    pins->levels[6] = false;
    start(1);
    TEST_ASSERT_EQUAL_UINT8(0, bits[2]);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_begin_configures_each_pin_with_its_pull);
    RUN_TEST(test_active_low_inverts);
    RUN_TEST(test_only_the_board_inputs_are_written);
    RUN_TEST(test_first_read_takes_the_level_without_filter);
    RUN_TEST(test_filter_accepts_a_level_once_it_has_held);
    RUN_TEST(test_filter_works_in_both_directions);
    RUN_TEST(test_bounce_restarts_the_filter);
    RUN_TEST(test_one_sample_is_never_enough_with_a_filter);
    RUN_TEST(test_filter_across_the_clock_wrap);
    RUN_TEST(test_each_input_has_its_own_filter);
    RUN_TEST(test_read_before_begin_fails);
    RUN_TEST(test_pin_that_cannot_be_set_up_makes_reads_fail);
    RUN_TEST(test_bad_description_is_refused);
    RUN_TEST(test_board_without_inputs);
    RUN_TEST(test_begin_again_forgets_the_filtered_levels);
    return UNITY_END();
}
