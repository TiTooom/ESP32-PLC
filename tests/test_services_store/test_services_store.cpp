// The two program slots, the crash count and the stall detector.
#include <unity.h>

#include <plc/crash_guard.h>
#include <plc/program_store.h>
#include <plc/stall_detector.h>

#include <cstring>
#include <vector>

#include "../common/fake_storage.h"

using plc::CrashGuard;
using plc::CrashRecord;
using plc::FaultCode;
using plc::ProgramStore;
using plc::ResetCause;
using plc::StorageFile;
using plc::StoreState;
using Slot = plc::ProgramStore::Which;

namespace {

using Bytes = std::vector<uint8_t>;

uint8_t buffer[plc::kMaxProgramSize];
uint8_t scratch[plc::kMaxProgramSize];

bool save(ProgramStore& store, const Bytes& bytes)
{
    return store.save(bytes.data(), bytes.size(), scratch, sizeof(scratch));
}

Bytes read(ProgramStore& store, Slot which)
{
    const size_t size = store.read(which, buffer, sizeof(buffer));
    return Bytes(buffer, buffer + size);
}

const Bytes kFirst = {1, 2, 3};
const Bytes kSecond = {4, 5, 6, 7};
const Bytes kThird = {8};

}  // namespace

void setUp() {}
void tearDown() {}

// ---- program slots

static void test_new_storage_is_empty()
{
    FakeStorage storage;
    ProgramStore store(storage);
    TEST_ASSERT_TRUE(store.open() == StoreState::kEmpty);
    TEST_ASSERT_FALSE(store.hasActive());
    TEST_ASSERT_FALSE(store.hasPrevious());
    TEST_ASSERT_EQUAL_size_t(0, read(store, Slot::kActive).size());
    TEST_ASSERT_FALSE(store.revert());
    TEST_ASSERT_EQUAL_UINT32(0, storage.writes);
}

static void test_save_keeps_the_program_before()
{
    FakeStorage storage;
    ProgramStore store(storage);
    store.open();
    TEST_ASSERT_TRUE(save(store, kFirst));
    TEST_ASSERT_TRUE(read(store, Slot::kActive) == kFirst);
    TEST_ASSERT_FALSE(store.hasPrevious());
    TEST_ASSERT_TRUE(save(store, kSecond));
    TEST_ASSERT_TRUE(read(store, Slot::kActive) == kSecond);
    TEST_ASSERT_TRUE(read(store, Slot::kPrevious) == kFirst);
    TEST_ASSERT_TRUE(save(store, kThird));
    TEST_ASSERT_TRUE(read(store, Slot::kActive) == kThird);
    TEST_ASSERT_TRUE(read(store, Slot::kPrevious) == kSecond);
}

static void test_choice_survives_a_restart()
{
    FakeStorage storage;
    {
        ProgramStore store(storage);
        store.open();
        save(store, kFirst);
        save(store, kSecond);
    }
    ProgramStore store(storage);
    TEST_ASSERT_TRUE(store.open() == StoreState::kReady);
    TEST_ASSERT_TRUE(read(store, Slot::kActive) == kSecond);
    TEST_ASSERT_TRUE(read(store, Slot::kPrevious) == kFirst);
}

static void test_revert_goes_back_once()
{
    FakeStorage storage;
    ProgramStore store(storage);
    store.open();
    save(store, kFirst);
    save(store, kSecond);
    TEST_ASSERT_TRUE(store.revert());
    TEST_ASSERT_TRUE(read(store, Slot::kActive) == kFirst);
    TEST_ASSERT_FALSE(store.hasPrevious());
    TEST_ASSERT_FALSE(store.revert());
    ProgramStore again(storage);
    again.open();
    TEST_ASSERT_TRUE(read(again, Slot::kActive) == kFirst);
}

static void test_discard_leaves_no_program()
{
    FakeStorage storage;
    ProgramStore store(storage);
    store.open();
    save(store, kFirst);
    TEST_ASSERT_TRUE(store.discard());
    TEST_ASSERT_FALSE(store.hasActive());
    ProgramStore again(storage);
    TEST_ASSERT_TRUE(again.open() == StoreState::kReady);
    TEST_ASSERT_FALSE(again.hasActive());
    TEST_ASSERT_TRUE(save(again, kSecond));
    TEST_ASSERT_TRUE(read(again, Slot::kActive) == kSecond);
}

static void test_power_cut_at_any_write_keeps_a_whole_program()
{
    for (uint32_t allowed = 0; allowed < 4; ++allowed) {
        FakeStorage storage;
        ProgramStore store(storage);
        store.open();
        save(store, kFirst);
        save(store, kSecond);
        storage.writesLeft = allowed;
        const bool saved = save(store, kThird);
        ProgramStore after(storage);
        TEST_ASSERT_TRUE(after.open() == StoreState::kReady);
        const Bytes active = read(after, Slot::kActive);
        TEST_ASSERT_TRUE(active == (saved ? kThird : kSecond));
        // The slot announced as previous holds a whole program too.
        if (after.hasPrevious()) {
            const Bytes previous = read(after, Slot::kPrevious);
            TEST_ASSERT_TRUE(previous == (saved ? kSecond : kFirst));
        }
        // The store in memory agrees with the flash.
        TEST_ASSERT_TRUE(read(store, Slot::kActive) == active);
    }
}

static void test_program_not_written_as_given_is_refused()
{
    FakeStorage storage;
    ProgramStore store(storage);
    store.open();
    save(store, kFirst);
    storage.corruptWrites = true;
    TEST_ASSERT_FALSE(save(store, kSecond));
    TEST_ASSERT_TRUE(read(store, Slot::kActive) == kFirst);
}

static void test_unusable_programs_are_not_saved()
{
    FakeStorage storage;
    ProgramStore store(storage);
    store.open();
    static Bytes large(plc::kMaxProgramSize + 1, 1);
    TEST_ASSERT_FALSE(save(store, large));
    TEST_ASSERT_FALSE(store.save(nullptr, 3, scratch, sizeof(scratch)));
    TEST_ASSERT_FALSE(store.save(kFirst.data(), 0, scratch, sizeof(scratch)));
    TEST_ASSERT_FALSE(store.save(kFirst.data(), kFirst.size(), scratch, 2));
    TEST_ASSERT_FALSE(store.save(kFirst.data(), kFirst.size(), nullptr, sizeof(scratch)));
    TEST_ASSERT_EQUAL_UINT32(0, storage.writes);
}

static void test_damaged_record_is_reported()
{
    FakeStorage storage;
    {
        ProgramStore store(storage);
        store.open();
        save(store, kFirst);
    }
    const Bytes record = storage.files[StorageFile::kProgramRecord];
    for (size_t i = 0; i < record.size(); ++i) {
        storage.files[StorageFile::kProgramRecord] = record;
        storage.files[StorageFile::kProgramRecord][i] ^= 1;
        ProgramStore store(storage);
        TEST_ASSERT_TRUE(store.open() == StoreState::kCorrupt);
        TEST_ASSERT_FALSE(store.hasActive());
    }
    storage.files[StorageFile::kProgramRecord] = Bytes(record.begin(), record.end() - 1);
    ProgramStore store(storage);
    TEST_ASSERT_TRUE(store.open() == StoreState::kCorrupt);
    // A new program repairs the store.
    TEST_ASSERT_TRUE(save(store, kSecond));
    TEST_ASSERT_TRUE(read(store, Slot::kActive) == kSecond);
}

// ---- crashes

static void test_power_on_forgets_garbage()
{
    CrashRecord record;
    std::memset(&record, 0xA7, sizeof(record));
    CrashGuard guard(record);
    const plc::BootVerdict verdict = guard.start(ResetCause::kPowerOn);
    TEST_ASSERT_TRUE(verdict.fault == FaultCode::kNone);
    TEST_ASSERT_EQUAL_UINT8(0, verdict.crashes);
    TEST_ASSERT_FALSE(verdict.tooMany);
}

static void test_third_crash_in_a_row_is_too_many()
{
    CrashRecord record = {};
    CrashGuard(record).start(ResetCause::kPowerOn);
    for (int round = 0; round < 2; ++round) {
        for (uint8_t i = 1; i <= 3; ++i) {
            const plc::BootVerdict verdict = CrashGuard(record).start(ResetCause::kCrash);
            TEST_ASSERT_TRUE(verdict.fault == FaultCode::kCrash);
            TEST_ASSERT_EQUAL_UINT8(i, verdict.crashes);
            TEST_ASSERT_EQUAL(i == plc::kCrashLimit, verdict.tooMany);
        }
    }
}

static void test_watchdog_counts_like_a_crash()
{
    CrashRecord record = {};
    CrashGuard(record).start(ResetCause::kPowerOn);
    CrashGuard(record).start(ResetCause::kCrash);
    const plc::BootVerdict verdict = CrashGuard(record).start(ResetCause::kWatchdog);
    TEST_ASSERT_TRUE(verdict.fault == FaultCode::kWatchdog);
    TEST_ASSERT_EQUAL_UINT8(2, verdict.crashes);
}

static void test_stable_run_and_power_cycle_clear_the_count()
{
    CrashRecord record = {};
    CrashGuard guard(record);
    guard.start(ResetCause::kPowerOn);
    guard.start(ResetCause::kCrash);
    guard.start(ResetCause::kCrash);
    guard.stable();
    TEST_ASSERT_EQUAL_UINT8(1, guard.start(ResetCause::kCrash).crashes);
    guard.start(ResetCause::kPowerOn);
    TEST_ASSERT_EQUAL_UINT8(1, guard.start(ResetCause::kCrash).crashes);
}

static void test_wanted_restart_is_no_fault_but_does_not_clear()
{
    CrashRecord record = {};
    CrashGuard guard(record);
    guard.start(ResetCause::kPowerOn);
    guard.start(ResetCause::kCrash);
    TEST_ASSERT_TRUE(guard.start(ResetCause::kSoftware).fault == FaultCode::kNone);
    TEST_ASSERT_EQUAL_UINT8(2, guard.start(ResetCause::kCrash).crashes);
}

static void test_announced_stall_is_a_watchdog()
{
    CrashRecord record = {};
    CrashGuard(record).start(ResetCause::kPowerOn);
    CrashGuard(record).announceStall();
    const plc::BootVerdict verdict = CrashGuard(record).start(ResetCause::kSoftware);
    TEST_ASSERT_TRUE(verdict.fault == FaultCode::kWatchdog);
    TEST_ASSERT_EQUAL_UINT8(1, verdict.crashes);
    // Once only.
    TEST_ASSERT_TRUE(CrashGuard(record).start(ResetCause::kSoftware).fault == FaultCode::kNone);
}

static void test_stall_mark_survives_a_stable_run_written_at_the_same_time()
{
    CrashRecord record = {};
    CrashGuard guard(record);
    guard.start(ResetCause::kPowerOn);
    // The two come from different tasks.
    guard.announceStall();
    guard.stable();
    TEST_ASSERT_TRUE(guard.start(ResetCause::kSoftware).fault == FaultCode::kWatchdog);
}

static void test_damaged_record_counts_from_zero()
{
    CrashRecord record = {};
    CrashGuard(record).start(ResetCause::kPowerOn);
    CrashGuard(record).start(ResetCause::kCrash);
    record.crashes ^= 0x40;
    TEST_ASSERT_EQUAL_UINT8(1, CrashGuard(record).start(ResetCause::kCrash).crashes);
}

// ---- stall

static void test_stall_after_the_limit()
{
    plc::StallDetector detector(100);
    TEST_ASSERT_FALSE(detector.stalled(0, 5000));  // starts the delay
    TEST_ASSERT_FALSE(detector.stalled(0, 5100));
    TEST_ASSERT_TRUE(detector.stalled(0, 5101));
    TEST_ASSERT_FALSE(detector.stalled(1, 5102));
    TEST_ASSERT_FALSE(detector.stalled(1, 5202));
    TEST_ASSERT_TRUE(detector.stalled(1, 5203));
}

static void test_stall_across_the_clock_wrap()
{
    plc::StallDetector detector(100);
    TEST_ASSERT_FALSE(detector.stalled(7, 0xFFFFFFC0u));
    TEST_ASSERT_FALSE(detector.stalled(7, 36));
    TEST_ASSERT_TRUE(detector.stalled(7, 37));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_new_storage_is_empty);
    RUN_TEST(test_save_keeps_the_program_before);
    RUN_TEST(test_choice_survives_a_restart);
    RUN_TEST(test_revert_goes_back_once);
    RUN_TEST(test_discard_leaves_no_program);
    RUN_TEST(test_power_cut_at_any_write_keeps_a_whole_program);
    RUN_TEST(test_program_not_written_as_given_is_refused);
    RUN_TEST(test_unusable_programs_are_not_saved);
    RUN_TEST(test_damaged_record_is_reported);
    RUN_TEST(test_power_on_forgets_garbage);
    RUN_TEST(test_third_crash_in_a_row_is_too_many);
    RUN_TEST(test_watchdog_counts_like_a_crash);
    RUN_TEST(test_stable_run_and_power_cycle_clear_the_count);
    RUN_TEST(test_wanted_restart_is_no_fault_but_does_not_clear);
    RUN_TEST(test_announced_stall_is_a_watchdog);
    RUN_TEST(test_stall_mark_survives_a_stable_run_written_at_the_same_time);
    RUN_TEST(test_damaged_record_counts_from_zero);
    RUN_TEST(test_stall_after_the_limit);
    RUN_TEST(test_stall_across_the_clock_wrap);
    return UNITY_END();
}
