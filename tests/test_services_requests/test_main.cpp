// Work handed to the scan task: flash writes and program uploads, between two cycles.
#include <plc/account.h>
#include <plc/factory_reset.h>
#include <plc/network_settings.h>
#include <plc/program_upload.h>
#include <plc/relay_storage.h>
#include <plc/runner.h>
#include <plc/scan_mailbox.h>
#include <plc/standard_blocks.h>
#include <unity.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

#include "../common/fake_crypto.h"
#include "../common/fake_ports.h"
#include "../common/fake_storage.h"
#include "../common/program_builder.h"

using plc::State;
using plc::StorageFile;
using plc::UploadResult;
using Bytes = std::vector<uint8_t>;

void setUp() {}
void tearDown() {}

namespace {

// While the caller waits, the test decides what the scan task does.
struct FakePause : plc::Pause {
    FakeClock& clock;
    std::function<void()> during;
    uint32_t pauses = 0;

    explicit FakePause(FakeClock& used) : clock(used) {}
    void pause() override
    {
        ++pauses;
        TEST_ASSERT_TRUE_MESSAGE(pauses < 100000, "a wait without end");
        clock.advanceMs(1);
        if (during) during();
    }
};

struct CountingJob : plc::ScanJob {
    int runs = 0;
    bool sawRun = false;
    bool slow = true;
    bool run(bool running) override
    {
        ++runs;
        sawRun = running;
        return slow;
    }
};

// Writes "tag" to QW0.
Bytes program(int32_t tag)
{
    std::vector<pb::Instruction> code = {pb::push(tag), pb::store(pb::kQW, 0), pb::end()};
    pb::ProgramBuilder builder = pb::programWith(code);
    builder.outputWords = 1;
    return builder.build().bytes;
}

// A station whose scan task runs while another task waits for it.
struct Station {
    FakeClock clock;
    FakeStorage storage;
    FakeIo io{clock};
    FakeWatchdog watchdog;
    plc::RetainedMemory retainedMemory{};
    plc::CrashRecord crashes{};
    plc::BlockRegistry blocks;
    plc::ProgramStore programs{storage};
    plc::RetainKeeper retain{retainedMemory, storage};
    plc::CrashGuard guard{crashes};
    FakePause pause{clock};
    const uint32_t period;
    plc::ScanMailbox mailbox{clock, pause, period == 0 ? 10 : period};
    plc::RelayStorage relay{storage, mailbox};
    std::unique_ptr<plc::Controller> controller;
    std::unique_ptr<plc::Runner> runner;
    plc::ProgramUpload* upload = nullptr;
    std::unique_ptr<plc::ProgramUpload> uploadObject;
    int held = 0;
    uint32_t nextMs = 0;

    // With a period, the scan runs once per period while another task waits.
    explicit Station(uint32_t slow = 0) : period(slow)
    {
        plc::registerStandardBlocks(blocks);
        controller.reset(new plc::Controller(clock, io, watchdog, blocks,
                                             plc::ControllerConfig{}, nullptr, &retain));
        runner.reset(
            new plc::Runner(*controller, programs, retain, guard, clock, &mailbox));
        uploadObject.reset(new plc::ProgramUpload(*controller, programs));
        upload = uploadObject.get();
        runner->start(plc::ResetCause::kPowerOn);
        cycle();
        pause.during = [this] {
            if (period == 0 || clock.nowMs() >= nextMs) {
                cycle();
                nextMs = clock.nowMs() + period;
            }
        };
    }
    void cycle()
    {
        if (runner->cycle()) ++held;
    }
    UploadResult send(const Bytes& bytes)
    {
        upload->set(bytes.data(), bytes.size());
        return mailbox.call(*upload) ? upload->result() : UploadResult::kNoAnswer;
    }
    void run()
    {
        controller->requestRun();
        cycle();
        TEST_ASSERT_TRUE(controller->state() == State::kRun);
    }
    int32_t tag() const { return controller->memory().output.words[0]; }
    // The program that a restart would use.
    Bytes stored()
    {
        Bytes bytes(plc::kMaxProgramSize);
        plc::ProgramStore other(storage);
        other.open();
        bytes.resize(
            other.read(plc::ProgramStore::Which::kActive, bytes.data(), bytes.size()));
        return bytes;
    }
};

}  // namespace

static void assertUpload(UploadResult expected, UploadResult actual)
{
    TEST_ASSERT_EQUAL(static_cast<int>(expected), static_cast<int>(actual));
}

// ---- mailbox

static void test_job_runs_once_in_the_scan()
{
    FakeClock clock;
    FakePause pause(clock);
    plc::ScanMailbox mailbox(clock, pause);
    CountingJob job;
    TEST_ASSERT_FALSE(mailbox.pending());
    TEST_ASSERT_FALSE(mailbox.serve(false));
    bool held = false;
    pause.during = [&] {
        if (mailbox.pending()) held = mailbox.serve(true);
    };
    for (int i = 1; i <= 3; ++i) {
        TEST_ASSERT_TRUE(mailbox.call(job));
        TEST_ASSERT_EQUAL(i, job.runs);
    }
    TEST_ASSERT_TRUE(held);
    TEST_ASSERT_TRUE(job.sawRun);
    TEST_ASSERT_FALSE(mailbox.pending());
}

static void test_job_not_taken_in_time_never_runs()
{
    FakeClock clock;
    FakePause pause(clock);
    plc::ScanMailbox mailbox(clock, pause);
    CountingJob job;
    const uint32_t start = clock.nowMs();
    TEST_ASSERT_FALSE(mailbox.call(job));
    TEST_ASSERT_EQUAL(plc::kScanReplyMs + 2 * 10, clock.nowMs() - start);
    TEST_ASSERT_FALSE(mailbox.pending());
    TEST_ASSERT_FALSE(mailbox.serve(false));
    TEST_ASSERT_EQUAL(0, job.runs);
}

static void test_wait_across_the_wrap_of_the_clock()
{
    FakeClock clock;
    clock.setMs(0xFFFFFFFFull - 100);
    FakePause pause(clock);
    plc::ScanMailbox mailbox(clock, pause);
    CountingJob job;
    TEST_ASSERT_FALSE(mailbox.call(job));
    TEST_ASSERT_EQUAL(plc::kScanReplyMs + 2 * 10, pause.pauses);
}

// A job under way is waited for, however long: its caller owns what it works on.
static void test_two_threads()
{
    struct RealPause : plc::Pause {
        void pause() override { std::this_thread::yield(); }
    } pause;
    FakeClock clock;  // never moves: no job is given up
    plc::ScanMailbox mailbox(clock, pause);
    struct Slow : plc::ScanJob {
        int input = 0;
        int output = 0;
        bool run(bool) override
        {
            if (input % 100 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            output = input * 2;
            return true;
        }
    } job;
    std::atomic<bool> over{false};
    std::thread scan([&] {
        while (!over.load()) mailbox.serve(false);
    });
    int wrong = 0;
    for (int i = 0; i < 2000; ++i) {
        job.input = i;
        if (!mailbox.call(job) || job.output != i * 2) ++wrong;
    }
    over.store(true);
    scan.join();
    TEST_ASSERT_EQUAL(0, wrong);
}

// ---- storage seen by another task

static void test_write_goes_through_the_scan_task()
{
    Station station;
    const uint8_t data[] = {1, 2, 3};
    const uint32_t before = station.storage.writes;
    TEST_ASSERT_TRUE(station.relay.write(StorageFile::kProject, data, sizeof(data)));
    TEST_ASSERT_EQUAL(before + 1, station.storage.writes);
    TEST_ASSERT_TRUE(station.pause.pauses > 0);
    TEST_ASSERT_TRUE(station.held > 0);
    uint8_t read[8] = {};
    TEST_ASSERT_EQUAL(3, station.relay.read(StorageFile::kProject, read, sizeof(read)));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(data, read, 3);
    TEST_ASSERT_TRUE(station.relay.exists(StorageFile::kProject));
    TEST_ASSERT_FALSE(station.relay.exists(StorageFile::kAccount));
}

static void test_no_write_during_a_run()
{
    Station station;
    assertUpload(UploadResult::kDone, station.send(program(7)));
    station.run();
    const uint32_t before = station.storage.writes;
    const int held = station.held;
    const uint8_t data[] = {1};
    TEST_ASSERT_FALSE(station.relay.write(StorageFile::kProject, data, 1));
    TEST_ASSERT_TRUE(station.relay.refusedByRun());
    TEST_ASSERT_EQUAL(before, station.storage.writes);
    TEST_ASSERT_EQUAL(held, station.held);  // the period goes on
    TEST_ASSERT_TRUE(station.controller->state() == State::kRun);
}

static void test_write_failures_are_told()
{
    Station station;
    const uint8_t data[] = {1};
    station.storage.writesLeft = 0;
    TEST_ASSERT_FALSE(station.relay.write(StorageFile::kProject, data, 1));
    TEST_ASSERT_FALSE(station.relay.refusedByRun());
    station.storage.writesLeft = FakeStorage::kNever;
    station.pause.during = nullptr;  // the scan task no longer answers
    TEST_ASSERT_FALSE(station.relay.write(StorageFile::kProject, data, 1));
    TEST_ASSERT_FALSE(station.relay.refusedByRun());
}

static void test_account_and_settings_go_through_the_relay()
{
    Station station;
    FakeCrypto crypto;
    plc::Account account(station.relay, crypto, 2);
    account.load();
    TEST_ASSERT_TRUE(account.create("correct horse") == plc::AuthResult::kDone);
    assertUpload(UploadResult::kDone, station.send(program(7)));
    station.run();
    TEST_ASSERT_TRUE(account.replace("another password") == plc::AuthResult::kWriteFailed);
    TEST_ASSERT_TRUE(plc::saveNetworkSettings(station.relay, plc::NetworkSettings{}) ==
                     plc::SettingsSave::kWriteFailed);
}

// ---- program upload

static void test_uploaded_program_is_loaded_and_kept()
{
    Station station;
    const Bytes bytes = program(7);
    assertUpload(UploadResult::kDone, station.send(bytes));
    TEST_ASSERT_TRUE(station.controller->state() == State::kStop);
    TEST_ASSERT_TRUE(station.stored() == bytes);
    station.run();
    TEST_ASSERT_EQUAL(7, station.tag());
}

static void test_upload_during_a_run_changes_nothing()
{
    Station station;
    assertUpload(UploadResult::kDone, station.send(program(7)));
    station.run();
    const uint32_t writes = station.storage.writes;
    assertUpload(UploadResult::kNotStopped, station.send(program(8)));
    TEST_ASSERT_EQUAL(writes, station.storage.writes);
    TEST_ASSERT_TRUE(station.controller->state() == State::kRun);
    TEST_ASSERT_EQUAL(7, station.tag());
}

static void test_upload_in_fault_waits_for_the_acknowledge()
{
    Station station;
    assertUpload(UploadResult::kDone, station.send(program(7)));
    station.controller->reportFault(plc::FaultCode::kInternal);
    station.cycle();
    assertUpload(UploadResult::kNotStopped, station.send(program(8)));
    station.controller->requestAcknowledge();
    station.cycle();
    assertUpload(UploadResult::kDone, station.send(program(8)));
}

static void test_refused_program_changes_nothing()
{
    Station station;
    assertUpload(UploadResult::kDone, station.send(program(7)));
    Bytes bad = program(8);
    bad[bad.size() / 2] ^= 0x10;
    const uint32_t writes = station.storage.writes;
    assertUpload(UploadResult::kRefused, station.send(bad));
    TEST_ASSERT_TRUE(station.upload->refusal().error != plc::LoadError::kNone);
    assertUpload(UploadResult::kRefused, station.send(Bytes{}));
    assertUpload(UploadResult::kRefused, station.send(Bytes(plc::kMaxProgramSize + 1, 0)));
    TEST_ASSERT_EQUAL(writes, station.storage.writes);
    station.run();
    TEST_ASSERT_EQUAL(7, station.tag());
}

static void test_program_that_cannot_be_kept_is_not_used()
{
    for (uint32_t writes = 0; writes < 2; ++writes) {  // the slot, then the record
        Station station;
        assertUpload(UploadResult::kDone, station.send(program(7)));
        station.storage.writesLeft = writes;
        assertUpload(UploadResult::kWriteFailed, station.send(program(8)));
        TEST_ASSERT_TRUE(station.stored() == program(7));
        station.storage.writesLeft = FakeStorage::kNever;
        station.run();
        TEST_ASSERT_EQUAL(7, station.tag());
    }
}

static void test_first_program_that_cannot_be_kept()
{
    Station station;
    station.storage.writesLeft = 0;
    assertUpload(UploadResult::kWriteFailed, station.send(program(7)));
    TEST_ASSERT_TRUE(station.stored().empty());
}

static void test_unanswered_upload()
{
    Station station;
    station.pause.during = nullptr;
    assertUpload(UploadResult::kNoAnswer, station.send(program(7)));
    station.cycle();
    TEST_ASSERT_TRUE(station.stored().empty());
    TEST_ASSERT_FALSE(station.controller->hasProgram());
}

// ---- reset by button

static void test_reset_stops_the_program_first()
{
    Station station;
    FakeCrypto crypto;
    plc::Account account(station.relay, crypto, 2);
    account.load();
    account.create("correct horse");
    assertUpload(UploadResult::kDone, station.send(program(7)));
    station.run();
    TEST_ASSERT_TRUE(plc::resetFromRun(*station.controller, station.relay, account,
                                       station.clock, station.pause));
    TEST_ASSERT_TRUE(station.controller->state() == State::kStop);
    TEST_ASSERT_TRUE(account.state() == plc::AccountState::kNone);
    TEST_ASSERT_TRUE(station.stored() == program(7));
}

static void test_reset_gives_up_after_a_while()
{
    Station station;
    FakeCrypto crypto;
    plc::Account account(station.relay, crypto, 2);
    account.load();
    account.create("correct horse");
    station.storage.writesLeft = 0;
    const uint32_t writes = station.storage.writes;
    const uint32_t start = station.clock.nowMs();
    TEST_ASSERT_FALSE(plc::resetFromRun(*station.controller, station.relay, account,
                                        station.clock, station.pause));
    TEST_ASSERT_TRUE(station.clock.nowMs() - start >= plc::kResetTimeoutMs);
    TEST_ASSERT_TRUE(station.clock.nowMs() - start <
                     plc::kResetTimeoutMs + 2 * plc::kResetRetryMs);
    // A flash that fails is not hammered.
    const uint32_t longest = plc::kResetTimeoutMs + 4 * 10;  // periods of 10 ms
    TEST_ASSERT_TRUE(station.storage.writes - writes <= longest / plc::kResetRetryMs + 2);
    TEST_ASSERT_TRUE(account.state() == plc::AccountState::kSet);
}

// The slowest scan allowed: a job waits for the end of a whole period.
static void test_a_slow_scan_still_answers()
{
    for (const uint32_t period : {500u, 1000u}) {
        FakeClock clock;
        FakePause pause(clock);
        plc::ScanMailbox mailbox(clock, pause, period);
        CountingJob job;
        uint32_t next = clock.nowMs() + 2 * period;  // a cycle that overruns once
        pause.during = [&] {
            if (clock.nowMs() >= next) {
                mailbox.serve(false);
                next += period;
            }
        };
        for (int i = 1; i <= 3; ++i) {
            TEST_ASSERT_TRUE(mailbox.call(job));
            TEST_ASSERT_EQUAL(i, job.runs);
        }
    }
}

static void test_reset_with_the_slowest_scan()
{
    Station station(1000);
    FakeCrypto crypto;
    plc::Account account(station.relay, crypto, 2);
    account.load();
    account.create("correct horse");
    assertUpload(UploadResult::kDone, station.send(program(7)));
    station.run();
    TEST_ASSERT_TRUE(plc::resetFromRun(*station.controller, station.relay, account,
                                       station.clock, station.pause, 1000));
    TEST_ASSERT_TRUE(account.state() == plc::AccountState::kNone);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_job_runs_once_in_the_scan);
    RUN_TEST(test_job_not_taken_in_time_never_runs);
    RUN_TEST(test_wait_across_the_wrap_of_the_clock);
    RUN_TEST(test_two_threads);
    RUN_TEST(test_write_goes_through_the_scan_task);
    RUN_TEST(test_no_write_during_a_run);
    RUN_TEST(test_write_failures_are_told);
    RUN_TEST(test_account_and_settings_go_through_the_relay);
    RUN_TEST(test_uploaded_program_is_loaded_and_kept);
    RUN_TEST(test_upload_during_a_run_changes_nothing);
    RUN_TEST(test_upload_in_fault_waits_for_the_acknowledge);
    RUN_TEST(test_refused_program_changes_nothing);
    RUN_TEST(test_program_that_cannot_be_kept_is_not_used);
    RUN_TEST(test_first_program_that_cannot_be_kept);
    RUN_TEST(test_unanswered_upload);
    RUN_TEST(test_reset_stops_the_program_first);
    RUN_TEST(test_reset_gives_up_after_a_while);
    RUN_TEST(test_a_slow_scan_still_answers);
    RUN_TEST(test_reset_with_the_slowest_scan);
    return UNITY_END();
}
