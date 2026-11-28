// All the inputs and outputs of a board, alone and behind the scan controller.
#include <unity.h>

#include <plc/board_io.h>
#include <plc/board_rest.h>
#include <plc/controller.h>
#include <plc/standard_blocks.h>

#include "../common/program_builder.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "../common/fake_hardware.h"
#include "../common/fake_ports.h"

using plc::BoardExpander;
using plc::BoardExpanderType;
using plc::BoardInput;
using plc::BoardIo;
using plc::BoardOutput;
using plc::BoardOutputKind;
using plc::BoardProfile;
using plc::BoardPull;

namespace {

constexpr BoardOutputKind kPin = BoardOutputKind::kGpio;
constexpr BoardOutputKind kChannel = BoardOutputKind::kExpander;

const BoardInput kInputs[] = {
    {"I1", 4, false, BoardPull::kNone, 0},
    {"I2", 5, true, BoardPull::kUp, 0},
};
// Outputs of both kinds, mixed: the order of the list is the order of %Q.
const BoardOutput kOutputs[] = {
    {"Q1", kChannel, plc::kNoPin, 0, 3, false, false},
    {"Q2", kPin, 10, 0, 0, false, true},
    {"Q3", kChannel, plc::kNoPin, 1, 0, true, false},
    {"Q4", kPin, 11, 0, 0, true, false},
    {"Q5", kChannel, plc::kNoPin, 0, 0, false, true},
};
const plc::BoardI2cBus kBuses[] = {{1, 2, 100000}, {8, 9, 100000}};
const BoardExpander kExpanders[] = {
    {BoardExpanderType::kTca9554, 0, 0x20},
    {BoardExpanderType::kTca9554, 1, 0x21},
};

BoardProfile description()
{
    BoardProfile board{};
    board.id = "sample";
    board.name = "Sample";
    board.inputs = kInputs;
    board.inputCount = 2;
    board.outputs = kOutputs;
    board.outputCount = 5;
    board.i2cBuses = kBuses;
    board.i2cBusCount = 2;
    board.expanders = kExpanders;
    board.expanderCount = 2;
    board.statusLedGpio = plc::kNoPin;
    board.buzzerGpio = 46;
    return board;
}

struct Bench {
    HardwareLog log;
    FakeClock clock;
    FakePins pins{&log};
    FakeI2c first{&log, "a"};
    FakeI2c second{&log, "b"};
    plc::I2cBus* buses[2] = {&first, &second};
    BoardProfile board = description();

    Bench()
    {
        first.chips[0x20] = {};
        second.chips[0x21] = {};
        pins.levels[5] = true;
    }
};

Bench* bench;
BoardIo* io;

BoardIo& make()
{
    delete io;
    io = new BoardIo(bench->board, bench->pins, bench->buses, 2, bench->clock);
    return *io;
}

// Electrical levels of Q1..Q5.
std::vector<int> wires()
{
    return {bench->first.chips[0x20].driven(3), bench->pins.levels[10] ? 1 : 0,
            bench->second.chips[0x21].driven(0), bench->pins.levels[11] ? 1 : 0,
            bench->first.chips[0x20].driven(0)};
}

void expectWires(const std::vector<int>& expected)
{
    const std::vector<int> actual = wires();
    TEST_ASSERT_EQUAL_INT_ARRAY(expected.data(), actual.data(), expected.size());
}

// Q2 and Q5 rest true; Q3 and Q4 are active low.
const std::vector<int> kAtRest = {0, 1, 1, 1, 1};

plc::OutputImage image(const std::vector<int>& bits)
{
    plc::OutputImage result{};
    for (size_t i = 0; i < bits.size(); ++i) result.bits[i] = static_cast<uint8_t>(bits[i]);
    return result;
}

size_t indexOf(const std::string& start)
{
    for (size_t i = 0; i < bench->log.size(); ++i) {
        if (bench->log[i].rfind(start, 0) == 0) return i;
    }
    TEST_FAIL_MESSAGE(("not in the log: " + start).c_str());
    return 0;
}

}  // namespace

void setUp()
{
    bench = new Bench;
}

void tearDown()
{
    delete io;
    io = nullptr;
    delete bench;
}

static void test_begin_puts_every_output_at_rest()
{
    TEST_ASSERT_TRUE(make().begin());
    expectWires(kAtRest);
    TEST_ASSERT_EQUAL_INT(0, bench->pins.levels[46] ? 1 : 0);
    TEST_ASSERT_TRUE(bench->pins.outputs.count(46) == 1);
}

static void test_active_low_buzzer_rests_high()
{
    bench->board.buzzerActiveLow = true;
    TEST_ASSERT_TRUE(make().begin());
    TEST_ASSERT_TRUE(bench->pins.levels[46]);
}

static void test_outputs_come_before_inputs_and_expanders_first()
{
    TEST_ASSERT_TRUE(make().begin());
    TEST_ASSERT_TRUE(indexOf("a w 32 1") < indexOf("out 10"));
    TEST_ASSERT_TRUE(indexOf("b w 33 1") < indexOf("out 10"));
    TEST_ASSERT_TRUE(indexOf("out 11") < indexOf("in 4"));
    TEST_ASSERT_TRUE(indexOf("out 46") < indexOf("in 4"));
}

static void test_write_maps_each_output_to_its_wire()
{
    TEST_ASSERT_TRUE(make().begin());
    TEST_ASSERT_TRUE(io->writeOutputs(image({1, 0, 1, 1, 0})));
    expectWires({1, 0, 0, 0, 0});
    TEST_ASSERT_TRUE(io->writeOutputs(image({0, 1, 0, 0, 1})));
    expectWires({0, 1, 1, 1, 1});
    TEST_ASSERT_FALSE(bench->pins.misused);
}

static void test_any_non_zero_bit_is_true()
{
    TEST_ASSERT_TRUE(make().begin());
    TEST_ASSERT_TRUE(io->writeOutputs(image({2, 255, 0, 0, 0})));
    expectWires({1, 1, 1, 1, 0});
}

static void test_read_gives_the_inputs()
{
    TEST_ASSERT_TRUE(make().begin());
    bench->pins.levels[4] = true;
    bench->pins.levels[5] = false;
    plc::InputImage in{};
    TEST_ASSERT_TRUE(io->readInputs(in));
    TEST_ASSERT_EQUAL_UINT8(1, in.bits[0]);
    TEST_ASSERT_EQUAL_UINT8(1, in.bits[1]);
}

static void test_nothing_works_before_begin()
{
    make();
    plc::InputImage in{};
    TEST_ASSERT_FALSE(io->readInputs(in));
    TEST_ASSERT_FALSE(io->writeOutputs(image({1, 1, 1, 1, 1})));
    TEST_ASSERT_EQUAL_size_t(0, bench->log.size());
}

static void test_failing_expander_does_not_stop_the_other_outputs()
{
    TEST_ASSERT_TRUE(make().begin());
    bench->first.chips[0x20].present = false;
    TEST_ASSERT_FALSE(io->writeOutputs(image({1, 0, 1, 1, 0})));
    TEST_ASSERT_EQUAL_INT(0, bench->second.chips[0x21].driven(0));
    TEST_ASSERT_FALSE(bench->pins.levels[10]);
    TEST_ASSERT_EQUAL_UINT32(1, io->stats().expanderFailures);
}

static void test_failing_pin_does_not_stop_the_other_outputs()
{
    TEST_ASSERT_TRUE(make().begin());
    bench->pins.failWrite.insert(10);
    TEST_ASSERT_FALSE(io->writeOutputs(image({1, 0, 1, 1, 0})));
    expectWires({1, 1, 0, 0, 0});
}

static void test_absent_expander_at_start()
{
    bench->first.chips[0x20].present = false;
    TEST_ASSERT_FALSE(make().begin());
    // Everything else is prepared.
    TEST_ASSERT_TRUE(bench->pins.levels[10]);
    TEST_ASSERT_EQUAL_INT(1, bench->second.chips[0x21].driven(0));
    plc::InputImage in{};
    TEST_ASSERT_TRUE(io->readInputs(in));
    TEST_ASSERT_FALSE(io->writeOutputs(image({0, 1, 0, 0, 1})));
    bench->first.chips[0x20].present = true;
    bench->clock.advanceMs(plc::Tca9554::kRetryMs);
    TEST_ASSERT_TRUE(io->writeOutputs(image({0, 1, 0, 0, 1})));
    expectWires(kAtRest);
}

static void test_output_pin_that_cannot_be_set_up_makes_writes_fail()
{
    bench->pins.failConfigure.insert(10);
    TEST_ASSERT_FALSE(make().begin());
    TEST_ASSERT_FALSE(io->writeOutputs(image({1, 1, 1, 1, 1})));
    TEST_ASSERT_EQUAL_INT(1, bench->first.chips[0x20].driven(3));
}

static void test_input_pin_that_cannot_be_set_up_makes_reads_fail()
{
    bench->pins.failConfigure.insert(4);
    TEST_ASSERT_FALSE(make().begin());
    plc::InputImage in{};
    TEST_ASSERT_FALSE(io->readInputs(in));
    TEST_ASSERT_TRUE(io->writeOutputs(image({0, 1, 0, 0, 1})));
}

static void test_buzzer_that_cannot_be_set_up_is_reported_by_begin()
{
    bench->pins.failConfigure.insert(46);
    TEST_ASSERT_FALSE(make().begin());
    TEST_ASSERT_TRUE(io->writeOutputs(image({0, 1, 0, 0, 1})));
}

static void test_expander_without_output_is_left_alone()
{
    bench->board.outputCount = 2;  // only expander 0 and pin 10
    bench->second.chips[0x21].present = false;
    TEST_ASSERT_TRUE(make().begin());
    TEST_ASSERT_TRUE(io->writeOutputs(image({1, 1})));
    TEST_ASSERT_EQUAL_UINT32(0, bench->second.transactions);
    // Only channel 3 of the first expander is enabled.
    TEST_ASSERT_EQUAL_INT(-1, bench->first.chips[0x20].driven(0));
}

static void test_board_without_anything()
{
    bench->board = {};
    delete io;
    io = new BoardIo(bench->board, bench->pins, nullptr, 0, bench->clock);
    TEST_ASSERT_TRUE(io->begin());
    plc::InputImage in{};
    TEST_ASSERT_TRUE(io->readInputs(in));
    TEST_ASSERT_TRUE(io->writeOutputs(plc::OutputImage{}));
}

static void expectRefused()
{
    TEST_ASSERT_FALSE(make().begin());
    plc::InputImage in{};
    TEST_ASSERT_FALSE(io->readInputs(in));
    TEST_ASSERT_FALSE(io->writeOutputs(plc::OutputImage{}));
    TEST_ASSERT_EQUAL_size_t(0, bench->log.size());
}

static void test_unusable_descriptions_drive_nothing()
{
    static BoardOutput outputs[5];
    static BoardExpander expanders[2];
    const auto fresh = [&] {
        std::copy(kOutputs, kOutputs + 5, outputs);
        std::copy(kExpanders, kExpanders + 2, expanders);
        bench->board = description();
        bench->board.outputs = outputs;
        bench->board.expanders = expanders;
    };

    fresh();
    outputs[4].expander = 2;
    expectRefused();
    fresh();
    outputs[4].channel = 8;
    expectRefused();
    fresh();
    outputs[1].gpio = plc::kNoPin;
    expectRefused();
    fresh();
    expanders[1].bus = 2;
    expectRefused();
    fresh();
    bench->board.expanderCount = plc::kMaxExpanders + 1;
    expectRefused();
    fresh();
    bench->board.outputCount = plc::kMaxBits + 1;
    expectRefused();
    fresh();
    bench->board.inputCount = plc::kMaxBits + 1;
    expectRefused();
    fresh();
    bench->board.outputs = nullptr;
    expectRefused();
    fresh();
    bench->board.expanders = nullptr;
    expectRefused();
    fresh();
    bench->board.inputs = nullptr;
    expectRefused();
    fresh();
    bench->buses[1] = nullptr;
    expectRefused();
}

// --- before a restart ---

static void test_rest_can_be_forced_without_the_driver()
{
    TEST_ASSERT_TRUE(make().begin());
    TEST_ASSERT_TRUE(io->writeOutputs(image({1, 0, 1, 1, 0})));
    plc::restOutputs(bench->board, bench->pins, bench->buses, 2);
    expectWires(kAtRest);
}

static void test_forced_rest_stops_at_the_first_failure_of_a_bus()
{
    TEST_ASSERT_TRUE(make().begin());
    TEST_ASSERT_TRUE(io->writeOutputs(image({1, 0, 1, 1, 0})));
    bench->first.failTransactions = FakeI2c::kForever;
    const uint32_t before = bench->first.transactions;
    plc::restOutputs(bench->board, bench->pins, bench->buses, 2);
    TEST_ASSERT_EQUAL_UINT32(before + 1, bench->first.transactions);
    // The pins and the other bus are at rest.
    TEST_ASSERT_TRUE(bench->pins.levels[10]);
    TEST_ASSERT_TRUE(bench->pins.levels[11]);
    TEST_ASSERT_EQUAL_INT(1, bench->second.chips[0x21].driven(0));
}

static void test_forced_rest_ignores_what_it_cannot_use()
{
    static BoardOutput outputs[5];
    std::copy(kOutputs, kOutputs + 5, outputs);
    outputs[0].expander = 7;
    outputs[1].gpio = plc::kNoPin;
    outputs[2].channel = 9;
    bench->board.outputs = outputs;
    plc::restOutputs(bench->board, bench->pins, nullptr, 0);
    TEST_ASSERT_EQUAL_UINT32(0, bench->first.transactions + bench->second.transactions);
    TEST_ASSERT_TRUE(bench->pins.levels[11]);
}

// --- behind the controller ---

namespace {

struct Plant {
    FakeWatchdog watchdog;
    plc::BlockRegistry blocks;
    plc::ControllerConfig config;
    plc::Controller* controller = nullptr;

    Plant()
    {
        TEST_ASSERT_TRUE(plc::registerStandardBlocks(blocks));
        config.safeOutputs = plc::safeOutputImage(bench->board);
        controller = new plc::Controller(bench->clock, *io, watchdog, blocks, config);
    }
    ~Plant() { delete controller; }

    void scan()
    {
        controller->scan();
        bench->clock.advanceMs(10);
    }
};

}  // namespace

static void test_controller_keeps_the_board_at_rest_in_stop()
{
    TEST_ASSERT_TRUE(make().begin());
    Plant plant;
    for (int i = 0; i < 250; ++i) plant.scan();
    TEST_ASSERT_TRUE(plant.controller->state() == plc::State::kStop);
    expectWires(kAtRest);
}

static void test_dead_expander_faults_the_controller_within_the_refresh()
{
    TEST_ASSERT_TRUE(make().begin());
    Plant plant;
    plant.scan();
    bench->first.chips[0x20].present = false;
    int scans = 0;
    while (plant.controller->state() != plc::State::kFault && scans < 200) {
        plant.scan();
        ++scans;
    }
    TEST_ASSERT_TRUE(plant.controller->fault().code == plc::FaultCode::kOutputFailure);
    TEST_ASSERT_LESS_OR_EQUAL_INT(105, scans);
}

static void test_one_lost_transaction_is_not_a_fault()
{
    TEST_ASSERT_TRUE(make().begin());
    Plant plant;
    for (int i = 0; i < 500; ++i) {
        if (i % 50 == 0) bench->first.failTransactions = 1;
        plant.scan();
    }
    TEST_ASSERT_TRUE(plant.controller->state() == plc::State::kStop);
    TEST_ASSERT_TRUE(io->stats().expanderFailures > 0);
}

static void test_return_of_the_expander_restores_rest_even_in_fault()
{
    TEST_ASSERT_TRUE(make().begin());
    Plant plant;
    plant.scan();
    bench->first.chips[0x20].present = false;
    for (int i = 0; i < 300; ++i) plant.scan();
    TEST_ASSERT_TRUE(plant.controller->state() == plc::State::kFault);
    bench->first.chips[0x20].present = true;
    bench->first.chips[0x20].powerCycle();
    for (int i = 0; i < 101; ++i) plant.scan();
    expectWires(kAtRest);
    plant.controller->requestAcknowledge();
    for (int i = 0; i < 5; ++i) plant.scan();
    TEST_ASSERT_TRUE(plant.controller->state() == plc::State::kStop);
}

// --- time spent in one call ---

namespace {

// Eight expanders of one output each, on one bus or spread over the two of the bench.
struct Crowd {
    BoardOutput outputs[8];
    BoardExpander expanders[8];

    explicit Crowd(bool bothBuses)
    {
        for (uint8_t e = 0; e < 8; ++e) {
            const uint8_t bus = bothBuses ? e % 2 : 0;
            const auto address = static_cast<uint8_t>(0x20 + e);
            expanders[e] = {BoardExpanderType::kTca9554, bus, address};
            outputs[e] = {"Q", kChannel, plc::kNoPin, e, 0, false, false};
            (bus == 0 ? bench->first : bench->second).chips[address] = {};
        }
        bench->board.outputs = outputs;
        bench->board.outputCount = 8;
        bench->board.expanders = expanders;
        bench->board.expanderCount = 8;
    }
};

uint32_t transactions()
{
    return bench->first.transactions + bench->second.transactions;
}

plc::OutputImage allOn()
{
    plc::OutputImage on{};
    for (int i = 0; i < 8; ++i) on.bits[i] = 1;
    return on;
}

}  // namespace

static void test_periodic_writes_are_spread_over_the_calls()
{
    Crowd crowd(false);
    TEST_ASSERT_TRUE(make().begin());
    bench->clock.advanceMs(1000);
    for (int call = 0; call < 8; ++call) {
        const uint32_t before = transactions();
        TEST_ASSERT_TRUE(io->writeOutputs(plc::OutputImage{}));
        TEST_ASSERT_EQUAL_UINT32(4, transactions() - before);
        bench->clock.advanceMs(10);
    }
    const uint32_t before = transactions();
    TEST_ASSERT_TRUE(io->writeOutputs(plc::OutputImage{}));
    TEST_ASSERT_EQUAL_UINT32(0, transactions() - before);
}

static void test_every_expander_gets_its_turn_with_a_long_period()
{
    Crowd crowd(false);
    TEST_ASSERT_TRUE(make().begin());
    bench->first.own.clear();
    for (int call = 0; call < 16; ++call) {
        bench->clock.advanceMs(1000);
        TEST_ASSERT_TRUE(io->writeOutputs(plc::OutputImage{}));
    }
    for (int e = 0; e < 8; ++e) {
        const std::string direction = "w " + std::to_string(0x20 + e) + " 3 254";
        TEST_ASSERT_EQUAL_INT(2, static_cast<int>(std::count(
                                     bench->first.own.begin(), bench->first.own.end(),
                                     direction)));
    }
}

static void test_one_failed_transaction_per_bus_and_call()
{
    Crowd crowd(true);
    TEST_ASSERT_TRUE(make().begin());
    bench->first.failTransactions = FakeI2c::kForever;
    bench->second.failTransactions = FakeI2c::kForever;
    const plc::OutputImage on = allOn();
    for (int call = 0; call < 300; ++call) {
        const uint32_t first = bench->first.transactions;
        const uint32_t second = bench->second.transactions;
        TEST_ASSERT_FALSE(io->writeOutputs(call % 2 == 0 ? on : plc::OutputImage{}));
        TEST_ASSERT_LESS_OR_EQUAL_UINT32(1, bench->first.transactions - first);
        TEST_ASSERT_LESS_OR_EQUAL_UINT32(1, bench->second.transactions - second);
        bench->clock.advanceMs(10);
    }
}

static void test_failing_expander_leaves_the_others_driven_once_paused()
{
    Crowd crowd(false);
    TEST_ASSERT_TRUE(make().begin());
    bench->first.chips[0x20].present = false;
    const plc::OutputImage on = allOn();
    for (int call = 0; call < 4; ++call) {
        TEST_ASSERT_FALSE(io->writeOutputs(on));
        bench->clock.advanceMs(10);
    }
    for (int e = 1; e < 8; ++e) {
        TEST_ASSERT_EQUAL_INT(1, bench->first.chips[0x20 + e].driven(0));
    }
}

// A healthy transaction and a failed one, in simulated time.
static void giveDurations(FakeI2c& bus)
{
    bus.onTransaction = [](bool ok) { bench->clock.advanceUs(ok ? 450 : 4000); };
}

static void runProgram(Plant& plant)
{
    pb::ProgramBuilder builder;
    builder.code = {pb::end()};
    static std::vector<uint8_t> binary;
    pb::Binary built = builder.build();
    built.seal();
    binary = built.bytes;
    TEST_ASSERT_TRUE(plant.controller->load(binary.data(), binary.size()).ok());
    plant.scan();
    plant.controller->requestRun();
    plant.scan();
    TEST_ASSERT_TRUE(plant.controller->state() == plc::State::kRun);
}

static void test_lost_transactions_do_not_overrun_a_running_scan()
{
    giveDurations(bench->first);
    giveDurations(bench->second);
    TEST_ASSERT_TRUE(make().begin());
    Plant plant;
    runProgram(plant);
    for (int i = 0; i < 1000; ++i) {
        if (i % 37 == 0) bench->first.failTransactions = 1;
        plant.scan();
    }
    TEST_ASSERT_TRUE(plant.controller->state() == plc::State::kRun);
    TEST_ASSERT_EQUAL_UINT32(0, plant.controller->stats().overruns);
    TEST_ASSERT_TRUE(io->stats().expanderFailures > 5);
}

static void test_stuck_buses_end_in_an_output_fault()
{
    giveDurations(bench->first);
    giveDurations(bench->second);
    TEST_ASSERT_TRUE(make().begin());
    Plant plant;
    runProgram(plant);
    bench->first.failTransactions = FakeI2c::kForever;
    bench->second.failTransactions = FakeI2c::kForever;
    for (int i = 0; i < 200; ++i) plant.scan();
    TEST_ASSERT_TRUE(plant.controller->state() == plc::State::kFault);
    TEST_ASSERT_TRUE(plant.controller->fault().code == plc::FaultCode::kOutputFailure);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_periodic_writes_are_spread_over_the_calls);
    RUN_TEST(test_every_expander_gets_its_turn_with_a_long_period);
    RUN_TEST(test_one_failed_transaction_per_bus_and_call);
    RUN_TEST(test_failing_expander_leaves_the_others_driven_once_paused);
    RUN_TEST(test_lost_transactions_do_not_overrun_a_running_scan);
    RUN_TEST(test_stuck_buses_end_in_an_output_fault);
    RUN_TEST(test_begin_puts_every_output_at_rest);
    RUN_TEST(test_active_low_buzzer_rests_high);
    RUN_TEST(test_outputs_come_before_inputs_and_expanders_first);
    RUN_TEST(test_write_maps_each_output_to_its_wire);
    RUN_TEST(test_any_non_zero_bit_is_true);
    RUN_TEST(test_read_gives_the_inputs);
    RUN_TEST(test_nothing_works_before_begin);
    RUN_TEST(test_failing_expander_does_not_stop_the_other_outputs);
    RUN_TEST(test_failing_pin_does_not_stop_the_other_outputs);
    RUN_TEST(test_absent_expander_at_start);
    RUN_TEST(test_output_pin_that_cannot_be_set_up_makes_writes_fail);
    RUN_TEST(test_input_pin_that_cannot_be_set_up_makes_reads_fail);
    RUN_TEST(test_buzzer_that_cannot_be_set_up_is_reported_by_begin);
    RUN_TEST(test_expander_without_output_is_left_alone);
    RUN_TEST(test_board_without_anything);
    RUN_TEST(test_unusable_descriptions_drive_nothing);
    RUN_TEST(test_rest_can_be_forced_without_the_driver);
    RUN_TEST(test_forced_rest_stops_at_the_first_failure_of_a_bus);
    RUN_TEST(test_forced_rest_ignores_what_it_cannot_use);
    RUN_TEST(test_controller_keeps_the_board_at_rest_in_stop);
    RUN_TEST(test_dead_expander_faults_the_controller_within_the_refresh);
    RUN_TEST(test_one_lost_transaction_is_not_a_fault);
    RUN_TEST(test_return_of_the_expander_restores_rest_even_in_fault);
    return UNITY_END();
}
