// A whole station: start-up after any reset, scans, retained values and flash writes.
#include <unity.h>

#include <plc/runner.h>
#include <plc/standard_blocks.h>

#include <cstring>
#include <memory>
#include <vector>

#include "../common/fake_ports.h"
#include "../common/fake_storage.h"
#include "../common/program_builder.h"
#include "../../firmware/src/demo_program.h"

using plc::FaultCode;
using plc::ProgramSource;
using plc::ResetCause;
using plc::State;
using plc::StorageFile;
using Bytes = std::vector<uint8_t>;

namespace {

// Writes "tag" to QW0, counts the runs in D0 (retained) and in D1 (not retained), sets
// M0 (retained) when I0 is true. Divides by zero while I1 is true.
Bytes program(int32_t tag, uint16_t retainedCells = 1)
{
    namespace op = pb::op;
    std::vector<pb::Instruction> code = {
        pb::push(tag), pb::store(pb::kQW, 0),
        pb::load(pb::kD, 0), pb::push(1), pb::ins(op::ADD), pb::store(pb::kD, 0),
        pb::load(pb::kD, 1), pb::push(1), pb::ins(op::ADD), pb::store(pb::kD, 1),
        pb::load(pb::kM, 0), pb::load(pb::kI, 0), pb::ins(op::OR), pb::store(pb::kM, 0),
        pb::load(pb::kI, 1)};
    const int32_t end = static_cast<int32_t>(code.size()) + 5;
    code.insert(code.end(), {pb::jz(end), pb::push(1), pb::push(0), pb::ins(op::DIV),
                             pb::ins(op::DROP), pb::end()});
    pb::ProgramBuilder builder = pb::programWith(code);
    builder.inputBits = 2;
    builder.outputWords = 1;
    builder.memoryBits = 1;
    builder.data = {100, 0};
    builder.retainedBits = 1;
    builder.retainedCells = retainedCells;
    return builder.build().bytes;
}

// What stays when the processor restarts: the flash, and the memory kept by a reset.
struct Hardware {
    FakeStorage storage;
    plc::RetainedMemory retained;
    plc::CrashRecord crashes;
    FakeClock clock;

    Hardware() { powerCycle(); }
    void powerCycle()
    {
        std::memset(&retained, 0xC3, sizeof(retained));
        std::memset(&crashes, 0xC3, sizeof(crashes));
    }
    void store(const Bytes& bytes)
    {
        static uint8_t scratch[plc::kMaxProgramSize];
        plc::ProgramStore programs(storage);
        programs.open();
        TEST_ASSERT_TRUE(programs.save(bytes.data(), bytes.size(), scratch, sizeof(scratch)));
    }
};

// One start of the firmware.
struct Station {
    Hardware& hardware;
    FakeIo io;
    FakeWatchdog watchdog;
    plc::BlockRegistry blocks;
    plc::ProgramStore programs;
    plc::RetainKeeper retain;
    plc::CrashGuard guard;
    std::unique_ptr<plc::Controller> controller;
    std::unique_ptr<plc::Runner> runner;

    explicit Station(Hardware& kept, bool autoStart = false)
        : hardware(kept),
          io(kept.clock),
          programs(kept.storage),
          retain(kept.retained, kept.storage),
          guard(kept.crashes)
    {
        plc::registerStandardBlocks(blocks);
        plc::ControllerConfig config;
        config.autoStart = autoStart;
        controller.reset(new plc::Controller(kept.clock, io, watchdog, blocks, config,
                                             nullptr, &retain));
        runner.reset(new plc::Runner(*controller, programs, retain, guard, kept.clock));
    }
    // True if any cycle was held up.
    bool cycles(int count)
    {
        bool held = false;
        for (int i = 0; i < count; ++i) {
            held = runner->cycle() || held;
            hardware.clock.advanceMs(10);
        }
        return held;
    }
    void run()
    {
        cycles(1);
        controller->requestRun();
        cycles(1);
        TEST_ASSERT_TRUE(controller->state() == State::kRun);
    }
    bool stop()
    {
        controller->requestStop();
        return cycles(1);
    }
    int32_t tag() const { return controller->memory().output.words[0]; }
    int32_t data(int i) const { return controller->memory().data[i]; }
    uint8_t bit() const { return controller->memory().memoryBits[0]; }
};

}  // namespace

void setUp() {}
void tearDown() {}

// ---- which program starts

static void test_empty_station_waits_in_stop()
{
    Hardware hardware;
    Station station(hardware);
    const plc::StartReport report = station.runner->start(ResetCause::kPowerOn);
    TEST_ASSERT_TRUE(report.source == ProgramSource::kNone);
    TEST_ASSERT_TRUE(report.fault == FaultCode::kNone);
    TEST_ASSERT_FALSE(report.damagedStore);
    station.cycles(3);
    TEST_ASSERT_TRUE(station.controller->state() == State::kStop);
    TEST_ASSERT_EQUAL_UINT32(0, hardware.storage.writes);
}

static void test_stored_program_runs()
{
    Hardware hardware;
    hardware.store(program(7));
    Station station(hardware, true);
    TEST_ASSERT_TRUE(station.runner->start(ResetCause::kPowerOn).source ==
                     ProgramSource::kStored);
    station.cycles(3);
    TEST_ASSERT_TRUE(station.controller->state() == State::kRun);
    TEST_ASSERT_EQUAL_INT32(7, station.tag());
}

static void test_refused_program_falls_back_to_the_one_before()
{
    Hardware hardware;
    hardware.store(program(1));
    hardware.store(Bytes{1, 2, 3});
    Station station(hardware, true);
    const plc::StartReport report = station.runner->start(ResetCause::kPowerOn);
    TEST_ASSERT_TRUE(report.source == ProgramSource::kPrevious);
    TEST_ASSERT_TRUE(report.refused != plc::LoadError::kNone);
    station.cycles(3);
    TEST_ASSERT_EQUAL_INT32(1, station.tag());
    // The choice is kept.
    Station again(hardware, true);
    TEST_ASSERT_TRUE(again.runner->start(ResetCause::kPowerOn).source ==
                     ProgramSource::kStored);
}

static void test_nothing_usable_leaves_no_program()
{
    Hardware hardware;
    hardware.store(Bytes{1, 2, 3});
    Station station(hardware, true);
    const plc::StartReport report = station.runner->start(ResetCause::kPowerOn);
    TEST_ASSERT_TRUE(report.source == ProgramSource::kNone);
    TEST_ASSERT_TRUE(report.refused != plc::LoadError::kNone);
    station.cycles(3);
    TEST_ASSERT_TRUE(station.controller->state() == State::kStop);
}

static void test_damaged_store_is_reported()
{
    Hardware hardware;
    hardware.store(program(1));
    hardware.storage.files[StorageFile::kProgramRecord][0] ^= 1;
    Station station(hardware);
    TEST_ASSERT_TRUE(station.runner->start(ResetCause::kPowerOn).damagedStore);
}

static void test_built_in_program_serves_only_without_a_stored_one()
{
    Hardware hardware;
    const Bytes builtIn = program(99);
    {
        Station station(hardware, true);
        const plc::StartReport report =
            station.runner->start(ResetCause::kPowerOn, builtIn.data(), builtIn.size());
        TEST_ASSERT_TRUE(report.source == ProgramSource::kBuiltIn);
        station.cycles(3);
        TEST_ASSERT_EQUAL_INT32(99, station.tag());
        TEST_ASSERT_EQUAL_UINT32(0, hardware.storage.writes);
    }
    hardware.store(program(5));
    Station station(hardware, true);
    TEST_ASSERT_TRUE(station.runner->start(ResetCause::kPowerOn, builtIn.data(), builtIn.size())
                         .source == ProgramSource::kStored);
}

// ---- after a crash

static void test_crash_waits_for_an_acknowledge()
{
    Hardware hardware;
    hardware.store(program(7));
    Station(hardware, true).runner->start(ResetCause::kPowerOn);
    Station station(hardware, true);
    const plc::StartReport report = station.runner->start(ResetCause::kCrash);
    TEST_ASSERT_TRUE(report.fault == FaultCode::kCrash);
    TEST_ASSERT_TRUE(report.source == ProgramSource::kStored);
    station.cycles(10);
    TEST_ASSERT_TRUE(station.controller->state() == State::kFault);
    TEST_ASSERT_EQUAL_INT32(0, station.tag());
    station.controller->requestAcknowledge();
    station.cycles(1);
    TEST_ASSERT_TRUE(station.controller->state() == State::kStop);
}

static void test_repeated_crashes_go_back_then_give_up()
{
    Hardware hardware;
    hardware.store(program(1));
    hardware.store(program(2));
    const Bytes builtIn = program(99);
    Station(hardware).runner->start(ResetCause::kPowerOn);
    const auto crash = [&](ProgramSource expected, bool gaveUp, int line) {
        Station station(hardware);
        const plc::StartReport report =
            station.runner->start(ResetCause::kWatchdog, builtIn.data(), builtIn.size());
        UNITY_TEST_ASSERT(report.source == expected, line, "program source");
        UNITY_TEST_ASSERT(report.tooManyCrashes == gaveUp, line, "too many crashes");
        UNITY_TEST_ASSERT(report.fault == FaultCode::kWatchdog, line, "fault");
    };
    crash(ProgramSource::kStored, false, __LINE__);
    crash(ProgramSource::kStored, false, __LINE__);
    crash(ProgramSource::kPrevious, true, __LINE__);
    crash(ProgramSource::kStored, false, __LINE__);
    crash(ProgramSource::kStored, false, __LINE__);
    // No program at all, not even the built-in one.
    crash(ProgramSource::kNone, true, __LINE__);
    Station station(hardware);
    TEST_ASSERT_TRUE(station.runner->start(ResetCause::kPowerOn).source ==
                     ProgramSource::kNone);
}

static void test_a_minute_without_crash_clears_the_count()
{
    Hardware hardware;
    hardware.store(program(2));
    Station(hardware).runner->start(ResetCause::kPowerOn);
    Station(hardware).runner->start(ResetCause::kCrash);
    {
        Station station(hardware);
        station.runner->start(ResetCause::kCrash);
        station.cycles(6001);
    }
    Station station(hardware);
    TEST_ASSERT_FALSE(station.runner->start(ResetCause::kCrash).tooManyCrashes);
}

static void test_less_than_a_minute_does_not()
{
    Hardware hardware;
    hardware.store(program(2));
    Station(hardware).runner->start(ResetCause::kPowerOn);
    Station(hardware).runner->start(ResetCause::kCrash);
    {
        Station station(hardware);
        station.runner->start(ResetCause::kCrash);
        station.cycles(5999);
    }
    Station station(hardware);
    TEST_ASSERT_TRUE(station.runner->start(ResetCause::kCrash).tooManyCrashes);
}

static void test_stall_announced_by_another_task()
{
    Hardware hardware;
    {
        Station station(hardware);
        station.runner->start(ResetCause::kPowerOn);
        station.cycles(2);
        TEST_ASSERT_EQUAL_UINT32(2, station.runner->beats());
        station.runner->stalled();
    }
    Station station(hardware);
    TEST_ASSERT_TRUE(station.runner->start(ResetCause::kSoftware).fault == FaultCode::kWatchdog);
}

// ---- retained values

static void test_flash_is_written_when_a_run_ends_only()
{
    Hardware hardware;
    hardware.store(program(7));
    Station station(hardware);
    station.runner->start(ResetCause::kPowerOn);
    const uint32_t before = hardware.storage.writes;
    station.run();
    TEST_ASSERT_FALSE(station.cycles(500));
    TEST_ASSERT_EQUAL_UINT32(before, hardware.storage.writes);
    TEST_ASSERT_TRUE(station.stop());
    TEST_ASSERT_EQUAL_UINT32(before + 1, hardware.storage.writes);
    TEST_ASSERT_FALSE(station.cycles(500));
    TEST_ASSERT_EQUAL_UINT32(before + 1, hardware.storage.writes);
}

static void test_unchanged_values_are_not_written_again()
{
    Hardware hardware;
    hardware.store(program(7, 0));  // M0 only
    Station station(hardware);
    station.runner->start(ResetCause::kPowerOn);
    station.run();
    station.stop();
    const uint32_t after = hardware.storage.writes;
    station.controller->requestRun();
    station.cycles(5);
    TEST_ASSERT_FALSE(station.stop());
    TEST_ASSERT_EQUAL_UINT32(after, hardware.storage.writes);
}

static void test_fault_saves_the_last_complete_run()
{
    Hardware hardware;
    hardware.store(program(7));
    Station station(hardware);
    station.runner->start(ResetCause::kPowerOn);
    station.run();
    station.cycles(4);
    const int32_t kept = station.data(0);
    station.io.inputs.bits[1] = 1;
    TEST_ASSERT_TRUE(station.cycles(1));
    hardware.powerCycle();
    Station again(hardware);
    again.runner->start(ResetCause::kPowerOn);
    TEST_ASSERT_EQUAL_INT32(kept, again.data(0));
}

static void test_values_survive_a_power_cycle_from_the_last_stop()
{
    Hardware hardware;
    hardware.store(program(7));
    int32_t kept = 0;
    {
        Station station(hardware);
        station.runner->start(ResetCause::kPowerOn);
        station.run();
        station.io.inputs.bits[0] = 1;
        station.cycles(5);
        station.stop();
        kept = station.data(0);
        station.controller->requestRun();
        station.cycles(3);  // lost: the power fails during this run
    }
    hardware.powerCycle();
    Station station(hardware);
    station.runner->start(ResetCause::kPowerOn);
    TEST_ASSERT_EQUAL_INT32(kept, station.data(0));
    TEST_ASSERT_EQUAL_UINT8(1, station.bit());
    TEST_ASSERT_EQUAL_INT32(0, station.data(1));  // not retained: initial value
}

static void test_values_survive_a_crash_from_the_last_cycle()
{
    Hardware hardware;
    hardware.store(program(7));
    int32_t kept = 0;
    {
        Station station(hardware);
        station.runner->start(ResetCause::kPowerOn);
        station.run();
        station.cycles(20);
        kept = station.data(0);
    }
    Station station(hardware);
    station.runner->start(ResetCause::kCrash);
    TEST_ASSERT_EQUAL_INT32(kept, station.data(0));
}

static void test_half_written_copy_is_ignored()
{
    Hardware hardware;
    hardware.store(program(7));
    int32_t kept = 0;
    {
        Station station(hardware);
        station.runner->start(ResetCause::kPowerOn);
        station.run();
        station.cycles(20);
        kept = station.data(0);
    }
    // The newest copy is damaged: the one before it serves.
    plc::RetainedImage* newest = &hardware.retained.copies[0];
    if (hardware.retained.copies[1].sequence > newest->sequence) {
        newest = &hardware.retained.copies[1];
    }
    newest->cells[0] ^= 1;
    Station station(hardware);
    station.runner->start(ResetCause::kCrash);
    TEST_ASSERT_EQUAL_INT32(kept - 1, station.data(0));
}

static void test_another_program_starts_from_its_initial_values()
{
    Hardware hardware;
    hardware.store(program(7));
    {
        Station station(hardware);
        station.runner->start(ResetCause::kPowerOn);
        station.run();
        station.cycles(5);
        station.stop();
    }
    hardware.store(program(8));
    Station station(hardware);
    station.runner->start(ResetCause::kSoftware);
    TEST_ASSERT_EQUAL_INT32(100, station.data(0));
}

static void test_failed_write_is_tried_again_after_a_pause()
{
    Hardware hardware;
    hardware.store(program(7));
    Station station(hardware);
    station.runner->start(ResetCause::kPowerOn);
    station.run();
    hardware.storage.writesLeft = 0;
    const uint32_t before = hardware.storage.writes;
    TEST_ASSERT_TRUE(station.stop());
    TEST_ASSERT_EQUAL_UINT32(1, station.runner->persistFailures());
    station.cycles(498);
    TEST_ASSERT_EQUAL_UINT32(before + 1, hardware.storage.writes);
    hardware.storage.writesLeft = FakeStorage::kNever;
    station.cycles(3);
    TEST_ASSERT_EQUAL_UINT32(before + 2, hardware.storage.writes);
    TEST_ASSERT_EQUAL_UINT32(1, station.runner->persistFailures());
}

static void test_pending_write_waits_for_the_end_of_a_new_run()
{
    Hardware hardware;
    hardware.store(program(7));
    Station station(hardware);
    station.runner->start(ResetCause::kPowerOn);
    station.run();
    hardware.storage.writesLeft = 0;
    station.stop();
    station.controller->requestRun();
    const uint32_t before = hardware.storage.writes;
    station.cycles(1000);
    TEST_ASSERT_EQUAL_UINT32(before, hardware.storage.writes);
}

static void test_flash_content_that_is_not_sound_is_ignored()
{
    Hardware hardware;
    hardware.store(program(7));
    {
        Station station(hardware);
        station.runner->start(ResetCause::kPowerOn);
        station.run();
        station.stop();
    }
    // A retained value changes in flash.
    hardware.storage.files[StorageFile::kRetained][offsetof(plc::RetainedImage, cells)] ^= 1;
    hardware.powerCycle();
    Station station(hardware);
    station.runner->start(ResetCause::kPowerOn);
    TEST_ASSERT_EQUAL_INT32(100, station.data(0));
    hardware.storage.files[StorageFile::kRetained].resize(3);
    hardware.powerCycle();
    Station again(hardware);
    again.runner->start(ResetCause::kPowerOn);
    TEST_ASSERT_EQUAL_INT32(100, again.data(0));
}

// ---- what a restart must not lose

static void test_values_kept_through_a_crash_reach_the_flash_at_start()
{
    Hardware hardware;
    hardware.store(program(7));
    int32_t kept = 0;
    {
        Station station(hardware);
        station.runner->start(ResetCause::kPowerOn);
        station.run();
        station.cycles(5);
        station.stop();
        station.controller->requestRun();
        station.cycles(20);
        kept = station.data(0);
    }
    Station(hardware).runner->start(ResetCause::kCrash);
    hardware.powerCycle();  // before any other run
    Station station(hardware);
    station.runner->start(ResetCause::kPowerOn);
    TEST_ASSERT_EQUAL_INT32(kept, station.data(0));
}

static void test_write_that_fails_at_start_is_tried_again()
{
    Hardware hardware;
    hardware.store(program(7));
    {
        Station station(hardware);
        station.runner->start(ResetCause::kPowerOn);
        station.run();
        station.cycles(5);
    }
    Station station(hardware);
    hardware.storage.writesLeft = 0;
    station.runner->start(ResetCause::kCrash);
    TEST_ASSERT_EQUAL_UINT32(1, station.runner->persistFailures());
    hardware.storage.writesLeft = FakeStorage::kNever;
    const uint32_t before = hardware.storage.writes;
    station.cycles(502);
    TEST_ASSERT_EQUAL_UINT32(before + 1, hardware.storage.writes);
}

static void test_the_supervisor_can_see_a_flash_write()
{
    Hardware hardware;
    hardware.store(program(7));
    Station station(hardware);
    station.runner->start(ResetCause::kPowerOn);
    station.run();
    TEST_ASSERT_FALSE(station.runner->writingFlash());
    bool seen = false;
    uint32_t during = 0;
    hardware.storage.onWrite = [&] {
        seen = station.runner->writingFlash();
        during = station.runner->beats();
    };
    station.stop();
    TEST_ASSERT_TRUE(seen);
    TEST_ASSERT_FALSE(station.runner->writingFlash());
    // A new sign of life once the write is over.
    TEST_ASSERT_EQUAL_UINT32(during + 1, station.runner->beats());
}

static void test_no_built_in_program_over_a_damaged_store()
{
    Hardware hardware;
    hardware.store(program(1));
    hardware.storage.files[StorageFile::kProgramRecord][0] ^= 1;
    const Bytes builtIn = program(99);
    Station station(hardware, true);
    const plc::StartReport report =
        station.runner->start(ResetCause::kPowerOn, builtIn.data(), builtIn.size());
    TEST_ASSERT_TRUE(report.source == ProgramSource::kNone);
    station.cycles(3);
    TEST_ASSERT_TRUE(station.controller->state() == State::kStop);
}

static void test_no_built_in_program_after_giving_up()
{
    Hardware hardware;
    hardware.store(program(1));
    const Bytes builtIn = program(99);
    Station(hardware).runner->start(ResetCause::kPowerOn);
    for (int i = 0; i < 3; ++i) Station(hardware).runner->start(ResetCause::kCrash);
    Station station(hardware);
    TEST_ASSERT_TRUE(station.runner->start(ResetCause::kPowerOn, builtIn.data(), builtIn.size())
                         .source == ProgramSource::kNone);
}

// ---- the demonstration program

static void test_demonstration_program_copies_the_first_input()
{
    Hardware hardware;
    Station station(hardware, true);
    const plc::StartReport report = station.runner->start(
        ResetCause::kPowerOn, plc::demo::kProgram, sizeof(plc::demo::kProgram));
    TEST_ASSERT_TRUE(report.source == ProgramSource::kBuiltIn);
    station.cycles(3);
    TEST_ASSERT_TRUE(station.controller->state() == State::kRun);
    TEST_ASSERT_EQUAL_UINT8(0, station.io.outputs.bits[0]);
    station.io.inputs.bits[0] = 1;
    station.cycles(1);
    TEST_ASSERT_EQUAL_UINT8(1, station.io.outputs.bits[0]);
    TEST_ASSERT_EQUAL_UINT8(0, station.io.outputs.bits[1]);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_empty_station_waits_in_stop);
    RUN_TEST(test_stored_program_runs);
    RUN_TEST(test_refused_program_falls_back_to_the_one_before);
    RUN_TEST(test_nothing_usable_leaves_no_program);
    RUN_TEST(test_damaged_store_is_reported);
    RUN_TEST(test_built_in_program_serves_only_without_a_stored_one);
    RUN_TEST(test_crash_waits_for_an_acknowledge);
    RUN_TEST(test_repeated_crashes_go_back_then_give_up);
    RUN_TEST(test_a_minute_without_crash_clears_the_count);
    RUN_TEST(test_less_than_a_minute_does_not);
    RUN_TEST(test_stall_announced_by_another_task);
    RUN_TEST(test_flash_is_written_when_a_run_ends_only);
    RUN_TEST(test_unchanged_values_are_not_written_again);
    RUN_TEST(test_fault_saves_the_last_complete_run);
    RUN_TEST(test_values_survive_a_power_cycle_from_the_last_stop);
    RUN_TEST(test_values_survive_a_crash_from_the_last_cycle);
    RUN_TEST(test_half_written_copy_is_ignored);
    RUN_TEST(test_another_program_starts_from_its_initial_values);
    RUN_TEST(test_failed_write_is_tried_again_after_a_pause);
    RUN_TEST(test_pending_write_waits_for_the_end_of_a_new_run);
    RUN_TEST(test_flash_content_that_is_not_sound_is_ignored);
    RUN_TEST(test_values_kept_through_a_crash_reach_the_flash_at_start);
    RUN_TEST(test_write_that_fails_at_start_is_tried_again);
    RUN_TEST(test_the_supervisor_can_see_a_flash_write);
    RUN_TEST(test_no_built_in_program_over_a_damaged_store);
    RUN_TEST(test_no_built_in_program_after_giving_up);
    RUN_TEST(test_demonstration_program_copies_the_first_input);
    return UNITY_END();
}
