// TON, TOF and TP (IEC 61131-3), run by a program. TIMER(now, IN, PT, Q, ET).
#include <unity.h>

#include <cstdint>

#include "../common/block_fixture.h"

void setUp() {}
void tearDown() { bt::slot().reset(); }

static void ton() { bt::start({bt::kTon}, __LINE__); }
static void tof() { bt::start({bt::kTof}, __LINE__); }
static void tp() { bt::start({bt::kTp}, __LINE__); }

constexpr int32_t kLong = INT32_MAX;  // the longest TIME
constexpr uint32_t kQuarter = 0x40000000u;

// ---- TON

static void test_ton_idle()
{
    ton();
    for (uint32_t now : {0u, 10u, 5000u, 0x90000000u, 5u}) TIMER(now, 0, 100, 0, 0);
}

static void test_ton_chronogram()
{
    ton();
    TIMER(1000, 0, 100, 0, 0);
    TIMER(1010, 1, 100, 0, 0);
    TIMER(1050, 1, 100, 0, 40);
    TIMER(1109, 1, 100, 0, 99);
    TIMER(1110, 1, 100, 1, 100);
    TIMER(1500, 1, 100, 1, 100);
    TIMER(1501, 0, 100, 0, 0);
    TIMER(1600, 1, 100, 0, 0);
    TIMER(1650, 1, 100, 0, 50);
    TIMER(1660, 0, 100, 0, 0);  // interrupted: starts again from zero
    TIMER(1670, 1, 100, 0, 0);
    TIMER(1769, 1, 100, 0, 99);
    TIMER(1771, 1, 100, 1, 100);
}

static void test_ton_true_on_the_first_scan_at_time_zero()
{
    ton();
    TIMER(0, 1, 100, 0, 0);
    TIMER(0, 1, 100, 0, 0);
    TIMER(99, 1, 100, 0, 99);
    TIMER(100, 1, 100, 1, 100);
}

static void test_ton_true_on_a_late_first_scan()
{
    ton();
    TIMER(123456789, 1, 100, 0, 0);
    TIMER(123456889, 1, 100, 1, 100);
}

static void test_ton_shortest_delay()
{
    ton();
    TIMER(10, 1, 1, 0, 0);
    TIMER(10, 1, 1, 0, 0);
    TIMER(11, 1, 1, 1, 1);
}

static void test_ton_zero_or_negative_pt()
{
    for (int32_t pt : {0, -1, -100, static_cast<int>(INT32_MIN)}) {
        ton();
        TIMER(0, 0, pt, 0, 0);
        TIMER(10, 1, pt, 1, 0);
        TIMER(20, 1, pt, 1, 0);
        TIMER(0x90000000u, 1, pt, 1, 0);
        TIMER(0x90000001u, 0, pt, 0, 0);
        TIMER(0x90000002u, 1, pt, 1, 0);
    }
}

static void test_ton_across_the_millisecond_wrap()
{
    ton();
    TIMER(0xFFFFFF00u, 1, 1000, 0, 0);
    TIMER(0xFFFFFFFFu, 1, 1000, 0, 255);
    TIMER(0u, 1, 1000, 0, 256);
    TIMER(0x2E7u, 1, 1000, 0, 999);
    TIMER(0x2E8u, 1, 1000, 1, 1000);
}

static void test_ton_starting_at_the_wrap_value()
{
    ton();
    TIMER(0xFFFFFFFFu, 0, 50, 0, 0);
    TIMER(0u, 1, 50, 0, 0);
    TIMER(49u, 1, 50, 0, 49);
    TIMER(50u, 1, 50, 1, 50);
}

static void test_ton_longest_pt()
{
    const uint32_t t0 = 0xF0000000u;
    ton();
    TIMER(t0, 1, kLong, 0, 0);
    TIMER(t0 + kQuarter, 1, kLong, 0, static_cast<int32_t>(kQuarter));
    TIMER(t0 + 0x7FFFFFFEu, 1, kLong, 0, kLong - 1);
    TIMER(t0 + 0x7FFFFFFFu, 1, kLong, 1, kLong);
    TIMER(t0 + 0x80000000u, 1, kLong, 1, kLong);
}

// A gap longer than 2^31 ms is still an elapsed time, not a negative one.
static void test_ton_expires_after_a_huge_gap()
{
    for (uint32_t gap : {100u, 0x7FFFFFFFu, 0x80000000u, 0x80000001u, 0xFFFFFF00u}) {
        ton();
        TIMER(500, 1, 100, 0, 0);
        TIMER(500 + gap, 1, 100, 1, 100);
    }
}

// Once elapsed, the timer stays done even when the counter comes back around.
static void test_ton_stays_done_for_more_than_a_counter_period()
{
    const uint32_t t0 = 77;
    ton();
    TIMER(t0, 1, 1000, 0, 0);
    TIMER(t0 + 1000, 1, 1000, 1, 1000);
    uint32_t now = t0 + 1000;
    for (int i = 0; i < 12; ++i) {
        now += kQuarter;
        TIMER(now, 1, 1000, 1, 1000);
    }
    TIMER(t0 - 1, 1, 1000, 1, 1000);
    TIMER(t0, 1, 1000, 1, 1000);
    TIMER(t0 + 5, 1, 1000, 1, 1000);
    TIMER(t0 + 999, 1, 1000, 1, 1000);
}

static void test_ton_pt_lowered_while_timing()
{
    ton();
    TIMER(0, 1, 1000, 0, 0);
    TIMER(500, 1, 1000, 0, 500);
    TIMER(510, 1, 200, 1, 200);
    TIMER(520, 1, -5, 1, 0);
    TIMER(530, 0, -5, 0, 0);
}

static void test_ton_new_pt_for_the_next_start()
{
    ton();
    TIMER(0, 1, 100, 0, 0);
    TIMER(100, 1, 100, 1, 100);
    TIMER(110, 0, 20, 0, 0);
    TIMER(120, 1, 20, 0, 0);
    TIMER(140, 1, 20, 1, 20);
}

// ---- TOF

static void test_tof_never_started_stays_off()
{
    tof();
    for (uint32_t now : {0u, 10u, 100u, 101u, 5000u, 0x90000000u, 5u}) {
        TIMER(now, 0, 100, 0, 0);
    }
}

static void test_tof_chronogram()
{
    tof();
    TIMER(900, 0, 100, 0, 0);
    TIMER(1000, 1, 100, 1, 0);
    TIMER(1200, 0, 100, 1, 0);
    TIMER(1250, 0, 100, 1, 50);
    TIMER(1299, 0, 100, 1, 99);
    TIMER(1300, 0, 100, 0, 100);
    TIMER(1500, 0, 100, 0, 100);
    TIMER(1600, 1, 100, 1, 0);
    TIMER(1700, 0, 100, 1, 0);
    TIMER(1750, 0, 100, 1, 50);
    TIMER(1760, 1, 100, 1, 0);  // IN back before the end: the delay is cancelled
    TIMER(1900, 0, 100, 1, 0);
    TIMER(1999, 0, 100, 1, 99);
    TIMER(2001, 0, 100, 0, 100);
}

static void test_tof_delay_starts_at_the_falling_edge()
{
    tof();
    TIMER(0, 1, 100, 1, 0);
    TIMER(10000, 1, 100, 1, 0);
    TIMER(20000, 0, 100, 1, 0);  // long after the last scan with IN true
    TIMER(20099, 0, 100, 1, 99);
    TIMER(20100, 0, 100, 0, 100);
}

static void test_tof_falling_edge_at_time_zero()
{
    tof();
    TIMER(0xFFFFFFFFu, 1, 50, 1, 0);
    TIMER(0u, 0, 50, 1, 0);
    TIMER(49u, 0, 50, 1, 49);
    TIMER(50u, 0, 50, 0, 50);
}

static void test_tof_zero_or_negative_pt()
{
    for (int32_t pt : {0, -1, static_cast<int>(INT32_MIN)}) {
        tof();
        TIMER(0, 0, pt, 0, 0);
        TIMER(10, 1, pt, 1, 0);
        TIMER(20, 0, pt, 0, 0);
        TIMER(30, 0, pt, 0, 0);
        TIMER(40, 1, pt, 1, 0);
        TIMER(40, 0, pt, 0, 0);
    }
}

static void test_tof_across_the_millisecond_wrap()
{
    tof();
    TIMER(0xFFFFFE00u, 1, 1000, 1, 0);
    TIMER(0xFFFFFF00u, 0, 1000, 1, 0);
    TIMER(0xFFFFFFFFu, 0, 1000, 1, 255);
    TIMER(0u, 0, 1000, 1, 256);
    TIMER(0x2E7u, 0, 1000, 1, 999);
    TIMER(0x2E8u, 0, 1000, 0, 1000);
}

static void test_tof_longest_pt()
{
    const uint32_t t0 = 0xF0000000u;
    tof();
    TIMER(t0 - 1, 1, kLong, 1, 0);
    TIMER(t0, 0, kLong, 1, 0);
    TIMER(t0 + 0x7FFFFFFEu, 0, kLong, 1, kLong - 1);
    TIMER(t0 + 0x7FFFFFFFu, 0, kLong, 0, kLong);
    TIMER(t0 + 0x80000000u, 0, kLong, 0, kLong);
}

static void test_tof_expires_after_a_huge_gap()
{
    for (uint32_t gap : {100u, 0x80000000u, 0xFFFFFF00u}) {
        tof();
        TIMER(400, 1, 100, 1, 0);
        TIMER(500, 0, 100, 1, 0);
        TIMER(500 + gap, 0, 100, 0, 100);
    }
}

static void test_tof_stays_off_for_more_than_a_counter_period()
{
    const uint32_t t0 = 77;
    tof();
    TIMER(t0 - 1, 1, 1000, 1, 0);
    TIMER(t0, 0, 1000, 1, 0);
    TIMER(t0 + 1000, 0, 1000, 0, 1000);
    uint32_t now = t0 + 1000;
    for (int i = 0; i < 12; ++i) {
        now += kQuarter;
        TIMER(now, 0, 1000, 0, 1000);
    }
    TIMER(t0, 0, 1000, 0, 1000);
    TIMER(t0 + 5, 0, 1000, 0, 1000);
}

static void test_tof_pt_lowered_while_timing()
{
    tof();
    TIMER(0, 1, 1000, 1, 0);
    TIMER(10, 0, 1000, 1, 0);
    TIMER(510, 0, 1000, 1, 500);
    TIMER(520, 0, 200, 0, 200);
}

// ---- TP

static void test_tp_idle()
{
    tp();
    for (uint32_t now : {0u, 10u, 5000u, 0x90000000u, 5u}) TIMER(now, 0, 100, 0, 0);
}

static void test_tp_input_longer_than_the_pulse()
{
    tp();
    TIMER(900, 0, 100, 0, 0);
    TIMER(1000, 1, 100, 1, 0);
    TIMER(1050, 1, 100, 1, 50);
    TIMER(1099, 1, 100, 1, 99);
    TIMER(1100, 1, 100, 0, 100);
    TIMER(1200, 1, 100, 0, 100);
    TIMER(1300, 0, 100, 0, 0);
    TIMER(1400, 1, 100, 1, 0);
    TIMER(1500, 1, 100, 0, 100);
}

// ET may be 0 or PT on the very scan that ends a pulse whose input is already false.
static void expectPulseEnd(uint32_t now, int32_t pt)
{
    bt::harness().set(0, 0);
    bt::harness().set(1, pt);
    bt::harness().scan(now, __LINE__);
    TEST_ASSERT_EQUAL_INT32_MESSAGE(0, bt::harness().get(2), "Q at the end of the pulse");
    const int32_t et = bt::harness().get(3);
    TEST_ASSERT_TRUE_MESSAGE(et == 0 || et == pt, "ET at the end of the pulse");
}

static void test_tp_input_shorter_than_the_pulse()
{
    tp();
    TIMER(1000, 1, 100, 1, 0);
    TIMER(1010, 0, 100, 1, 10);
    TIMER(1099, 0, 100, 1, 99);
    expectPulseEnd(1100, 100);
    TIMER(1101, 0, 100, 0, 0);
    TIMER(2000, 0, 100, 0, 0);
    TIMER(2001, 1, 100, 1, 0);
}

static void test_tp_edges_during_a_pulse_are_ignored()
{
    tp();
    TIMER(1000, 1, 100, 1, 0);
    TIMER(1020, 0, 100, 1, 20);
    TIMER(1040, 1, 100, 1, 40);
    TIMER(1060, 0, 100, 1, 60);
    TIMER(1080, 1, 100, 1, 80);
    TIMER(1100, 1, 100, 0, 100);  // the pulse was not extended
    TIMER(1150, 1, 100, 0, 100);  // and the edge at 1080 starts nothing
    TIMER(1160, 0, 100, 0, 0);
    TIMER(1170, 1, 100, 1, 0);
    TIMER(1269, 1, 100, 1, 99);
    TIMER(1270, 1, 100, 0, 100);
}

static void test_tp_true_on_the_first_scan_at_time_zero()
{
    tp();
    TIMER(0, 1, 100, 1, 0);
    TIMER(0, 1, 100, 1, 0);
    TIMER(99, 1, 100, 1, 99);
    TIMER(100, 1, 100, 0, 100);
}

// A pulse of no length: Q stays false.
static void test_tp_zero_or_negative_pt()
{
    for (int32_t pt : {0, -1, static_cast<int>(INT32_MIN)}) {
        tp();
        for (uint32_t i = 0; i < 4; ++i) {
            TIMER(i * 100, 1, pt, 0, 0);
            TIMER(i * 100 + 10, 1, pt, 0, 0);
            TIMER(i * 100 + 20, 0, pt, 0, 0);
        }
    }
}

static void test_tp_across_the_millisecond_wrap()
{
    tp();
    TIMER(0xFFFFFF00u, 1, 1000, 1, 0);
    TIMER(0xFFFFFFFFu, 0, 1000, 1, 255);
    TIMER(0u, 1, 1000, 1, 256);
    TIMER(0x2E7u, 1, 1000, 1, 999);
    TIMER(0x2E8u, 1, 1000, 0, 1000);
}

static void test_tp_longest_pt()
{
    const uint32_t t0 = 0xF0000000u;
    tp();
    TIMER(t0, 1, kLong, 1, 0);
    TIMER(t0 + 0x7FFFFFFEu, 1, kLong, 1, kLong - 1);
    TIMER(t0 + 0x7FFFFFFFu, 1, kLong, 0, kLong);
    TIMER(t0 + 0x80000000u, 1, kLong, 0, kLong);
}

static void test_tp_ends_after_a_huge_gap()
{
    for (uint32_t gap : {100u, 0x80000000u, 0xFFFFFF00u}) {
        tp();
        TIMER(500, 1, 100, 1, 0);
        TIMER(500 + gap, 1, 100, 0, 100);
    }
}

static void test_tp_no_new_pulse_while_the_input_stays_true()
{
    const uint32_t t0 = 77;
    tp();
    TIMER(t0, 1, 1000, 1, 0);
    TIMER(t0 + 1000, 1, 1000, 0, 1000);
    uint32_t now = t0 + 1000;
    for (int i = 0; i < 12; ++i) {
        now += kQuarter;
        TIMER(now, 1, 1000, 0, 1000);
    }
    TIMER(t0, 1, 1000, 0, 1000);
    TIMER(t0 + 5, 1, 1000, 0, 1000);
}

static void test_tp_pt_lowered_during_a_pulse()
{
    tp();
    TIMER(0, 1, 1000, 1, 0);
    TIMER(500, 1, 1000, 1, 500);
    TIMER(510, 1, 200, 0, 200);
}

// ---- several instances

static void test_timers_run_side_by_side()
{
    bt::Harness& h = bt::start({bt::kTon, bt::kTon, bt::kTof, bt::kTp}, __LINE__);
    for (size_t i = 0; i < 4; ++i) {
        h.set(0, 1, i);
        h.set(1, i == 1 ? 300 : 100, i);
    }
    h.scan(1000, __LINE__);
    h.scan(1150, __LINE__);
    TEST_ASSERT_EQUAL_INT32(1, h.get(2, 0));
    TEST_ASSERT_EQUAL_INT32(100, h.get(3, 0));
    TEST_ASSERT_EQUAL_INT32(0, h.get(2, 1));
    TEST_ASSERT_EQUAL_INT32(150, h.get(3, 1));
    TEST_ASSERT_EQUAL_INT32(1, h.get(2, 2));
    TEST_ASSERT_EQUAL_INT32(0, h.get(3, 2));
    TEST_ASSERT_EQUAL_INT32(0, h.get(2, 3));
    TEST_ASSERT_EQUAL_INT32(100, h.get(3, 3));
}

// After a memory reset a timer starts from nothing.
static void test_reset_restarts_the_timers()
{
    bt::Harness& h = bt::start({bt::kTon}, __LINE__);
    TIMER(0, 1, 100, 0, 0);
    TIMER(100, 1, 100, 1, 100);
    h.memory.reset(h.program);
    TIMER(150, 1, 100, 0, 0);
    TIMER(250, 1, 100, 1, 100);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_ton_idle);
    RUN_TEST(test_ton_chronogram);
    RUN_TEST(test_ton_true_on_the_first_scan_at_time_zero);
    RUN_TEST(test_ton_true_on_a_late_first_scan);
    RUN_TEST(test_ton_shortest_delay);
    RUN_TEST(test_ton_zero_or_negative_pt);
    RUN_TEST(test_ton_across_the_millisecond_wrap);
    RUN_TEST(test_ton_starting_at_the_wrap_value);
    RUN_TEST(test_ton_longest_pt);
    RUN_TEST(test_ton_expires_after_a_huge_gap);
    RUN_TEST(test_ton_stays_done_for_more_than_a_counter_period);
    RUN_TEST(test_ton_pt_lowered_while_timing);
    RUN_TEST(test_ton_new_pt_for_the_next_start);
    RUN_TEST(test_tof_never_started_stays_off);
    RUN_TEST(test_tof_chronogram);
    RUN_TEST(test_tof_delay_starts_at_the_falling_edge);
    RUN_TEST(test_tof_falling_edge_at_time_zero);
    RUN_TEST(test_tof_zero_or_negative_pt);
    RUN_TEST(test_tof_across_the_millisecond_wrap);
    RUN_TEST(test_tof_longest_pt);
    RUN_TEST(test_tof_expires_after_a_huge_gap);
    RUN_TEST(test_tof_stays_off_for_more_than_a_counter_period);
    RUN_TEST(test_tof_pt_lowered_while_timing);
    RUN_TEST(test_tp_idle);
    RUN_TEST(test_tp_input_longer_than_the_pulse);
    RUN_TEST(test_tp_input_shorter_than_the_pulse);
    RUN_TEST(test_tp_edges_during_a_pulse_are_ignored);
    RUN_TEST(test_tp_true_on_the_first_scan_at_time_zero);
    RUN_TEST(test_tp_zero_or_negative_pt);
    RUN_TEST(test_tp_across_the_millisecond_wrap);
    RUN_TEST(test_tp_longest_pt);
    RUN_TEST(test_tp_ends_after_a_huge_gap);
    RUN_TEST(test_tp_no_new_pulse_while_the_input_stays_true);
    RUN_TEST(test_tp_pt_lowered_during_a_pulse);
    RUN_TEST(test_timers_run_side_by_side);
    RUN_TEST(test_reset_restarts_the_timers);
    return UNITY_END();
}
