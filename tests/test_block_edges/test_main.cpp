// R_TRIG, F_TRIG, SR and RS (IEC 61131-3), run by a program.
#include <unity.h>

#include <cstdint>
#include <cstdio>

#include "../common/block_fixture.h"

void setUp() {}
void tearDown() { bt::slot().reset(); }

// One scan per character: clk and expected Q.
static void edges(uint32_t key, const char* clk, const char* q)
{
    bt::Harness& h = bt::start({key}, __LINE__);
    for (size_t i = 0; clk[i] != '\0'; ++i) {
        h.set(0, clk[i] - '0');
        h.scan(static_cast<uint32_t>(i), __LINE__);
        char message[120];
        std::snprintf(message, sizeof(message), "%s CLK=%s at scan %u", bt::specOf(key).name,
                      clk, static_cast<unsigned>(i));
        TEST_ASSERT_EQUAL_INT32_MESSAGE(q[i] - '0', h.get(1), message);
    }
}

static void test_r_trig_chronogram()
{
    edges(bt::kRTrig, "00111001010001", "00100001010001");
}

static void test_r_trig_fires_when_true_on_the_first_scan()
{
    edges(bt::kRTrig, "11101", "10001");
}

static void test_r_trig_never_fires_on_a_constant_false()
{
    edges(bt::kRTrig, "000000", "000000");
}

static void test_f_trig_chronogram()
{
    edges(bt::kFTrig, "01110011010100", "00001000101010");
}

static void test_f_trig_does_not_fire_on_the_first_scan()
{
    edges(bt::kFTrig, "000000", "000000");
}

static void test_f_trig_true_on_the_first_scan()
{
    edges(bt::kFTrig, "1000", "0100");
}

// Any non-zero value read from the program is TRUE: a change between two of them is
// not an edge.
static void test_edges_see_booleans()
{
    bt::Harness& h = bt::start({bt::kRTrig, bt::kFTrig}, __LINE__);
    const int32_t levels[] = {5, -1, INT32_MIN, 0x100, 1};
    for (size_t i = 0; i < 5; ++i) {
        h.set(0, levels[i], 0);
        h.set(0, levels[i], 1);
        h.scan(0, __LINE__);
        TEST_ASSERT_EQUAL_INT32(i == 0 ? 1 : 0, h.get(1, 0));
        TEST_ASSERT_EQUAL_INT32(0, h.get(1, 1));
    }
}

// Every previous Q1 with every pair of inputs.
static void latchTable(uint32_t key, bool setDominant)
{
    for (int previous = 0; previous <= 1; ++previous) {
        for (int set = 0; set <= 1; ++set) {
            for (int reset = 0; reset <= 1; ++reset) {
                bt::Harness& h = bt::start({key}, __LINE__);
                if (previous != 0) {
                    h.set(0, 1);
                    h.scan(0, __LINE__);
                }
                h.set(0, set);
                h.set(1, reset);
                h.scan(0, __LINE__);
                const int expected = setDominant ? (set != 0 || (reset == 0 && previous != 0))
                                                 : (reset == 0 && (set != 0 || previous != 0));
                char message[80];
                std::snprintf(message, sizeof(message), "%s previous=%d set=%d reset=%d",
                              bt::specOf(key).name, previous, set, reset);
                TEST_ASSERT_EQUAL_INT32_MESSAGE(expected, h.get(2), message);
                // Stable while the inputs do not change.
                h.scan(0, __LINE__);
                TEST_ASSERT_EQUAL_INT32_MESSAGE(expected, h.get(2), message);
            }
        }
    }
}

static void test_sr_truth_table() { latchTable(bt::kSr, true); }
static void test_rs_truth_table() { latchTable(bt::kRs, false); }

static void sequence(uint32_t key, const char* set, const char* reset, const char* q)
{
    bt::Harness& h = bt::start({key}, __LINE__);
    for (size_t i = 0; set[i] != '\0'; ++i) {
        h.set(0, set[i] - '0');
        h.set(1, reset[i] - '0');
        h.scan(static_cast<uint32_t>(i), __LINE__);
        char message[80];
        std::snprintf(message, sizeof(message), "%s at scan %u", bt::specOf(key).name,
                      static_cast<unsigned>(i));
        TEST_ASSERT_EQUAL_INT32_MESSAGE(q[i] - '0', h.get(2), message);
    }
}

static void test_sr_sequence()
{
    sequence(bt::kSr, "01000111010", "00010011100", "01100111011");
}

static void test_rs_sequence()
{
    sequence(bt::kRs, "01000111010", "00010011100", "01100100011");
}

static void test_reset_clears_edges_and_latches()
{
    bt::Harness& h = bt::start({bt::kRTrig, bt::kSr}, __LINE__);
    h.set(0, 1, 0);
    h.set(0, 1, 1);
    h.scan(0, __LINE__);
    h.scan(0, __LINE__);
    h.memory.reset(h.program);
    h.set(0, 1, 0);
    h.set(0, 0, 1);
    h.scan(0, __LINE__);
    TEST_ASSERT_EQUAL_INT32(1, h.get(1, 0));
    TEST_ASSERT_EQUAL_INT32(0, h.get(2, 1));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_r_trig_chronogram);
    RUN_TEST(test_r_trig_fires_when_true_on_the_first_scan);
    RUN_TEST(test_r_trig_never_fires_on_a_constant_false);
    RUN_TEST(test_f_trig_chronogram);
    RUN_TEST(test_f_trig_does_not_fire_on_the_first_scan);
    RUN_TEST(test_f_trig_true_on_the_first_scan);
    RUN_TEST(test_edges_see_booleans);
    RUN_TEST(test_sr_truth_table);
    RUN_TEST(test_rs_truth_table);
    RUN_TEST(test_sr_sequence);
    RUN_TEST(test_rs_sequence);
    RUN_TEST(test_reset_clears_edges_and_latches);
    return UNITY_END();
}
