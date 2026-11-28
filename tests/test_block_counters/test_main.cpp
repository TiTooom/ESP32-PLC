// CTU and CTD (IEC 61131-3), run by a program.
// COUNTER(CU or CD, R or LD, PV, Q, CV).
#include <plc/config.h>
#include <unity.h>

#include <cstdint>
#include <cstring>

#include "../common/block_fixture.h"

void setUp() {}
void tearDown() { bt::slot().reset(); }

static void ctu() { bt::start({bt::kCtu}, __LINE__); }
static void ctd() { bt::start({bt::kCtd}, __LINE__); }

// ---- CTU

static void test_ctu_chronogram()
{
    ctu();
    COUNTER(0, 0, 3, 0, 0);
    COUNTER(1, 0, 3, 0, 1);
    COUNTER(1, 0, 3, 0, 1);  // held: no new edge
    COUNTER(0, 0, 3, 0, 1);
    COUNTER(1, 0, 3, 0, 2);
    COUNTER(0, 0, 3, 0, 2);
    COUNTER(1, 0, 3, 1, 3);
    COUNTER(0, 0, 3, 1, 3);
    COUNTER(1, 0, 3, 1, 4);  // goes on above PV
    COUNTER(0, 1, 3, 0, 0);
    COUNTER(0, 0, 3, 0, 0);
    COUNTER(1, 0, 3, 0, 1);
}

static void test_ctu_counts_an_input_true_on_the_first_scan()
{
    ctu();
    COUNTER(1, 0, 5, 0, 1);
    COUNTER(1, 0, 5, 0, 1);
}

static void test_ctu_reset_has_priority()
{
    ctu();
    COUNTER(1, 1, 5, 0, 0);  // edge and reset together
    COUNTER(0, 1, 5, 0, 0);
    COUNTER(1, 1, 5, 0, 0);
    COUNTER(1, 0, 5, 0, 0);  // the edge happened during the reset: it is consumed
    COUNTER(0, 0, 5, 0, 0);
    COUNTER(1, 0, 5, 0, 1);
    COUNTER(1, 1, 5, 0, 0);
    COUNTER(1, 1, 5, 0, 0);
}

static void test_ctu_q_is_cv_at_least_pv()
{
    for (int32_t pv : {0, -1, static_cast<int>(INT32_MIN)}) {
        ctu();
        COUNTER(0, 0, pv, 1, 0);
        COUNTER(0, 1, pv, 1, 0);  // also while R is true
        COUNTER(1, 0, pv, 1, 1);
    }
    ctu();
    COUNTER(0, 0, INT32_MAX, 0, 0);
    COUNTER(1, 0, INT32_MAX, 0, 1);
    COUNTER(0, 0, 1, 1, 1);  // PV is read at every call
    COUNTER(0, 0, 2, 0, 1);
    COUNTER(0, 0, -7, 1, 1);
    COUNTER(0, 1, 1, 0, 0);
}

// Sets CV to `value` in a counter that has counted `reached`: the value is replaced in
// the state and in the CV pin, wherever the block keeps it.
static void forceCount(int32_t reached, int32_t value)
{
    bt::Harness& h = bt::harness();
    uint8_t* state = static_cast<uint8_t*>(h.memory.blockState(0));
    for (size_t at = 0; at + sizeof(reached) <= plc::kBlockStateSize; ++at) {
        if (std::memcmp(state + at, &reached, sizeof(reached)) == 0) {
            std::memcpy(state + at, &value, sizeof(value));
            at += sizeof(reached) - 1;
        }
    }
    if (h.memory.pins[0][4] == reached) h.memory.pins[0][4] = value;
}

static void test_ctu_saturates_at_the_dint_maximum()
{
    constexpr int32_t kReached = 0x155;
    ctu();
    for (int32_t i = 1; i <= kReached; ++i) {
        COUNTER(1, 0, INT32_MAX, 0, i);
        COUNTER(0, 0, INT32_MAX, 0, i);
    }
    forceCount(kReached, INT32_MAX - 2);
    // A failure on this line may mean that CV is stored in a way the test cannot set.
    COUNTER(1, 0, INT32_MAX, 0, INT32_MAX - 1);
    COUNTER(0, 0, INT32_MAX, 0, INT32_MAX - 1);
    COUNTER(1, 0, INT32_MAX, 1, INT32_MAX);
    for (int i = 0; i < 4; ++i) {
        COUNTER(0, 0, INT32_MAX, 1, INT32_MAX);
        COUNTER(1, 0, INT32_MAX, 1, INT32_MAX);
    }
    COUNTER(0, 0, 0, 1, INT32_MAX);
    COUNTER(0, 1, INT32_MAX, 0, 0);
}

static void test_ctu_counts_many_edges()
{
    ctu();
    for (int32_t i = 1; i <= 70000; ++i) {
        COUNTER(1, 0, 65536, i >= 65536 ? 1 : 0, i);
        COUNTER(0, 0, 65536, i >= 65536 ? 1 : 0, i);
    }
}

// ---- CTD

static void test_ctd_chronogram()
{
    ctd();
    COUNTER(0, 0, 3, 1, 0);  // not loaded: CV = 0
    COUNTER(0, 1, 3, 0, 3);
    COUNTER(0, 0, 3, 0, 3);
    COUNTER(1, 0, 3, 0, 2);
    COUNTER(1, 0, 3, 0, 2);  // held: no new edge
    COUNTER(0, 0, 3, 0, 2);
    COUNTER(1, 0, 3, 0, 1);
    COUNTER(0, 0, 3, 0, 1);
    COUNTER(1, 0, 3, 1, 0);
    COUNTER(0, 0, 3, 1, 0);
    COUNTER(1, 0, 3, 1, -1);  // goes on below zero
    COUNTER(0, 1, 3, 0, 3);
}

static void test_ctd_counts_an_input_true_on_the_first_scan()
{
    ctd();
    COUNTER(1, 0, 5, 1, -1);
    COUNTER(1, 0, 5, 1, -1);
}

static void test_ctd_load_has_priority()
{
    ctd();
    COUNTER(1, 1, 5, 0, 5);  // edge and load together
    COUNTER(0, 1, 5, 0, 5);
    COUNTER(1, 1, 5, 0, 5);
    COUNTER(1, 0, 5, 0, 5);  // the edge happened during the load: it is consumed
    COUNTER(0, 0, 5, 0, 5);
    COUNTER(1, 0, 5, 0, 4);
}

static void test_ctd_load_follows_pv()
{
    ctd();
    COUNTER(0, 1, 5, 0, 5);
    COUNTER(0, 1, 9, 0, 9);
    COUNTER(0, 0, 100, 0, 9);  // PV alone changes nothing
    COUNTER(0, 1, 0, 1, 0);
    COUNTER(0, 1, -4, 1, -4);
    COUNTER(0, 1, INT32_MAX, 0, INT32_MAX);
    COUNTER(1, 0, INT32_MAX, 0, INT32_MAX - 1);
    COUNTER(0, 0, INT32_MAX, 0, INT32_MAX - 1);
    COUNTER(1, 0, INT32_MAX, 0, INT32_MAX - 2);
}

static void test_ctd_saturates_at_the_dint_minimum()
{
    ctd();
    COUNTER(0, 1, INT32_MIN + 2, 1, INT32_MIN + 2);
    COUNTER(1, 0, 5, 1, INT32_MIN + 1);
    COUNTER(0, 0, 5, 1, INT32_MIN + 1);
    COUNTER(1, 0, 5, 1, INT32_MIN);
    for (int i = 0; i < 4; ++i) {
        COUNTER(0, 0, 5, 1, INT32_MIN);
        COUNTER(1, 0, 5, 1, INT32_MIN);
    }
    COUNTER(0, 1, INT32_MIN, 1, INT32_MIN);
    COUNTER(1, 0, 5, 1, INT32_MIN);
}

// ---- instances and reset

static void test_counters_run_side_by_side()
{
    bt::Harness& h = bt::start({bt::kCtu, bt::kCtd, bt::kCtu}, __LINE__);
    h.set(2, 10, 0);
    h.set(2, 10, 1);
    h.set(2, 2, 2);
    h.set(1, 1, 1);
    h.scan(0, __LINE__);
    h.set(1, 0, 1);
    for (int i = 0; i < 3; ++i) {
        for (int32_t level : {1, 0}) {
            h.set(0, level, 0);
            h.set(0, level, 1);
            h.scan(0, __LINE__);
        }
    }
    TEST_ASSERT_EQUAL_INT32(3, h.get(4, 0));
    TEST_ASSERT_EQUAL_INT32(7, h.get(4, 1));
    TEST_ASSERT_EQUAL_INT32(0, h.get(4, 2));
}

static void test_reset_clears_the_counter()
{
    bt::Harness& h = bt::start({bt::kCtu}, __LINE__);
    COUNTER(1, 0, 1, 1, 1);
    h.memory.reset(h.program);
    COUNTER(0, 0, 1, 0, 0);
    h.memory.reset(h.program);
    COUNTER(1, 0, 1, 1, 1);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_ctu_chronogram);
    RUN_TEST(test_ctu_counts_an_input_true_on_the_first_scan);
    RUN_TEST(test_ctu_reset_has_priority);
    RUN_TEST(test_ctu_q_is_cv_at_least_pv);
    RUN_TEST(test_ctu_saturates_at_the_dint_maximum);
    RUN_TEST(test_ctu_counts_many_edges);
    RUN_TEST(test_ctd_chronogram);
    RUN_TEST(test_ctd_counts_an_input_true_on_the_first_scan);
    RUN_TEST(test_ctd_load_has_priority);
    RUN_TEST(test_ctd_load_follows_pv);
    RUN_TEST(test_ctd_saturates_at_the_dint_minimum);
    RUN_TEST(test_counters_run_side_by_side);
    RUN_TEST(test_reset_clears_the_counter);
    return UNITY_END();
}
