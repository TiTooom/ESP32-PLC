// TCA9554 expander: safe start, refresh, failures and recovery.
#include <unity.h>

#include <plc/tca9554.h>

#include <string>

#include "../common/fake_hardware.h"

using plc::Tca9554;

namespace {

constexpr uint8_t kAddress = 0x20;

FakeI2c* bus;
Tca9554* expander;

FakeI2c::Chip& chip()
{
    return bus->chips[kAddress];
}

// Channels 0 to 5 are outputs; channel 1 rests high.
void start(uint32_t nowMs = 0)
{
    expander->configure(*bus, kAddress, 0x3F, 0x02);
    TEST_ASSERT_TRUE(expander->begin(nowMs));
    bus->own.clear();
}

std::string line(size_t i)
{
    TEST_ASSERT_TRUE(i < bus->own.size());
    return bus->own[i];
}

}  // namespace

void setUp()
{
    bus = new FakeI2c;
    bus->chips[kAddress] = {};
    expander = new Tca9554;
}

void tearDown()
{
    delete expander;
    delete bus;
}

static void test_rest_levels_are_written_before_the_outputs_are_enabled()
{
    expander->configure(*bus, kAddress, 0x3F, 0x02);
    TEST_ASSERT_TRUE(expander->begin(0));
    TEST_ASSERT_EQUAL_STRING("w 32 1 2", line(0).c_str());    // output register: rest
    TEST_ASSERT_EQUAL_STRING("w 32 3 192", line(1).c_str());  // direction: then outputs
    TEST_ASSERT_EQUAL_STRING("r 32 1", line(2).c_str());      // read back
    TEST_ASSERT_EQUAL_STRING("r 32 3", line(3).c_str());
    TEST_ASSERT_EQUAL_size_t(4, bus->own.size());
    for (int channel = 0; channel < 6; ++channel) {
        TEST_ASSERT_EQUAL_INT(channel == 1 ? 1 : 0, chip().driven(channel));
    }
    TEST_ASSERT_EQUAL_INT(-1, chip().driven(6));
    TEST_ASSERT_EQUAL_INT(-1, chip().driven(7));
}

static void test_levels_of_unused_channels_stay_low_in_the_register()
{
    expander->configure(*bus, kAddress, 0x0F, 0xFF);
    TEST_ASSERT_TRUE(expander->begin(0));
    TEST_ASSERT_EQUAL_HEX8(0x0F, chip().reg[1]);
    TEST_ASSERT_TRUE(expander->write(0xF3, 1));
    TEST_ASSERT_EQUAL_HEX8(0x03, chip().reg[1]);
}

static void test_unchanged_levels_cost_no_transaction()
{
    start();
    for (uint32_t now = 10; now < 1000; now += 10) TEST_ASSERT_TRUE(expander->write(0x02, now));
    TEST_ASSERT_EQUAL_size_t(0, bus->own.size());
}

static void test_change_writes_and_checks_the_output_register()
{
    start();
    TEST_ASSERT_TRUE(expander->write(0x05, 10));
    TEST_ASSERT_EQUAL_size_t(2, bus->own.size());
    TEST_ASSERT_EQUAL_STRING("w 32 1 5", line(0).c_str());
    TEST_ASSERT_EQUAL_STRING("r 32 1", line(1).c_str());
    TEST_ASSERT_EQUAL_INT(1, chip().driven(0));
    TEST_ASSERT_EQUAL_INT(0, chip().driven(1));
}

static void test_everything_is_written_again_every_second()
{
    start(100);
    TEST_ASSERT_TRUE(expander->write(0x02, 1099));
    TEST_ASSERT_EQUAL_size_t(0, bus->own.size());
    TEST_ASSERT_TRUE(expander->write(0x02, 1100));
    TEST_ASSERT_EQUAL_STRING("r 32 3", line(0).c_str());
    TEST_ASSERT_EQUAL_STRING("w 32 1 2", line(1).c_str());
    TEST_ASSERT_EQUAL_STRING("r 32 1", line(2).c_str());
    TEST_ASSERT_EQUAL_STRING("w 32 3 192", line(3).c_str());
    TEST_ASSERT_EQUAL_size_t(4, bus->own.size());
    TEST_ASSERT_TRUE(expander->write(0x02, 2099));
    TEST_ASSERT_EQUAL_size_t(4, bus->own.size());
    TEST_ASSERT_TRUE(expander->write(0x02, 2100));
    TEST_ASSERT_EQUAL_size_t(8, bus->own.size());
}

static void test_frequent_changes_do_not_postpone_the_refresh()
{
    start(0);
    uint8_t levels = 0;
    for (uint32_t now = 10; now <= 1000; now += 10) {
        levels ^= 1;
        TEST_ASSERT_TRUE(expander->write(levels, now));
    }
    TEST_ASSERT_EQUAL_STRING("w 32 3 192", bus->own.back().c_str());
}

static void test_restarted_chip_is_found_and_set_up_again()
{
    start(0);
    TEST_ASSERT_TRUE(expander->write(0x01, 10));
    chip().powerCycle();
    TEST_ASSERT_EQUAL_INT(-1, chip().driven(0));
    // Set up again, and reported once: the outputs were off for a while.
    TEST_ASSERT_FALSE(expander->write(0x01, 1010));
    TEST_ASSERT_EQUAL_INT(1, chip().driven(0));
    TEST_ASSERT_EQUAL_UINT32(0, expander->failures());
    TEST_ASSERT_TRUE(expander->write(0x01, 1020));
    TEST_ASSERT_EQUAL_UINT32(1, expander->restarts());
    TEST_ASSERT_TRUE(expander->write(0x01, 2010));
    TEST_ASSERT_EQUAL_UINT32(1, expander->restarts());
}

static void test_change_after_a_restart_activates_nothing_by_itself()
{
    start(0);
    chip().powerCycle();
    TEST_ASSERT_TRUE(expander->write(0x01, 10));
    for (int channel = 0; channel < 8; ++channel) {
        TEST_ASSERT_EQUAL_INT(-1, chip().driven(channel));
    }
}

static void test_failed_write_is_reported_and_tried_again_at_once()
{
    start();
    bus->failTransactions = 1;
    TEST_ASSERT_FALSE(expander->write(0x01, 10));
    TEST_ASSERT_EQUAL_UINT32(1, expander->failures());
    bus->own.clear();
    TEST_ASSERT_TRUE(expander->write(0x01, 20));
    TEST_ASSERT_EQUAL_INT(1, chip().driven(0));
    // The whole setting is written again after a failure.
    TEST_ASSERT_EQUAL_STRING("w 32 3 192", bus->own.back().c_str());
}

static void test_failure_is_tried_again_even_if_the_levels_return()
{
    start();
    bus->failTransactions = 1;
    TEST_ASSERT_FALSE(expander->write(0x01, 10));
    bus->own.clear();
    TEST_ASSERT_TRUE(expander->write(0x02, 20));
    TEST_ASSERT_TRUE(bus->own.size() > 0);
}

static void test_three_failures_pause_the_chip()
{
    start();
    chip().present = false;
    for (uint32_t now = 10; now <= 30; now += 10) {
        TEST_ASSERT_FALSE(expander->write(0x01, now));
    }
    bus->own.clear();
    for (uint32_t now = 40; now < 1030; now += 10) {
        TEST_ASSERT_FALSE(expander->write(0x01, now));
    }
    TEST_ASSERT_EQUAL_size_t(0, bus->own.size());
    TEST_ASSERT_FALSE(expander->write(0x01, 1030));
    TEST_ASSERT_EQUAL_size_t(1, bus->own.size());  // one attempt, ended at the first failure
}

static void test_each_failing_call_makes_one_transaction()
{
    start();
    chip().present = false;
    for (uint32_t now = 10; now <= 30; now += 10) {
        bus->own.clear();
        TEST_ASSERT_FALSE(expander->write(0x01, now));
        TEST_ASSERT_EQUAL_size_t(1, bus->own.size());
    }
}

static void test_return_of_the_chip_writes_the_current_levels_before_enabling()
{
    start();
    chip().present = false;
    for (uint32_t now = 10; now <= 30; now += 10) expander->write(0x01, now);
    chip().present = true;
    chip().powerCycle();
    bus->own.clear();
    TEST_ASSERT_TRUE(expander->write(0x04, 1030));
    TEST_ASSERT_EQUAL_STRING("w 32 1 4", line(0).c_str());
    TEST_ASSERT_EQUAL_STRING("w 32 3 192", line(1).c_str());
    TEST_ASSERT_EQUAL_INT(1, chip().driven(2));
    TEST_ASSERT_EQUAL_INT(0, chip().driven(0));
    TEST_ASSERT_TRUE(expander->write(0x04, 1040));
}

static void test_success_clears_the_failure_series()
{
    start();
    uint8_t levels = 0x02;
    for (uint32_t now = 10; now < 200; now += 20) {
        levels ^= 0x01;  // a change, so that a transaction is due
        bus->failTransactions = 1;
        TEST_ASSERT_FALSE(expander->write(levels, now));
        TEST_ASSERT_TRUE(expander->write(levels, now + 10));
    }
}

static void test_absent_at_start_is_tried_again_after_a_pause()
{
    chip().present = false;
    expander->configure(*bus, kAddress, 0xFF, 0x00);
    TEST_ASSERT_FALSE(expander->begin(500));
    // Tried again at once, as often as a running chip may fail, then paused.
    TEST_ASSERT_EQUAL_size_t(Tca9554::kFailureLimit, bus->own.size());
    bus->own.clear();
    TEST_ASSERT_FALSE(expander->write(0x00, 1499));
    TEST_ASSERT_EQUAL_size_t(0, bus->own.size());
    chip().present = true;
    TEST_ASSERT_TRUE(expander->write(0x00, 1500));
    TEST_ASSERT_EQUAL_INT(0, chip().driven(7));
}

static void test_registers_that_do_not_take_the_value_fail_the_start()
{
    chip().stuck = true;
    expander->configure(*bus, kAddress, 0xFF, 0x00);
    TEST_ASSERT_FALSE(expander->begin(0));
    TEST_ASSERT_FALSE(expander->write(0x00, 10));
}

static void test_failure_at_any_step_of_the_start()
{
    for (uint32_t step = 0; step < 4; ++step) {
        FakeI2c other;
        other.chips[kAddress] = {};
        Tca9554 fresh;
        fresh.configure(other, kAddress, 0xFF, 0x00);
        struct Nth : plc::I2cBus {
            FakeI2c* inner;
            uint32_t left;
            // Fails from the transaction number "left" on.
            bool pass()
            {
                if (left == 0u) return false;
                --left;
                return true;
            }
            bool writeRegister(uint8_t a, uint8_t r, uint8_t v) override
            {
                return pass() && inner->writeRegister(a, r, v);
            }
            bool readRegister(uint8_t a, uint8_t r, uint8_t& v) override
            {
                return pass() && inner->readRegister(a, r, v);
            }
        } failing;
        failing.inner = &other;
        failing.left = step;
        fresh.configure(failing, kAddress, 0xFF, 0x00);
        TEST_ASSERT_FALSE(fresh.begin(0));
        // Outputs are never enabled before their levels are written.
        if (step == 0) TEST_ASSERT_EQUAL_INT(-1, other.chips[kAddress].driven(0));
    }
}

static void test_clock_wrap()
{
    start(0xFFFFFF00u);
    TEST_ASSERT_TRUE(expander->write(0x02, 0x000002E7u));  // 999 ms later
    TEST_ASSERT_EQUAL_size_t(0, bus->own.size());
    TEST_ASSERT_TRUE(expander->write(0x02, 0x000002E8u));
    TEST_ASSERT_EQUAL_size_t(4, bus->own.size());
}

static void test_start_survives_a_lost_transaction()
{
    expander->configure(*bus, kAddress, 0xFF, 0x00);
    bus->failTransactions = 2;
    TEST_ASSERT_TRUE(expander->begin(0));
    TEST_ASSERT_EQUAL_INT(0, chip().driven(0));
    TEST_ASSERT_EQUAL_UINT32(2, expander->failures());
}

static void test_acknowledged_value_that_was_not_taken_is_a_failure()
{
    start();
    chip().stuck = true;
    TEST_ASSERT_FALSE(expander->write(0x01, 10));
    TEST_ASSERT_EQUAL_UINT32(1, expander->failures());
}

static void test_long_work_can_be_put_off()
{
    start(0);
    TEST_ASSERT_FALSE(expander->longWorkDue(999));
    TEST_ASSERT_TRUE(expander->longWorkDue(1000));
    TEST_ASSERT_TRUE(expander->write(0x02, 1000, false));
    TEST_ASSERT_EQUAL_size_t(0, bus->own.size());
    TEST_ASSERT_TRUE(expander->write(0x01, 1010, false));  // changes still go out
    TEST_ASSERT_EQUAL_size_t(2, bus->own.size());
    TEST_ASSERT_TRUE(expander->longWorkDue(1020));
}

static void test_paused_chip_waits_for_its_turn()
{
    start();
    chip().present = false;
    for (uint32_t now = 10; now <= 30; now += 10) expander->write(0x01, now);
    chip().present = true;
    bus->own.clear();
    TEST_ASSERT_FALSE(expander->longWorkDue(1029));
    TEST_ASSERT_TRUE(expander->longWorkDue(1030));
    TEST_ASSERT_FALSE(expander->write(0x01, 1030, false));
    TEST_ASSERT_EQUAL_size_t(0, bus->own.size());
    TEST_ASSERT_TRUE(expander->write(0x01, 1040));
}

static void test_unconfigured_expander_fails_without_transaction()
{
    TEST_ASSERT_FALSE(expander->begin(0));
    TEST_ASSERT_FALSE(expander->write(0xFF, 10));
    TEST_ASSERT_EQUAL_UINT32(0, bus->transactions);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_rest_levels_are_written_before_the_outputs_are_enabled);
    RUN_TEST(test_levels_of_unused_channels_stay_low_in_the_register);
    RUN_TEST(test_unchanged_levels_cost_no_transaction);
    RUN_TEST(test_change_writes_and_checks_the_output_register);
    RUN_TEST(test_everything_is_written_again_every_second);
    RUN_TEST(test_frequent_changes_do_not_postpone_the_refresh);
    RUN_TEST(test_restarted_chip_is_found_and_set_up_again);
    RUN_TEST(test_change_after_a_restart_activates_nothing_by_itself);
    RUN_TEST(test_failed_write_is_reported_and_tried_again_at_once);
    RUN_TEST(test_failure_is_tried_again_even_if_the_levels_return);
    RUN_TEST(test_three_failures_pause_the_chip);
    RUN_TEST(test_each_failing_call_makes_one_transaction);
    RUN_TEST(test_return_of_the_chip_writes_the_current_levels_before_enabling);
    RUN_TEST(test_success_clears_the_failure_series);
    RUN_TEST(test_absent_at_start_is_tried_again_after_a_pause);
    RUN_TEST(test_registers_that_do_not_take_the_value_fail_the_start);
    RUN_TEST(test_failure_at_any_step_of_the_start);
    RUN_TEST(test_clock_wrap);
    RUN_TEST(test_start_survives_a_lost_transaction);
    RUN_TEST(test_acknowledged_value_that_was_not_taken_is_a_failure);
    RUN_TEST(test_long_work_can_be_put_off);
    RUN_TEST(test_paused_chip_waits_for_its_turn);
    RUN_TEST(test_unconfigured_expander_fails_without_transaction);
    return UNITY_END();
}
