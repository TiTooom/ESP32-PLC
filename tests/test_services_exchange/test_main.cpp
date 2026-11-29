// The variables a network service reads and writes while the program runs.
#include <unity.h>

#include <plc/exchange.h>
#include <plc/runner.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <thread>

#include "../common/controller_fixture.h"
#include "../common/fake_storage.h"

namespace {

using Values = plc::ExchangeValues;

// Entries of the directory, in the order of the symbols below. The hidden variable is
// symbol 1 of the program and has none.
enum Entry : uint16_t {
    kEntryInput,     // BOOL I0, read
    kEntryOutput,    // BOOL Q0, written
    kEntryMemory,    // BOOL M0, written
    kEntryInWord,    // INT IW0, read
    kEntryOutWord,   // INT QW0, written
    kEntrySmall,     // INT D0, written
    kEntryLong,      // DINT D1, written
    kEntryReal,      // REAL D2, written
    kEntryTime,      // TIME D3, written
    kEntryCopy,      // DINT D4, read: D1 as the program saw it
    kEntryFlag,      // BOOL D5, written
    kEntries,
};
constexpr uint16_t kHiddenSymbol = 1;

// D4 = D1, M1 = M0, nothing else: what is written stays.
pb::ProgramBuilder program(uint16_t retainedCells = 0)
{
    pb::ProgramBuilder builder = pb::programWith(
        {pb::load(pb::kD, 1), pb::store(pb::kD, 4), pb::load(pb::kM, 0), pb::store(pb::kM, 1),
         pb::end()});
    builder.inputBits = 2;
    builder.outputBits = 2;
    builder.memoryBits = 2;
    builder.inputWords = 1;
    builder.outputWords = 1;
    builder.data = {-7, 100000, pb::realBits(1.5f), 250, 0, 1};
    builder.retainedCells = retainedCells;
    const uint8_t r = pb::kExternalRead;
    const uint8_t w = pb::kExternalWrite;
    builder.symbols = {
        {pb::kI, pb::kBool, r, 0, "input"},   {pb::kM, pb::kBool, pb::kInternal, 1, "hidden"},
        {pb::kQ, pb::kBool, w, 0, "output"},  {pb::kM, pb::kBool, w, 0, "memory"},
        {pb::kIW, pb::kInt, r, 0, "inWord"},  {pb::kQW, pb::kInt, w, 0, "outWord"},
        {pb::kD, pb::kInt, w, 0, "small"},    {pb::kD, pb::kDint, w, 1, "long"},
        {pb::kD, pb::kReal, w, 2, "real"},    {pb::kD, pb::kTime, w, 3, "delay"},
        {pb::kD, pb::kDint, r, 4, "copy"},    {pb::kD, pb::kBool, w, 5, "flag"},
    };
    return builder;
}

// The symbol of the program behind a directory entry.
uint16_t symbolOf(Entry entry) { return static_cast<uint16_t>(entry == 0 ? 0 : entry + 1); }

struct Rig {
    std::unique_ptr<plc::ExchangeDirectory> directory{new plc::ExchangeDirectory};
    std::unique_ptr<plc::Exchange> exchange{new plc::Exchange(*directory)};

    // One cycle as the station does it.
    void scan()
    {
        exchange->beforeScan(ct::bench().plc());
        ct::bench().clock.advanceMs(plc::kExchangePeriodMs);
        ct::bench().scan();
        exchange->afterScan(ct::bench().plc(), ct::bench().clock.nowMs());
    }
    uint32_t crc() { return ct::bench().plc().programCrc(); }
    bool write(Entry entry, int32_t value)
    {
        return exchange->write(crc(), symbolOf(entry), value);
    }
};

std::unique_ptr<Rig> rig;

Rig& boot(const pb::ProgramBuilder& builder = program())
{
    ct::reset();
    rig.reset(new Rig);
    TEST_ASSERT_TRUE(ct::bench().load(builder).ok());
    rig->exchange->enable(true);
    rig->scan();
    return *rig;
}

Rig& run(const pb::ProgramBuilder& builder = program())
{
    Rig& r = boot(builder);
    ct::bench().plc().requestRun();
    r.scan();
    EXPECT_STATE(kRun);
    return r;
}

const Values& values()
{
    const Values* latest = rig->exchange->values();
    TEST_ASSERT_NOT_NULL(latest);
    return *latest;
}

int32_t value(Entry entry) { return values().values[entry]; }

// ---- reading

void test_nothing_is_told_before_the_first_cycle()
{
    ct::reset();
    rig.reset(new Rig);
    rig->exchange->enable(true);
    TEST_ASSERT_NULL(rig->exchange->values());
    TEST_ASSERT_NULL(rig->exchange->directory());
}

void test_without_a_program_the_directory_is_empty()
{
    ct::reset();
    rig.reset(new Rig);
    rig->exchange->enable(true);
    rig->exchange->requestDirectory();
    rig->scan();
    const plc::ExchangeDirectory* found = rig->exchange->directory();
    TEST_ASSERT_NOT_NULL(found);
    TEST_ASSERT_EQUAL_UINT32(0, found->crc);
    TEST_ASSERT_EQUAL_UINT16(0, found->count);
    TEST_ASSERT_EQUAL_UINT32(0, values().crc);
    TEST_ASSERT_EQUAL_UINT16(0, values().count);
}

void test_the_directory_lists_the_variables_open_to_the_outside()
{
    Rig& r = boot();
    TEST_ASSERT_NULL(r.exchange->directory());
    r.exchange->requestDirectory();
    TEST_ASSERT_NULL(r.exchange->directory());
    r.scan();
    const plc::ExchangeDirectory* found = r.exchange->directory();
    TEST_ASSERT_NOT_NULL(found);
    TEST_ASSERT_EQUAL_UINT32(r.crc(), found->crc);
    TEST_ASSERT_EQUAL_UINT16(kEntries, found->count);

    const plc::ExchangeEntry& first = found->entries[kEntryInput];
    TEST_ASSERT_EQUAL_STRING("input", first.name);
    TEST_ASSERT_EQUAL_UINT8(5, first.nameLength);
    TEST_ASSERT_TRUE(first.type == plc::ValueType::kBool);
    TEST_ASSERT_FALSE(first.writable);
    TEST_ASSERT_EQUAL_UINT16(0, first.symbol);

    const plc::ExchangeEntry& real = found->entries[kEntryReal];
    TEST_ASSERT_EQUAL_STRING("real", real.name);
    TEST_ASSERT_TRUE(real.type == plc::ValueType::kReal);
    TEST_ASSERT_TRUE(real.writable);
    TEST_ASSERT_EQUAL_UINT16(symbolOf(kEntryReal), real.symbol);

    for (uint16_t i = 0; i < found->count; ++i) {
        TEST_ASSERT_NOT_EQUAL(kHiddenSymbol, found->entries[i].symbol);
    }
}

void test_texts_are_left_out()
{
    pb::ProgramBuilder builder = program();
    builder.strings = {{8, "abc"}};
    builder.symbols.push_back({pb::kS, pb::kString, pb::kExternalRead, 0, "label"});
    Rig& r = boot(builder);
    r.exchange->requestDirectory();
    r.scan();
    TEST_ASSERT_EQUAL_UINT16(kEntries, r.exchange->directory()->count);
    TEST_ASSERT_EQUAL_UINT16(kEntries, values().count);
}

void test_the_values_of_every_area_are_published()
{
    ct::reset();
    rig.reset(new Rig);
    TEST_ASSERT_TRUE(ct::bench().load(program()).ok());
    rig->exchange->enable(true);
    ct::bench().io.inputs.bits[0] = 1;
    ct::bench().io.inputs.words[0] = -321;
    rig->scan();
    ct::bench().plc().requestRun();
    rig->scan();

    TEST_ASSERT_EQUAL_UINT32(rig->crc(), values().crc);
    TEST_ASSERT_EQUAL_UINT16(kEntries, values().count);
    TEST_ASSERT_TRUE(values().running);
    TEST_ASSERT_EQUAL_INT32(1, value(kEntryInput));
    TEST_ASSERT_EQUAL_INT32(0, value(kEntryOutput));
    TEST_ASSERT_EQUAL_INT32(-321, value(kEntryInWord));
    TEST_ASSERT_EQUAL_INT32(-7, value(kEntrySmall));
    TEST_ASSERT_EQUAL_INT32(100000, value(kEntryLong));
    TEST_ASSERT_EQUAL_INT32(pb::realBits(1.5f), value(kEntryReal));
    TEST_ASSERT_EQUAL_INT32(250, value(kEntryTime));
    TEST_ASSERT_EQUAL_INT32(100000, value(kEntryCopy));
    TEST_ASSERT_EQUAL_INT32(1, value(kEntryFlag));
}

void test_values_come_no_faster_than_the_period()
{
    Rig& r = run();
    const uint32_t number = values().number;
    const uint32_t nowMs = ct::bench().clock.nowMs();
    r.exchange->afterScan(ct::bench().plc(), nowMs + plc::kExchangePeriodMs - 1);
    TEST_ASSERT_EQUAL_UINT32(number, values().number);
    r.exchange->afterScan(ct::bench().plc(), nowMs + plc::kExchangePeriodMs);
    TEST_ASSERT_EQUAL_UINT32(number + 1, values().number);
}

void test_a_change_of_state_or_program_is_told_at_once()
{
    Rig& r = run();
    const uint32_t nowMs = ct::bench().clock.nowMs();
    ct::bench().plc().requestStop();
    ct::bench().scan();
    r.exchange->afterScan(ct::bench().plc(), nowMs + 1);
    TEST_ASSERT_FALSE(values().running);

    pb::ProgramBuilder other = program();
    other.data[0] = 12;
    TEST_ASSERT_TRUE(ct::bench().load(other).ok());
    r.exchange->afterScan(ct::bench().plc(), nowMs + 2);
    TEST_ASSERT_EQUAL_UINT32(r.crc(), values().crc);
    TEST_ASSERT_EQUAL_INT32(12, value(kEntrySmall));
}

void test_a_service_that_is_off_costs_nothing_and_writes_nothing()
{
    Rig& r = run();
    const uint32_t number = values().number;
    TEST_ASSERT_TRUE(r.write(kEntryLong, 5));
    r.exchange->enable(false);
    TEST_ASSERT_FALSE(r.write(kEntryLong, 6));
    r.scan();
    r.scan();
    TEST_ASSERT_EQUAL_INT32(100000, ct::bench().data(1));
    TEST_ASSERT_EQUAL_UINT32(number, values().number);

    r.exchange->enable(true);
    r.scan();
    TEST_ASSERT_EQUAL_INT32(100000, ct::bench().data(1));  // nothing waited
}

// ---- writing

void test_a_write_is_seen_by_the_program_in_the_next_cycle()
{
    Rig& r = run();
    TEST_ASSERT_TRUE(r.write(kEntryLong, 41));
    TEST_ASSERT_TRUE(r.write(kEntryMemory, 1));
    TEST_ASSERT_EQUAL_INT32(100000, ct::bench().data(1));  // between two cycles only
    r.scan();
    TEST_ASSERT_EQUAL_INT32(41, ct::bench().data(4));
    TEST_ASSERT_EQUAL_UINT8(1, ct::bench().memory().memoryBits[1]);
    TEST_ASSERT_EQUAL_INT32(41, value(kEntryCopy));
    TEST_ASSERT_EQUAL_UINT32(0, values().refused);
}

void test_every_writable_area_can_be_written()
{
    Rig& r = run();
    TEST_ASSERT_TRUE(r.write(kEntryOutput, 1));
    TEST_ASSERT_TRUE(r.write(kEntryOutWord, -32768));
    TEST_ASSERT_TRUE(r.write(kEntrySmall, 32767));
    TEST_ASSERT_TRUE(r.write(kEntryReal, pb::realBits(-2.25f)));
    TEST_ASSERT_TRUE(r.write(kEntryTime, 0));
    TEST_ASSERT_TRUE(r.write(kEntryFlag, 0));
    r.scan();
    TEST_ASSERT_EQUAL_UINT8(1, ct::bench().memory().output.bits[0]);
    TEST_ASSERT_EQUAL_UINT8(1, ct::bench().io.outputs.bits[0]);
    TEST_ASSERT_EQUAL_INT16(-32768, ct::bench().memory().output.words[0]);
    TEST_ASSERT_EQUAL_INT32(32767, ct::bench().data(0));
    TEST_ASSERT_EQUAL_INT32(pb::realBits(-2.25f), ct::bench().data(2));
    TEST_ASSERT_EQUAL_INT32(0, ct::bench().data(3));
    TEST_ASSERT_EQUAL_INT32(0, ct::bench().data(5));
    TEST_ASSERT_EQUAL_UINT32(0, values().refused);
}

void test_writes_apply_in_their_order()
{
    Rig& r = run();
    for (int32_t i = 1; i <= 5; ++i) TEST_ASSERT_TRUE(r.write(kEntryLong, i));
    r.scan();
    TEST_ASSERT_EQUAL_INT32(5, ct::bench().data(1));
}

// Writes the value, scans, and expects it to be refused with the memory unchanged.
void expectRefused(uint32_t crc, uint16_t symbol, int32_t bad)
{
    const plc::Memory& memory = ct::bench().memory();
    const uint32_t before = values().refused;
    int32_t data[6];
    std::memcpy(data, memory.data, sizeof(data));
    const uint8_t bit = memory.memoryBits[0];
    const uint8_t input = memory.input.bits[0];
    const uint8_t outputBit = memory.output.bits[0];
    const int16_t outputWord = memory.output.words[0];
    TEST_ASSERT_TRUE(rig->exchange->write(crc, symbol, bad));
    rig->scan();
    TEST_ASSERT_EQUAL_UINT32(before + 1, values().refused);
    TEST_ASSERT_EQUAL_INT32_ARRAY(data, memory.data, 6);
    TEST_ASSERT_EQUAL_UINT8(bit, memory.memoryBits[0]);
    TEST_ASSERT_EQUAL_UINT8(input, memory.input.bits[0]);
    TEST_ASSERT_EQUAL_UINT8(outputBit, memory.output.bits[0]);
    TEST_ASSERT_EQUAL_INT16(outputWord, memory.output.words[0]);
}

void test_a_value_that_does_not_fit_its_type_is_refused()
{
    Rig& r = run();
    const uint32_t crc = r.crc();
    expectRefused(crc, symbolOf(kEntryMemory), 2);
    expectRefused(crc, symbolOf(kEntryMemory), -1);
    expectRefused(crc, symbolOf(kEntryFlag), 256);
    expectRefused(crc, symbolOf(kEntrySmall), 32768);
    expectRefused(crc, symbolOf(kEntrySmall), -32769);
    expectRefused(crc, symbolOf(kEntryOutWord), 40000);
    expectRefused(crc, symbolOf(kEntryTime), -1);
    expectRefused(crc, symbolOf(kEntryReal), pb::realBits(INFINITY));
    expectRefused(crc, symbolOf(kEntryReal), pb::realBits(-INFINITY));
    expectRefused(crc, symbolOf(kEntryReal), pb::realBits(NAN));
    EXPECT_STATE(kRun);
}

void test_only_what_is_open_to_writing_is_written()
{
    Rig& r = run();
    const uint32_t crc = r.crc();
    expectRefused(crc, symbolOf(kEntryInput), 1);
    expectRefused(crc, symbolOf(kEntryInWord), 1);
    expectRefused(crc, symbolOf(kEntryCopy), 1);
    expectRefused(crc, kHiddenSymbol, 1);
    expectRefused(crc, 12, 1);  // past the last symbol
    expectRefused(crc, 0xFFFF, 1);
}

void test_a_write_meant_for_another_program_is_refused()
{
    Rig& r = run();
    expectRefused(r.crc() + 1, symbolOf(kEntryLong), 3);
    expectRefused(0, symbolOf(kEntryLong), 3);
}

void test_a_write_waiting_while_the_program_changes_is_refused()
{
    Rig& r = boot();
    const uint32_t old = r.crc();
    pb::ProgramBuilder other = program();
    other.data[0] = 12;
    TEST_ASSERT_TRUE(r.exchange->write(old, symbolOf(kEntryLong), 3));
    TEST_ASSERT_TRUE(ct::bench().load(other).ok());
    ct::bench().plc().requestRun();
    r.scan();
    r.scan();
    TEST_ASSERT_EQUAL_INT32(100000, ct::bench().data(1));
    TEST_ASSERT_EQUAL_UINT32(1, values().refused);
}

void test_nothing_is_written_out_of_run()
{
    Rig& r = boot();
    expectRefused(r.crc(), symbolOf(kEntryOutput), 1);

    ct::bench().plc().requestRun();
    r.scan();
    EXPECT_STATE(kRun);
    TEST_ASSERT_EQUAL_UINT8(0, ct::bench().io.outputs.bits[0]);

    ct::bench().plc().reportFault(plc::FaultCode::kInternal);
    r.scan();
    EXPECT_STATE(kFault);
    expectRefused(r.crc(), symbolOf(kEntryLong), 3);
}

void test_a_write_waiting_for_the_start_of_a_run_is_refused()
{
    Rig& r = boot();
    TEST_ASSERT_TRUE(r.write(kEntryOutput, 1));
    ct::bench().plc().requestRun();
    r.scan();
    EXPECT_STATE(kRun);
    TEST_ASSERT_EQUAL_UINT8(0, ct::bench().io.outputs.bits[0]);
    TEST_ASSERT_EQUAL_UINT32(1, values().refused);
}

void test_a_full_queue_refuses_at_once()
{
    Rig& r = run();
    for (size_t i = 0; i < plc::kMaxPendingWrites; ++i) {
        TEST_ASSERT_TRUE(r.write(kEntryLong, static_cast<int32_t>(i)));
    }
    TEST_ASSERT_FALSE(r.write(kEntryLong, 999));
    r.scan();
    TEST_ASSERT_EQUAL_INT32(static_cast<int32_t>(plc::kMaxPendingWrites) - 1,
                            ct::bench().data(1));
    TEST_ASSERT_TRUE(r.write(kEntryLong, 7));
    r.scan();
    TEST_ASSERT_EQUAL_INT32(7, ct::bench().data(1));
}

void test_the_queue_goes_round_many_times()
{
    Rig& r = run();
    for (int32_t i = 0; i < 1000; ++i) {
        TEST_ASSERT_TRUE(r.write(kEntryLong, i));
        TEST_ASSERT_TRUE(r.write(kEntrySmall, i % 100));
        r.scan();
        TEST_ASSERT_EQUAL_INT32(i, ct::bench().data(1));
        TEST_ASSERT_EQUAL_INT32(i % 100, ct::bench().data(0));
    }
    TEST_ASSERT_EQUAL_UINT32(0, values().refused);
}

// ---- what became of a write

plc::WriteOutcome outcome(uint32_t ticket) { return plc::outcomeOf(values(), ticket); }

void test_each_write_tells_what_became_of_it()
{
    Rig& r = run();
    uint32_t good = 99;
    uint32_t bad = 99;
    uint32_t other = 99;
    TEST_ASSERT_TRUE(r.exchange->write(r.crc(), symbolOf(kEntryLong), 1, &good));
    TEST_ASSERT_TRUE(r.exchange->write(r.crc(), symbolOf(kEntryMemory), 2, &bad));
    TEST_ASSERT_TRUE(r.exchange->write(r.crc(), symbolOf(kEntrySmall), 3, &other));
    TEST_ASSERT_TRUE(outcome(good) == plc::WriteOutcome::kWaiting);
    TEST_ASSERT_TRUE(outcome(other) == plc::WriteOutcome::kWaiting);
    r.scan();
    TEST_ASSERT_TRUE(outcome(good) == plc::WriteOutcome::kApplied);
    TEST_ASSERT_TRUE(outcome(bad) == plc::WriteOutcome::kRefused);
    TEST_ASSERT_TRUE(outcome(other) == plc::WriteOutcome::kApplied);
}

void test_what_became_of_a_write_is_told_at_once()
{
    Rig& r = run();
    uint32_t ticket = 0;
    TEST_ASSERT_TRUE(r.exchange->write(r.crc(), symbolOf(kEntryLong), 8, &ticket));
    // Well before the next period.
    r.exchange->beforeScan(ct::bench().plc());
    ct::bench().scan();
    r.exchange->afterScan(ct::bench().plc(), ct::bench().clock.nowMs() + 1);
    TEST_ASSERT_TRUE(outcome(ticket) == plc::WriteOutcome::kApplied);
    TEST_ASSERT_EQUAL_INT32(8, value(kEntryCopy));
}

void test_an_old_write_is_no_longer_told()
{
    Rig& r = run();
    uint32_t first = 0;
    TEST_ASSERT_TRUE(r.exchange->write(r.crc(), symbolOf(kEntryMemory), 2, &first));
    r.scan();
    for (size_t i = 0; i + 1 < plc::kMaxPendingWrites; ++i) {
        TEST_ASSERT_TRUE(r.write(kEntryLong, 1));
        r.scan();
    }
    TEST_ASSERT_TRUE(outcome(first) == plc::WriteOutcome::kRefused);
    TEST_ASSERT_TRUE(r.write(kEntryLong, 1));
    r.scan();
    TEST_ASSERT_TRUE(outcome(first) == plc::WriteOutcome::kForgotten);
}

void test_a_write_of_before_the_service_was_turned_off_is_refused()
{
    Rig& r = run();
    uint32_t old = 0;
    TEST_ASSERT_TRUE(r.exchange->write(r.crc(), symbolOf(kEntryLong), 5, &old));
    r.exchange->enable(false);
    r.exchange->enable(true);
    uint32_t fresh = 0;
    TEST_ASSERT_TRUE(r.exchange->write(r.crc(), symbolOf(kEntrySmall), 6, &fresh));
    r.scan();
    TEST_ASSERT_EQUAL_INT32(100000, ct::bench().data(1));
    TEST_ASSERT_EQUAL_INT32(6, ct::bench().data(0));
    TEST_ASSERT_TRUE(outcome(old) == plc::WriteOutcome::kRefused);
    TEST_ASSERT_TRUE(outcome(fresh) == plc::WriteOutcome::kApplied);
    TEST_ASSERT_EQUAL_UINT32(1, values().refused);
}

void test_asking_again_does_not_load_every_cycle()
{
    Rig& r = boot();
    r.exchange->requestDirectory();
    r.scan();
    TEST_ASSERT_NOT_NULL(r.exchange->directory());
    const uint32_t nowMs = ct::bench().clock.nowMs();
    r.exchange->requestDirectory();
    r.exchange->afterScan(ct::bench().plc(), nowMs + plc::kExchangePeriodMs - 1);
    TEST_ASSERT_NULL(r.exchange->directory());
    r.exchange->afterScan(ct::bench().plc(), nowMs + plc::kExchangePeriodMs);
    TEST_ASSERT_NOT_NULL(r.exchange->directory());

    // Another program is told at once.
    pb::ProgramBuilder other = program();
    other.data[0] = 12;
    TEST_ASSERT_TRUE(ct::bench().load(other).ok());
    r.exchange->requestDirectory();
    r.exchange->afterScan(ct::bench().plc(), nowMs + plc::kExchangePeriodMs + 1);
    TEST_ASSERT_NOT_NULL(r.exchange->directory());
    TEST_ASSERT_EQUAL_UINT32(r.crc(), r.exchange->directory()->crc);
}

// ---- in a station

void test_the_station_writes_before_a_cycle_and_publishes_after_it()
{
    FakeClock clock;
    FakeIo io(clock);
    FakeWatchdog watchdog;
    FakeStorage storage;
    plc::BlockRegistry blocks;
    plc::RetainedMemory kept;
    plc::CrashRecord crashes;
    std::memset(&kept, 0, sizeof(kept));
    std::memset(&crashes, 0, sizeof(crashes));
    plc::ProgramStore programs(storage);
    plc::RetainKeeper retain(kept, storage);
    plc::CrashGuard guard(crashes);
    plc::ControllerConfig config;
    config.autoStart = true;
    std::unique_ptr<plc::Controller> controller(
        new plc::Controller(clock, io, watchdog, blocks, config, nullptr, &retain));
    std::unique_ptr<plc::ExchangeDirectory> directory(new plc::ExchangeDirectory);
    std::unique_ptr<plc::Exchange> exchange(new plc::Exchange(*directory));
    plc::Runner runner(*controller, programs, retain, guard, clock, nullptr, nullptr,
                       exchange.get());
    const auto binary = program().build().bytes;
    runner.start(plc::ResetCause::kPowerOn, binary.data(), binary.size());
    exchange->enable(true);
    runner.cycle();
    runner.cycle();
    TEST_ASSERT_TRUE(controller->state() == plc::State::kRun);

    TEST_ASSERT_TRUE(
        exchange->write(controller->programCrc(), symbolOf(kEntryLong), 77));
    clock.advanceMs(plc::kExchangePeriodMs);
    runner.cycle();
    const Values* latest = exchange->values();
    TEST_ASSERT_NOT_NULL(latest);
    TEST_ASSERT_EQUAL_INT32(77, latest->values[kEntryCopy]);
}

void test_a_written_retained_value_survives_a_stop()
{
    FakeClock clock;
    FakeIo io(clock);
    FakeWatchdog watchdog;
    FakeStorage storage;
    plc::BlockRegistry blocks;
    plc::RetainedMemory kept;
    std::memset(&kept, 0, sizeof(kept));
    plc::RetainKeeper retain(kept, storage);
    retain.open();
    std::unique_ptr<plc::Controller> controller(new plc::Controller(
        clock, io, watchdog, blocks, plc::ControllerConfig{}, nullptr, &retain));
    const auto binary = program(2).build().bytes;
    TEST_ASSERT_TRUE(controller->load(binary.data(), binary.size()).ok());
    controller->scan();
    controller->requestRun();
    controller->scan();

    TEST_ASSERT_TRUE(controller->writeSymbol(symbolOf(kEntryLong), 55));
    controller->scan();
    controller->requestStop();
    controller->scan();
    controller->requestRun();
    controller->scan();
    TEST_ASSERT_EQUAL_INT32(55, controller->memory().data[1]);
}

// ---- two tasks

// The scan runs while another thread writes and reads: every set of values seen belongs
// to the program and holds two equal copies, and no write is applied twice or torn.
void test_two_tasks_exchange_without_waiting()
{
    Rig& r = run();
    std::atomic<bool> done{false};
    std::atomic<int> torn{0};
    std::atomic<int32_t> sent{0};
    const uint32_t crc = r.crc();
    plc::Exchange& exchange = *r.exchange;

    std::thread service([&] {
        int32_t next = 1;
        int32_t highest = 0;
        exchange.requestDirectory();
        while (!done.load(std::memory_order_acquire)) {
            if (exchange.write(crc, symbolOf(kEntryLong), next)) {
                sent.store(next, std::memory_order_release);
                ++next;
            }
            const Values* latest = exchange.values();
            if (latest != nullptr) {
                const int32_t seen = latest->values[kEntryLong];
                // The program copies the value in the same cycle it is written.
                if (latest->crc != crc ||
                    (seen != 100000 && seen != latest->values[kEntryCopy])) {
                    torn.fetch_add(1);
                }
                if (seen != 100000) {
                    if (seen < highest || seen > sent.load(std::memory_order_acquire) + 1) {
                        torn.fetch_add(1);
                    }
                    highest = seen;
                }
            }
            const plc::ExchangeDirectory* found = exchange.directory();
            if (found != nullptr) {
                if (found->count != kEntries) torn.fetch_add(1);
                exchange.requestDirectory();
            }
        }
    });

    for (int i = 0; i < 20000; ++i) r.scan();
    done.store(true, std::memory_order_release);
    service.join();
    r.scan();
    r.scan();
    TEST_ASSERT_EQUAL_INT(0, torn.load());
    TEST_ASSERT_EQUAL_INT32(sent.load(), ct::bench().data(1));
    TEST_ASSERT_EQUAL_UINT32(0, values().refused);
}

}  // namespace

void setUp() {}
void tearDown()
{
    rig.reset();
    ct::slot().reset();
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_nothing_is_told_before_the_first_cycle);
    RUN_TEST(test_without_a_program_the_directory_is_empty);
    RUN_TEST(test_the_directory_lists_the_variables_open_to_the_outside);
    RUN_TEST(test_texts_are_left_out);
    RUN_TEST(test_the_values_of_every_area_are_published);
    RUN_TEST(test_values_come_no_faster_than_the_period);
    RUN_TEST(test_a_change_of_state_or_program_is_told_at_once);
    RUN_TEST(test_a_service_that_is_off_costs_nothing_and_writes_nothing);
    RUN_TEST(test_a_write_is_seen_by_the_program_in_the_next_cycle);
    RUN_TEST(test_every_writable_area_can_be_written);
    RUN_TEST(test_writes_apply_in_their_order);
    RUN_TEST(test_a_value_that_does_not_fit_its_type_is_refused);
    RUN_TEST(test_only_what_is_open_to_writing_is_written);
    RUN_TEST(test_a_write_meant_for_another_program_is_refused);
    RUN_TEST(test_a_write_waiting_while_the_program_changes_is_refused);
    RUN_TEST(test_nothing_is_written_out_of_run);
    RUN_TEST(test_a_write_waiting_for_the_start_of_a_run_is_refused);
    RUN_TEST(test_a_full_queue_refuses_at_once);
    RUN_TEST(test_the_queue_goes_round_many_times);
    RUN_TEST(test_each_write_tells_what_became_of_it);
    RUN_TEST(test_what_became_of_a_write_is_told_at_once);
    RUN_TEST(test_an_old_write_is_no_longer_told);
    RUN_TEST(test_a_write_of_before_the_service_was_turned_off_is_refused);
    RUN_TEST(test_asking_again_does_not_load_every_cycle);
    RUN_TEST(test_the_station_writes_before_a_cycle_and_publishes_after_it);
    RUN_TEST(test_a_written_retained_value_survives_a_stop);
    RUN_TEST(test_two_tasks_exchange_without_waiting);
    return UNITY_END();
}
