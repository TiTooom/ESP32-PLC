// Controller under random requests, I/O failures, durations, clock wraps and loads.
// The first test follows a reference model cycle by cycle; the second one loads mutated
// programs and checks the invariants only.
#include <plc/controller.h>
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <vector>

#include "../common/controller_fixture.h"
#include "../common/random.h"

using ct::bench;
using plc::FaultCode;
using plc::State;
using Bytes = std::vector<uint8_t>;

void setUp() {}
void tearDown() { ct::slot().reset(); }

namespace {

char context[160] = "";

#define CHECK(condition, what)                                  \
    do {                                                        \
        if (!(condition)) failAt((what), __LINE__);             \
    } while (false)

void failAt(const char* what, int line)
{
    char message[320];
    std::snprintf(message, sizeof(message), "%s [%s, state %s, fault %d]", what, context,
                  ct::stateName(bench().state()), static_cast<int>(bench().faultCode()));
    UNITY_TEST_FAIL(static_cast<UNITY_LINE_TYPE>(line), message);
}

struct Requests {
    bool run = false;
    bool stop = false;
    bool acknowledge = false;

    void send() const
    {
        if (acknowledge) bench().plc().requestAcknowledge();
        if (run) bench().plc().requestRun();
        if (stop) bench().plc().requestStop();
    }
};

plc::ControllerConfig randomConfig(Rng& rng)
{
    const uint32_t periods[] = {1, 2, 10, 20, 1000};
    plc::ControllerConfig config = ct::defaultConfig();
    config.periodMs = periods[rng.below(5)];
    config.overrunLimit = static_cast<uint8_t>(1 + rng.below(4));
    config.ioFailureLimit = static_cast<uint8_t>(1 + rng.below(4));
    config.autoStart = rng.percent(50);
    return config;
}

// A time for one part of a cycle: mostly short, sometimes around the limits.
uint32_t randomDuration(Rng& rng, uint32_t period)
{
    switch (rng.below(40)) {
        case 0: return period;
        case 1: return period + 1;
        case 2: return 2 * period;
        case 3: return 2 * period + 1;
        case 4: return rng.below(3 * period);
        default: return rng.percent(60) ? 0 : rng.below(period / 4 + 1);
    }
}

void jumpClock(Rng& rng)
{
    FakeClock& clock = bench().clock;
    if (rng.percent(3)) {
        // Just before the next wrap of the microsecond counter.
        const uint64_t target = (((clock.timeUs >> 32) + 1) << 32) - rng.below(30000);
        if (target > clock.timeUs) clock.timeUs = target;
    } else if (rng.percent(2)) {
        // Just before the next wrap of the millisecond counter.
        const uint64_t wrap = 0x100000000ull * 1000;
        const uint64_t target = ((clock.timeUs / wrap) + 1) * wrap - rng.below(30000);
        if (target > clock.timeUs) clock.timeUs = target;
    } else {
        clock.advanceUs(rng.below(20000));
    }
}

// A binary that must be refused.
Bytes brokenBinary(Rng& rng)
{
    const pb::Binary good = ct::plant(999).build();
    Bytes bytes = good.bytes;
    switch (rng.below(4)) {
        case 0: bytes.resize(rng.below(static_cast<uint32_t>(bytes.size()))); break;
        case 1: bytes[rng.below(static_cast<uint32_t>(bytes.size()))] ^= 0x40; break;
        case 2: bytes.assign(rng.below(2000), rng.byte()); break;
        default: {
            pb::Binary copy = good;
            copy.setU8(pb::Binary::instructionOffset(rng.below(10)), 0xEE);
            copy.fixCrc();
            bytes = copy.bytes;
        }
    }
    return bytes;
}

// Loads from a buffer that is overwritten right after.
plc::LoadResult loadAndScribble(const Bytes& source, Rng& rng)
{
    static Bytes buffer;
    buffer.assign(source.begin(), source.end());
    buffer.push_back(0);  // never a null pointer
    const plc::LoadResult result = bench().plc().load(buffer.data(), source.size());
    std::memset(buffer.data(), rng.byte(), buffer.size());
    return result;
}

struct Model {
    plc::ControllerConfig config;
    State state = State::kStarting;
    FaultCode fault = FaultCode::kNone;
    uint16_t instruction = 0;
    bool loaded = false;
    int32_t tag = 0;
    plc::InputImage inputs = {};  // last successful read
    int readStreak = 0;
    int writeStreak = 0;
    int overrunStreak = 0;
    int32_t runs = 0;  // D0
    int32_t edges = 0;
    bool previousI3 = false;
    plc::ScanStats stats = {};
    bool scansKnown = true;  // false after an automatic start, until the next run
    bool timesKnown = true;  // false once a fault cycle may have written twice
    bool raised = false;     // a fault appeared in this cycle
    bool executed = false;
    uint32_t duration = 0;
    uint32_t faultCount = 0;
    plc::Fault lastFault = {};
    plc::IoStats io = {};
    bool acknowledgePending = false;
    uint32_t acknowledgeNumber = 0;  // faultCount when the pending acknowledge was posted
    int writes = 0;                  // in this cycle
    bool started = false;
    uint32_t lastStartUs = 0;

    void raise(FaultCode code, uint16_t at = 0)
    {
        if (state == State::kFault) return;
        state = State::kFault;
        fault = code;
        instruction = at;
        raised = true;
        ++faultCount;
        lastFault = {code, at};
    }

    void postAcknowledge()
    {
        acknowledgePending = true;
        acknowledgeNumber = faultCount;  // the latest request wins
    }

    // One write call; an acknowledge may be posted from inside it.
    void write(bool fails, bool postsAcknowledge)
    {
        ++writes;
        if (postsAcknowledge) postAcknowledge();
        if (!fails) {
            writeStreak = 0;
            return;
        }
        ++io.writeFailures;
        if (++writeStreak >= config.ioFailureLimit) raise(FaultCode::kOutputFailure);
    }

    void enterRun()
    {
        state = State::kRun;
        runs = edges = 0;
        previousI3 = false;
        overrunStreak = 0;
        stats = {};
        scansKnown = timesKnown = true;
    }

    // Acknowledges posted by the driver during this cycle: ackInRead, and ackInWrite[n]
    // from the write call n.
    plc::OutputImage cycle(const plc::InputImage& field, bool readFails, bool writeFails,
                           uint32_t readUs, uint32_t writeUs, const Requests& requests,
                           uint32_t startUs, bool ackInRead, const bool (&ackInWrite)[2])
    {
        const bool boot = state == State::kStarting;
        raised = executed = false;
        writes = 0;
        const bool hasInterval = started;
        const uint32_t interval = startUs - lastStartUs;
        started = true;
        lastStartUs = startUs;
        if (requests.acknowledge) postAcknowledge();
        if (ackInRead) postAcknowledge();

        // Read.
        bool entered = false;
        if (!readFails) {
            readStreak = 0;
            inputs = field;
        } else {
            ++io.readFailures;
            if (++readStreak >= config.ioFailureLimit) raise(FaultCode::kInputFailure);
        }
        const bool acknowledge = acknowledgePending && acknowledgeNumber == faultCount;
        acknowledgePending = false;

        // Requests.
        if (state == State::kStarting) {
            state = State::kStop;
            if (config.autoStart && loaded && !requests.stop) {
                enterRun();
                entered = true;
            }
        } else if (state == State::kFault) {
            if (acknowledge) {
                state = State::kStop;
                fault = FaultCode::kNone;
                instruction = 0;
                readStreak = writeStreak = 0;
            }
        } else if (state == State::kStop) {
            if (requests.run && !requests.stop && loaded) {
                enterRun();
                entered = true;
            }
        } else if (requests.stop) {
            state = State::kStop;
        }

        // Execution; the first cycle only puts the outputs at rest.
        plc::OutputImage image = config.safeOutputs;
        uint32_t execution = 0;
        if (state == State::kRun && !boot) {
            executed = true;
            ++runs;
            const bool i3 = inputs.bits[3] != 0;
            if (i3 && !previousI3) ++edges;
            previousI3 = i3;
            execution = inputs.words[1] > 0 ? static_cast<uint32_t>(inputs.words[1]) : 0;
            const pb::ProgramBuilder builder = ct::plant(tag);
            if (inputs.bits[1] != 0) {
                raise(FaultCode::kDivisionByZero, ct::indexOf(builder, pb::op::DIV));
            } else if (inputs.bits[2] != 0) {
                raise(FaultCode::kInvalidReal, ct::indexOf(builder, pb::op::FMUL));
            } else {
                image = {};
                image.bits[0] = inputs.bits[0] != 0 ? 1 : 0;
                image.bits[1] = 1;
                image.words[0] = inputs.words[0];
                image.words[1] = static_cast<int16_t>(runs);
                image.words[2] = static_cast<int16_t>(tag);
                image.words[3] = static_cast<int16_t>(edges);
            }
        }

        // Already too late before the write: safe values instead of the program image.
        const uint32_t period = config.periodMs * 1000;
        const uint32_t beforeWrite = readUs + execution;
        const bool timed = state == State::kRun && !boot;
        const bool early = timed && (beforeWrite > 2 * period ||
                                     (beforeWrite > period &&
                                      overrunStreak + 1 >= config.overrunLimit));
        if (early) raise(FaultCode::kScanOverrun);
        const plc::OutputImage first =
            state == State::kRun && executed ? image : config.safeOutputs;
        const bool faultedBeforeWrite = state == State::kFault;

        // Write.
        write(writeFails, ackInWrite[0]);

        // Time.
        duration = beforeWrite + writeUs;
        ++stats.scans;
        if (early) {
            ++stats.overruns;  // raised before the write, still counted
        } else if (state == State::kRun && !boot) {
            if (duration > period) {
                ++stats.overruns;
                if (++overrunStreak >= config.overrunLimit || duration > 2 * period) {
                    raise(FaultCode::kScanOverrun);
                }
            } else {
                overrunStreak = 0;
            }
        }
        stats.lastUs = duration;
        if (stats.scans == 1 || duration < stats.minUs) stats.minUs = duration;
        if (duration > stats.maxUs) stats.maxUs = duration;
        // A fault found by the write or by the timing: a second write, at rest.
        if (state == State::kFault && !faultedBeforeWrite) {
            write(writeFails, ackInWrite[1]);
            timesKnown = false;  // whether the second write is timed is not specified
        }
        // Entering RUN restarts the statistics: that cycle has no interval.
        if (hasInterval && !entered) {
            if (interval > stats.maxIntervalUs) stats.maxIntervalUs = interval;
            if (interval > 2 * period) ++stats.lateScans;
        }
        if (boot && config.autoStart) scansKnown = timesKnown = false;

        return writes == 2 ? config.safeOutputs : first;
    }
};

struct History {
    uint32_t count;
    plc::Fault last;
    plc::IoStats io;

    static History now()
    {
        return {bench().plc().faultCount(), bench().plc().lastFault(), bench().plc().ioStats()};
    }
};

// At most one new fault per cycle, which stays until a later cycle; failures add up.
void checkHistory(const History& before, bool readFails, bool writeFails)
{
    const History after = History::now();
    CHECK(after.count == before.count || after.count == before.count + 1, "fault count");
    if (after.count != before.count) {
        CHECK(bench().state() == State::kFault, "new fault cleared in its own cycle");
    } else {
        CHECK(after.last.code == before.last.code &&
                  after.last.instruction == before.last.instruction,
              "last fault changed without a new fault");
    }
    if (bench().state() == State::kFault) {
        CHECK(after.last.code == bench().faultCode() &&
                  after.last.instruction == bench().plc().fault().instruction,
              "last fault is not the current one");
    }
    CHECK(after.io.readFailures == before.io.readFailures + (readFails ? 1u : 0u),
          "read failure total");
    const uint32_t failed = writeFails ? static_cast<uint32_t>(bench().io.log.size()) : 0u;
    CHECK(after.io.writeFailures == before.io.writeFailures + failed, "write failure total");
}

// What holds after any cycle, whatever the program.
void checkInvariants(State before, FaultCode faultBefore, bool loaded, const Requests& requests,
                     bool ioFailing, uint32_t readsBefore, uint32_t feedsBefore)
{
    const State after = bench().state();
    const plc::Fault fault = bench().plc().fault();
    const FakeIo& io = bench().io;

    CHECK(bench().watchdog.feeds > feedsBefore, "watchdog not fed");
    CHECK(io.reads == readsBefore + 1, "one read per cycle");
    CHECK(!io.log.empty() && io.log.size() <= 2, "one write per cycle, two on a fault");
    CHECK(after != State::kStarting, "back to STARTING");
    CHECK((after == State::kFault) == (fault.code != FaultCode::kNone),
          "fault code and state disagree");
    CHECK(fault.code != FaultCode::kInternal, "internal fault with a validated program");
    if (after != State::kRun) {
        CHECK(ct::sameImage(io.log.back().image, bench().config.safeOutputs),
              "outputs not safe outside RUN");
    }
    // A program can only run from RUN, or from STOP with a run request.
    const bool mayRun = loaded && !requests.stop &&
                        (before == State::kRun || (before == State::kStop && requests.run));
    if (!mayRun) {
        for (const FakeIo::Write& write : io.log) {
            CHECK(ct::sameImage(write.image, bench().config.safeOutputs),
                  "program outputs written outside RUN");
        }
    }
    if (before == State::kFault) {
        CHECK(after == State::kFault || (after == State::kStop && requests.acknowledge),
              "FAULT left without acknowledge");
        // An acknowledge with failing I/O may lead to a new fault at once.
        if (after == State::kFault && !requests.acknowledge) {
            CHECK(fault.code == faultBefore, "first fault replaced");
        }
    }
    if (after == State::kRun) {
        CHECK(loaded, "RUN without a program");
        CHECK(!requests.stop, "RUN despite a stop request");
        CHECK(before == State::kRun || (before == State::kStop && requests.run) ||
                  (before == State::kStarting && bench().config.autoStart),
              "RUN without a request");
        CHECK(io.log.size() == 1, "one write in RUN");
    }
    if (before == State::kRun && after == State::kStop) {
        CHECK(requests.stop, "stopped without a request");
    }
    if (after == State::kFault && before != State::kFault) {
        CHECK(ct::sameImage(io.log.back().image, bench().config.safeOutputs),
              "safe values not written in the fault cycle");
    }
    if (!ioFailing && after != State::kRun) {
        CHECK(ct::sameImage(io.outputs, bench().config.safeOutputs), "physical outputs");
    }
}

}  // namespace

static void test_random_sequences_follow_the_model()
{
    const uint32_t seed = testSeed(0xC0117201u);
    Rng rng(seed);
    int faults[9] = {};

    for (int episode = 0; episode < 600; ++episode) {
        Model model;
        model.config = randomConfig(rng);
        ct::reset(model.config);
        plc::InputImage field = {};
        bool readsBroken = false;
        bool writesBroken = false;
        int32_t nextTag = 1;

        for (int scan = 0; scan < 300; ++scan) {
            std::snprintf(context, sizeof(context), "seed 0x%08lX episode %d cycle %d",
                          static_cast<unsigned long>(seed), episode, scan);

            // Loads, more often when the engine can take them.
            const bool mayLoad = model.state == State::kStarting || model.state == State::kStop;
            if ((scan == 0 && rng.percent(80)) || rng.percent(mayLoad ? 10 : 3)) {
                const bool good = rng.percent(60);
                const plc::LoadResult result = loadAndScribble(
                    good ? ct::plant(nextTag).build().bytes : brokenBinary(rng), rng);
                if (!mayLoad) {
                    CHECK(result.error == plc::LoadError::kBusy, "load accepted or not busy");
                } else if (good) {
                    CHECK(result.ok(), "valid program refused");
                    model.loaded = true;
                    model.tag = nextTag;
                } else {
                    CHECK(!result.ok() && result.error != plc::LoadError::kBusy,
                          "broken program: wrong result");
                }
                ++nextTag;
                CHECK(bench().state() == model.state, "load changed the state");
            }

            // The field.
            field.bits[0] = static_cast<uint8_t>(rng.below(2));
            field.bits[1] = rng.percent(2) ? 1 : 0;
            field.bits[2] = rng.percent(2) ? 1 : 0;
            field.bits[3] = static_cast<uint8_t>(rng.below(2));
            field.bits[rng.below(plc::kMaxBits - 4) + 4] ^= 1;
            field.words[0] = static_cast<int16_t>(rng.next());
            field.words[2 + rng.below(plc::kMaxWords - 2)] = static_cast<int16_t>(rng.next());
            const uint32_t period = model.config.periodMs * 1000;
            const uint32_t execution = randomDuration(rng, period);
            field.words[1] = static_cast<int16_t>(execution > 32767 ? 32767 : execution);

            Requests requests;
            requests.run = rng.percent(model.state == State::kStop ? 30 : 5);
            requests.stop = rng.percent(5);
            requests.acknowledge = rng.percent(model.state == State::kFault ? 25 : 5);

            if (rng.percent(readsBroken ? 30 : 3)) readsBroken = !readsBroken;
            if (rng.percent(writesBroken ? 30 : 3)) writesBroken = !writesBroken;
            const bool readFails = readsBroken || rng.percent(3);
            const bool writeFails = writesBroken || rng.percent(3);
            const bool ackInRead = rng.percent(4);
            const bool ackInWrite[2] = {rng.percent(5), rng.percent(15)};
            uint32_t readUs = randomDuration(rng, period);
            uint32_t writeUs = rng.percent(80) ? 0 : randomDuration(rng, period);
            // Overruns of the first cycle are not specified.
            if (scan == 0) readUs = writeUs = 0;

            bench().io.inputs = field;
            bench().io.failReads = readFails ? 1 : 0;
            bench().io.failWrites = writeFails ? FakeIo::kForever : 0;
            bench().io.readUs = readUs;
            bench().io.writeUs = writeUs;
            jumpClock(rng);

            const State before = bench().state();
            const FaultCode faultBefore = bench().faultCode();
            const uint32_t reads = bench().io.reads;
            const uint32_t feeds = bench().watchdog.feeds;
            const bool acknowledgePosted =
                model.acknowledgePending || requests.acknowledge || ackInRead;
            const plc::OutputImage expected = model.cycle(
                field, readFails, writeFails, readUs, writeUs, requests,
                bench().clock.nowUs(), ackInRead, ackInWrite);
            requests.send();
            int writeCalls = 0;
            bench().io.onRead = [ackInRead] {
                if (ackInRead) bench().plc().requestAcknowledge();
            };
            bench().io.onWrite = [&writeCalls, &ackInWrite] {
                if (writeCalls < 2 && ackInWrite[writeCalls]) bench().plc().requestAcknowledge();
                ++writeCalls;
            };
            const History history = History::now();
            bench().scan();
            bench().io.onRead = nullptr;
            bench().io.onWrite = nullptr;

            CHECK(bench().state() == model.state, "state differs from the model");
            CHECK(bench().faultCode() == model.fault, "fault code differs from the model");
            CHECK(bench().plc().fault().instruction == model.instruction, "fault instruction");
            Requests read = requests;
            read.acknowledge = acknowledgePosted;  // by a request or a driver call
            checkInvariants(before, faultBefore, model.loaded, read, writeFails, reads,
                            feeds);
            checkHistory(history, readFails, writeFails);
            CHECK(bench().plc().faultCount() == model.faultCount, "number of faults");
            CHECK(bench().plc().lastFault().code == model.lastFault.code &&
                      bench().plc().lastFault().instruction == model.lastFault.instruction,
                  "last fault");
            CHECK(bench().plc().ioStats().readFailures == model.io.readFailures &&
                      bench().plc().ioStats().writeFailures == model.io.writeFailures,
                  "I/O totals");
            CHECK(bench().plc().hasProgram() == model.loaded, "hasProgram");
            CHECK(static_cast<int>(bench().io.log.size()) == model.writes, "number of writes");
            CHECK(ct::sameImage(bench().io.log.back().image, expected), "outputs");
            CHECK(std::memcmp(bench().memory().input.bits, model.inputs.bits,
                              sizeof(model.inputs.bits)) == 0 &&
                      std::memcmp(bench().memory().input.words, model.inputs.words,
                                  sizeof(model.inputs.words)) == 0,
                  "input image");
            const plc::ScanStats stats = bench().stats();
            if (model.scansKnown) CHECK(stats.scans == model.stats.scans, "scan count");
            if (model.writes == 1) CHECK(stats.lastUs == model.duration, "last duration");
            CHECK(stats.maxIntervalUs == model.stats.maxIntervalUs, "largest interval");
            CHECK(stats.lateScans == model.stats.lateScans, "late cycles");
            if (model.timesKnown) {
                CHECK(stats.minUs == model.stats.minUs, "minimum duration");
                CHECK(stats.maxUs == model.stats.maxUs, "maximum duration");
                CHECK(stats.overruns == model.stats.overruns, "overrun count");
            }
            if (model.raised) ++faults[static_cast<int>(model.fault)];
        }
    }

    // The sequences must have reached every kind of fault.
    for (FaultCode code : {FaultCode::kScanOverrun, FaultCode::kDivisionByZero,
                           FaultCode::kInvalidReal, FaultCode::kInputFailure,
                           FaultCode::kOutputFailure}) {
        std::printf("fault %d reached %d times\n", static_cast<int>(code),
                    faults[static_cast<int>(code)]);
        TEST_ASSERT_TRUE(faults[static_cast<int>(code)] > 50);
    }
}

static void test_mutated_programs_keep_the_invariants()
{
    const uint32_t seed = testSeed(0xC0117202u);
    Rng rng(seed);
    const pb::Binary good = ct::plant(7).build();
    int accepted = 0;
    int executed = 0;

    for (int episode = 0; episode < 1500; ++episode) {
        ct::reset(randomConfig(rng));
        bool loaded = false;
        for (int scan = 0; scan < 60; ++scan) {
            std::snprintf(context, sizeof(context), "seed 0x%08lX episode %d cycle %d",
                          static_cast<unsigned long>(seed), episode, scan);
            const State state = bench().state();
            if (scan == 0 || rng.percent(20)) {
                pb::Binary mutated = good;
                const uint32_t changes = rng.below(4);
                for (uint32_t i = 0; i < changes; ++i) {
                    const size_t at = pb::header::kSize +
                                      rng.below(static_cast<uint32_t>(good.size()) -
                                                pb::header::kSize);
                    mutated.setU8(at, rng.percent(50)
                                          ? rng.byte()
                                          : static_cast<uint8_t>(mutated.u8(at) ^
                                                                 (1u << rng.below(8))));
                }
                mutated.fixCrc();
                const plc::LoadResult result = loadAndScribble(mutated.bytes, rng);
                const bool busy = state == State::kRun || state == State::kFault;
                CHECK((result.error == plc::LoadError::kBusy) == busy, "kBusy");
                if (result.ok()) {
                    loaded = true;
                    ++accepted;
                }
            }

            for (size_t i = 0; i < 8; ++i) {
                bench().io.inputs.bits[i] = rng.percent(i == 1 || i == 2 ? 3 : 50) ? 1 : 0;
            }
            for (size_t i = 0; i < 4; ++i) {
                bench().io.inputs.words[i] = static_cast<int16_t>(rng.below(3000));
            }
            Requests requests;
            requests.run = rng.percent(30);
            requests.stop = rng.percent(5);
            requests.acknowledge = rng.percent(20);
            const bool readFails = rng.percent(5);
            const bool writeFails = rng.percent(5);
            bench().io.failReads = readFails ? 1 : 0;
            bench().io.failWrites = writeFails ? FakeIo::kForever : 0;
            bench().io.readUs = rng.percent(3) ? rng.below(30000) : rng.below(100);
            jumpClock(rng);

            const State before = bench().state();
            const FaultCode faultBefore = bench().faultCode();
            const uint32_t reads = bench().io.reads;
            const uint32_t feeds = bench().watchdog.feeds;
            requests.send();
            const History history = History::now();
            bench().scan();
            checkInvariants(before, faultBefore, loaded, requests, writeFails, reads, feeds);
            checkHistory(history, readFails, writeFails);
            CHECK(bench().plc().hasProgram() == loaded, "hasProgram");
            if (bench().state() == State::kRun) ++executed;
        }
    }
    std::printf("accepted programs: %d, cycles in RUN: %d\n", accepted, executed);
    TEST_ASSERT_TRUE(accepted > 200);
    TEST_ASSERT_TRUE(executed > 2000);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_random_sequences_follow_the_model);
    RUN_TEST(test_mutated_programs_keep_the_invariants);
    return UNITY_END();
}
