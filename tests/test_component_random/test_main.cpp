// Random sequences of cycles, service calls, time, requests, loads, component behaviours
// and stretches without service for some components, against a model of the components as
// the cycle and the service see them.
#include <plc/component_host.h>
#include <plc/controller.h>
#include <unity.h>

#include <cstdio>
#include <cstdlib>
#include <list>
#include <memory>
#include <string>
#include <vector>

#include "../common/component_fixture.h"
#include "../common/controller_fixture.h"
#include "../common/random.h"

using sim::Call;
using sim::SimComponent;
using Status = plc::UpdateStatus;

void setUp() {}
void tearDown() {}

namespace {

constexpr int kParts = 3;
constexpr int kCritical = 2;

// kMaybe: asked, then hidden by a silent service; it may still start or be dropped.
enum class Command { kNone, kPending, kActive, kDone, kUnknown, kMaybe };

// One input and one output; command components also have execute, busy and done.
cf::Spec specOf(int index)
{
    cf::Spec spec;
    spec.inputs = {sim::in("IN")};
    spec.outputs = {sim::out("OUT")};
    switch (index) {
        case 0:
            spec.type = "Act";
            spec.command = true;
            spec.periodMs = 7;
            spec.maxCallMs = 5;
            break;
        case 1:
            spec.type = "Sen";
            spec.periodMs = 3;
            spec.updatesWhenStopped = true;
            break;
        default:
            spec.type = "Grd";
            spec.command = true;
            spec.critical = true;
            spec.periodMs = 11;
            spec.maxCallMs = 5;
            spec.commandTimeoutMs = 40;
            spec.updatesWhenStopped = true;
            break;
    }
    return spec;
}

struct Model {
    // service side
    bool prepared = false;
    bool failed = false;
    bool newFailure = false;  // since the latest cycle
    uint32_t failStart = 0, failEnd = 0;
    uint32_t anchor = 0;  // the next update is due one period after this at the latest
    uint32_t seenEpoch = 0;
    bool seenRunning = false;
    bool silent = false;
    uint32_t silentOrders = 0;
    uint32_t served = 0;  // service calls
    // published
    int32_t out = 0, valid = 0, error = 0;
    // A component which was not prepared when the cycle fell silent: its error may also
    // be "no command".
    bool maybeNoCommand = false;
    // cycle side
    bool running = false;
    uint32_t lastEndMs = 0;
    uint32_t epoch = 0;
    bool previousExecute = false;
    int32_t published = 0;
    Command command = Command::kNone;
    bool looked = false;
    uint32_t seenServed = 0, seenAt = 0;  // the latest sign of life seen by the cycle
    bool dead = false;                    // none for too long
};

struct Totals {
    long starts = 0, dones = 0, beginFailures = 0, updateFailures = 0, timeouts = 0,
         silences = 0, criticalFaults = 0, runCycles = 0, dropped = 0, loads = 0, updates = 0,
         recoveredFaults = 0, forgotten = 0, serviceSilences = 0, noCommands = 0,
         lostEdges = 0;
};

struct World {
    FakeClock clock;
    FakeIo io{clock};
    FakeWatchdog watchdog;
    plc::BlockRegistry blocks;
    std::unique_ptr<SimComponent> parts[kParts];
    std::unique_ptr<plc::ComponentHost> host{new plc::ComponentHost(clock)};
    std::unique_ptr<plc::Controller> controller;
    std::vector<uint8_t> bytes;
    Model models[kParts];
    uint32_t muted[kParts] = {};  // steps during which the component is not served
    uint32_t seed;
    long step = 0;
    bool stopAsked = false;  // since the latest cycle

    explicit World(uint32_t seedValue, uint64_t startUs) : seed(seedValue)
    {
        clock.setUs(startUs);
        pb::ProgramBuilder builder;
        for (int i = 0; i < kParts; ++i) {
            const cf::Spec spec = specOf(i);
            parts[i].reset(new SimComponent(clock, spec));
            const std::string name = "c" + std::to_string(i);
            TEST_ASSERT_TRUE(host->add(name.c_str(), *parts[i]));
            builder.blocks.push_back(cf::entryOf(spec, name));
            builder.code.push_back(pb::load(pb::kIW, static_cast<uint16_t>(i)));
            builder.code.push_back(pb::setPin(0, static_cast<uint16_t>(i)));
            if (spec.command) {
                builder.code.push_back(pb::load(pb::kI, static_cast<uint16_t>(i)));
                builder.code.push_back(pb::setPin(1, static_cast<uint16_t>(i)));
            }
        }
        builder.code.push_back(pb::end());
        builder.inputBits = 8;
        builder.inputWords = 4;
        bytes = builder.build().bytes;
        controller.reset(new plc::Controller(clock, io, watchdog, blocks, ct::defaultConfig(),
                                             host.get()));
        TEST_ASSERT_TRUE(controller->load(bytes.data(), bytes.size()).ok());
    }

    void check(bool condition, const char* what, int part, int line)
    {
        if (condition) return;
        char message[200];
        std::snprintf(message, sizeof(message), "%s (component %d, step %ld, seed 0x%08lX)",
                      what, part, step, static_cast<unsigned long>(seed));
        UNITY_TEST_FAIL(static_cast<UNITY_LINE_TYPE>(line), message);
    }
};
#define CHECK(condition, what, part) w.check((condition), (what), (part), __LINE__)

// One task serves all the components: each waits for the calls of the others too.
uint64_t limitMs(const World& w, int index)
{
    uint64_t others = 0;
    for (int i = 0; i < kParts; ++i) {
        if (i != index) others += cf::longestCallMs(w.parts[i]->spec);
    }
    return cf::silenceLimitMs(w.parts[index]->spec, others);
}

void cycle(World& w, Totals& totals)
{
    const plc::State before = w.controller->state();
    const uint32_t now = w.clock.FakeClock::nowMs();
    for (int i = 0; i < kParts; ++i) {
        Model& m = w.models[i];
        if (!m.looked || m.served != m.seenServed) {
            m.looked = true;
            m.seenServed = m.served;
            m.seenAt = now;
            m.dead = false;
        } else if (now - m.seenAt > limitMs(w, i)) {
            if (!m.dead) ++totals.serviceSilences;
            m.dead = true;
        }
        if (m.dead && m.command == Command::kPending) m.command = Command::kMaybe;
    }
    w.controller->scan();
    const plc::State state = w.controller->state();
    const bool running = state == plc::State::kRun;
    if (running) ++totals.runCycles;
    const plc::Memory& memory = w.controller->memory();

    // A failure of a critical component counts if the error is still there, or if it is
    // new since a cycle that ended in RUN, even when the component has recovered.
    Model& guard = w.models[kCritical];
    const bool wasRunning = before == plc::State::kRun;
    if (state == plc::State::kFault && before != plc::State::kFault) {
        CHECK(w.controller->fault().code == plc::FaultCode::kComponentCritical, "fault code",
              -1);
        CHECK(guard.dead || guard.error != 0 || guard.maybeNoCommand ||
                  (wasRunning && guard.newFailure),
              "fault without a failure", kCritical);
        if (!guard.dead && guard.error == 0) ++totals.recoveredFaults;
        ++totals.criticalFaults;
    }
    if (wasRunning && (guard.newFailure || guard.dead)) {
        CHECK(state == (w.stopAsked ? plc::State::kStop : plc::State::kFault),
              "new failure ignored", kCritical);
    }
    const int32_t guardError =
        memory.pins[kCritical][cf::layoutOf(w.parts[kCritical]->spec).error()];
    CHECK(!running || (!guard.dead && guardError == 0), "running with a critical failure",
          kCritical);
    if (!wasRunning && running && guard.newFailure) ++totals.forgotten;
    guard.newFailure = false;
    w.stopAsked = false;

    for (int i = 0; i < kParts; ++i) {
        Model& m = w.models[i];
        const cf::Layout layout = cf::layoutOf(w.parts[i]->spec);
        const int32_t* pins = memory.pins[i];
        CHECK(pins[layout.valid()] == (m.dead ? 0 : m.valid), "valid pin", i);
        const int32_t error = pins[layout.error()];
        CHECK(m.dead ? error == cf::kTimeout
                     : error == m.error || (m.maybeNoCommand && error == cf::kNoCommand),
              "error pin", i);
        CHECK(pins[layout.out(0)] == m.out, "output pin", i);
        int32_t busy = 0;
        if (layout.command) {
            busy = pins[layout.busy()];
            const int32_t done = pins[layout.done()];
            CHECK(!(busy != 0 && done != 0), "busy and done", i);
            if (m.dead) {
                CHECK(busy == 0 && done == 0, "busy or done of a silent component", i);
            } else if (running && m.command != Command::kUnknown &&
                       m.command != Command::kMaybe) {
                const bool expectBusy =
                    m.command == Command::kPending || m.command == Command::kActive;
                CHECK(busy == (expectBusy ? 1 : 0), "busy pin", i);
                CHECK(done == (m.command == Command::kDone ? 1 : 0), "done pin", i);
            }
        }
        if (running) {
            if (layout.command) {
                const bool execute = w.io.inputs.bits[i] != 0;
                const bool previous = m.running && m.previousExecute;
                if (execute && !previous && busy == 0) {
                    if (!m.dead) {
                        m.command = Command::kPending;
                    } else {
                        // Lost; whether the previous done comes back is left free.
                        ++totals.lostEdges;
                        if (m.command == Command::kDone) m.command = Command::kUnknown;
                    }
                }
                m.previousExecute = execute;
            }
            m.published = w.io.inputs.words[i];
            m.lastEndMs = now;
        } else if (m.running) {
            ++m.epoch;
            m.command = Command::kNone;
            m.previousExecute = false;
        }
        m.running = running;
    }
}

void serve(World& w, Totals& totals, int i)
{
    Model& m = w.models[i];
    SimComponent& part = *w.parts[i];
    const cf::Spec& spec = part.spec;
    uint32_t now = w.clock.FakeClock::nowMs();
    if (spec.commandTimeoutMs != 0 && m.running &&
        now - m.lastEndMs == spec.commandTimeoutMs) {
        w.clock.advanceMs(1);  // the exact limit is left free
        now = w.clock.FakeClock::nowMs();
    }
    const bool silent = m.running && spec.commandTimeoutMs != 0 &&
                        now - m.lastEndMs > spec.commandTimeoutMs;
    const bool left = m.epoch != m.seenEpoch;
    const bool wasPrepared = m.prepared;
    // A silence which the service cannot tell from the previous one may be reported again.
    const bool silentAgain = silent && m.silent && m.silentOrders != m.lastEndMs;
    const uint64_t limitUs = (spec.maxCallMs != 0 ? spec.maxCallMs : 100) * 1000u;
    const uint64_t duration = part.updateUs;
    const Status result = part.next.empty() ? part.status : part.next.front();
    const size_t first = part.log.size();

    w.host->service(static_cast<size_t>(i));

    const uint32_t after = w.clock.FakeClock::nowMs();
    int begins = 0, updates = 0;
    int safeBefore = 0, safeAfter = 0;
    const sim::Record* call = nullptr;
    for (size_t k = first; k < part.log.size(); ++k) {
        const sim::Record& record = part.log[k];
        if (record.call == Call::kSafeState) {
            ++(call == nullptr ? safeBefore : safeAfter);
            continue;
        }
        CHECK(call == nullptr, "two calls in one service", i);
        call = &record;
        ++(record.call == Call::kBegin ? begins : updates);
    }

    if (left && wasPrepared) CHECK(safeBefore >= 1, "no safeState after leaving run", i);
    ++m.served;
    if (silent) {
        if (!m.silent) ++totals.silences;
        if (wasPrepared && !m.silent) {
            // A failure, shown to the cycle, but the component stays prepared.
            m.newFailure = true;
            m.error = cf::kNoCommand;
            m.valid = 0;
            m.maybeNoCommand = false;
            ++totals.noCommands;
        }
        if (wasPrepared && !m.silent) CHECK(safeBefore >= 1, "no safeState in silence", i);
        if (m.silent && !left && m.silentOrders == m.lastEndMs) {
            CHECK(safeBefore == 0, "safeState repeated", i);
        }
        m.silentOrders = m.lastEndMs;
    } else if (!left && wasPrepared) {
        CHECK(safeBefore == 0, "unexpected safeState", i);
    }

    // The next update is due from the latest change the service has seen.
    if (left || m.running != m.seenRunning || silent || m.silent) m.anchor = now;
    m.seenEpoch = m.epoch;
    m.seenRunning = m.running;
    m.silent = silent;

    if (left && m.command != Command::kPending && m.command != Command::kMaybe) {
        // The new run starts without a command.
        if (!m.running) m.command = Command::kNone;
    }
    if ((m.command == Command::kPending || m.command == Command::kMaybe) &&
        (!wasPrepared || silent)) {
        m.command = Command::kNone;
        ++totals.dropped;
    }
    if (silent) {
        if (m.command == Command::kActive) m.command = Command::kNone;
        if (m.command == Command::kDone) m.command = Command::kUnknown;
    }

    bool failure = false;
    if (!wasPrepared) {
        CHECK(updates == 0, "update before begin", i);
        const bool may = !m.failed || now - m.failStart >= 1000;
        const bool must = !m.failed || now - m.failEnd >= 1000;
        if (begins != 0) CHECK(may, "begin retried too early", i);
        if (must) CHECK(begins == 1, "begin missing", i);
        if (begins != 0) {
            const bool late = part.beginUs > limitUs;
            m.maybeNoCommand = false;
            if (late || !part.beginOk) {
                failure = true;
                m.error = late ? cf::kTimeout : cf::kBeginFailed;
                ++(late ? totals.timeouts : totals.beginFailures);
                CHECK(safeAfter == 1, "one safeState after a failed begin", i);
            } else {
                m.prepared = true;
                m.error = cf::kNoError;
                m.anchor = after;
                if (!m.running) CHECK(safeAfter >= 1, "prepared while stopped, not at rest", i);
            }
        }
    } else {
        CHECK(begins == 0, "begin of a prepared component", i);
        const bool allowed = (m.running || spec.updatesWhenStopped) && !silent;
        if (updates != 0) CHECK(allowed, "update not allowed", i);
        if (allowed && now - m.anchor >= spec.periodMs) CHECK(updates == 1, "update missing", i);
        if (updates != 0) {
            ++totals.updates;
            m.anchor = after;
            CHECK(call->inputs[0] == (m.running ? m.published : 0), "inputs", i);
            if (call->start) {
                CHECK(m.running && (m.command == Command::kPending ||
                                    m.command == Command::kMaybe),
                      "unexpected start", i);
                m.command = Command::kActive;
                ++totals.starts;
            } else {
                CHECK(m.command != Command::kPending, "command not started", i);
                if (m.command == Command::kMaybe) m.command = Command::kUnknown;
            }
            m.maybeNoCommand = false;
            const bool late = duration > limitUs;
            if (late || result == Status::kError) {
                failure = true;
                m.error = late ? cf::kTimeout : cf::kUpdateFailed;
                ++(late ? totals.timeouts : totals.updateFailures);
                CHECK(safeAfter >= 1, "no safeState after a failure", i);
            } else {
                m.valid = 1;
                m.error = cf::kNoError;
                m.out = part.outputs[0];
                if (m.command == Command::kActive && result == Status::kOk) {
                    m.command = Command::kDone;
                    ++totals.dones;
                }
            }
        }
    }
    if (failure) {
        m.newFailure = true;
        m.prepared = false;
        m.failed = true;
        m.failStart = now;
        m.failEnd = after;
        m.valid = 0;
        m.command = Command::kNone;
    }
    if (silent && (!wasPrepared || (silentAgain && m.error != cf::kNoCommand))) {
        m.maybeNoCommand = true;
    }
}

void changeBehaviour(World& w, Rng& rng)
{
    SimComponent& part = *w.parts[rng.below(kParts)];
    part.beginOk = !rng.percent(20);
    // Some calls exceed a declared maximum, a few the default one.
    part.beginUs = rng.percent(3)   ? 100001 + rng.below(20000)
                   : rng.percent(5) ? 5001 + rng.below(20000)
                                    : rng.below(5001);
    part.updateUs = rng.percent(3)   ? 100001 + rng.below(20000)
                    : rng.percent(5) ? 5001 + rng.below(20000)
                                     : rng.below(2000);
    part.status = rng.percent(40) ? Status::kBusy : Status::kOk;
    if (rng.percent(25)) part.next = {Status::kError};
    part.outputs[0] = static_cast<int32_t>(rng.next());
}

void randomRun(uint32_t seed, uint64_t startUs, long steps, Totals& totals)
{
    Rng rng(seed);
    std::unique_ptr<World> world(new World(seed, startUs));
    World& w = *world;
    for (w.step = 0; w.step < steps; ++w.step) {
        for (uint32_t& left : w.muted) {
            if (left != 0) --left;
        }
        if (rng.below(500) == 0) w.muted[rng.below(kParts)] = 100 + rng.below(400);
        const uint32_t action = rng.below(100);
        if (action < 35) {
            for (int i = 0; i < kParts; ++i) {
                if (rng.percent(30)) w.io.inputs.bits[i] ^= 1;
                w.io.inputs.words[i] = static_cast<int16_t>(rng.next());
            }
            w.clock.advanceMs(rng.below(12));
            cycle(w, totals);
        } else if (action < 75) {
            const int i = static_cast<int>(rng.below(kParts + 1));
            if (i == kParts) {
                w.host->service(kParts + rng.below(100));
            } else if (w.muted[i] == 0) {
                serve(w, totals, i);
            }
        } else if (action < 85) {
            w.clock.advanceMs(rng.percent(5) ? 900 + rng.below(400) : rng.below(20));
        } else if (action < 90) {
            if (w.controller->state() == plc::State::kStop || rng.percent(20)) {
                w.controller->requestRun();
            }
        } else if (action < 91) {
            w.controller->requestStop();
            w.stopAsked = true;
        } else if (action < 94) {
            w.controller->requestAcknowledge();
        } else if (action < 99) {
            changeBehaviour(w, rng);
        } else {
            const plc::State state = w.controller->state();
            const plc::LoadResult result = w.controller->load(w.bytes.data(), w.bytes.size());
            const bool free = state == plc::State::kStop || state == plc::State::kStarting;
            CHECK(result.ok() == free, "load", -1);
            if (result.ok()) ++totals.loads;
        }
        for (int i = 0; i < kParts; ++i) {
            if (w.parts[i]->log.size() > 4000) w.parts[i]->log.clear();
        }
    }

    // Everything healthy again: the plant runs and every command ends.
    for (int i = 0; i < kParts; ++i) {
        SimComponent& part = *w.parts[i];
        part.beginOk = true;
        part.beginUs = part.updateUs = 0;
        part.status = Status::kOk;
        part.next.clear();
        w.io.inputs.bits[i] = 0;
    }
    for (int round = 0; round < 400; ++round) {
        if (w.controller->state() == plc::State::kFault) w.controller->requestAcknowledge();
        if (w.controller->state() == plc::State::kStop) w.controller->requestRun();
        w.clock.advanceMs(10);
        cycle(w, totals);
        for (int i = 0; i < kParts; ++i) serve(w, totals, i);
    }
    CHECK(w.controller->state() == plc::State::kRun, "not running in the end", -1);
    for (int i = 0; i < kParts; ++i) {
        const cf::Layout layout = cf::layoutOf(w.parts[i]->spec);
        CHECK(w.models[i].valid == 1 && w.models[i].error == 0, "not healthy in the end", i);
        if (layout.command) {
            CHECK(w.controller->memory().pins[i][layout.busy()] == 0, "busy in the end", i);
        }
    }
}

void expectCoverage(const Totals& t)
{
    std::printf(
        "run cycles %ld, updates %ld, starts %ld, dones %ld, dropped %ld, failures begin %ld "
        "update %ld timeout %ld, silences %ld, critical faults %ld, loads %ld\n",
        t.runCycles, t.updates, t.starts, t.dones, t.dropped, t.beginFailures,
        t.updateFailures, t.timeouts, t.silences, t.criticalFaults, t.loads);
    // Rare here, so not required: test_component_link covers both on purpose.
    std::printf("recovered failures: faults %ld, forgotten at a new run %ld\n",
                t.recoveredFaults, t.forgotten);
    std::printf("service silences %ld, commands lost to them %ld, no-command failures %ld\n",
                t.serviceSilences, t.lostEdges, t.noCommands);
    TEST_ASSERT_TRUE(t.runCycles > 1000);
    TEST_ASSERT_TRUE(t.updates > 1000);
    TEST_ASSERT_TRUE(t.starts > 100);
    TEST_ASSERT_TRUE(t.dones > 50);
    TEST_ASSERT_TRUE(t.dropped > 10);
    TEST_ASSERT_TRUE(t.beginFailures > 5);
    TEST_ASSERT_TRUE(t.updateFailures > 20);
    TEST_ASSERT_TRUE(t.timeouts > 20);
    TEST_ASSERT_TRUE(t.silences > 20);
    TEST_ASSERT_TRUE(t.criticalFaults > 5);
    TEST_ASSERT_TRUE(t.loads > 10);
    TEST_ASSERT_TRUE(t.serviceSilences > 20);
    TEST_ASSERT_TRUE(t.lostEdges > 5);
    TEST_ASSERT_TRUE(t.noCommands > 20);
}

void many(uint32_t fallback, uint64_t startUs)
{
    const uint32_t seed = testSeed(fallback);
    Totals totals;
    for (uint32_t run = 0; run < 40; ++run) {
        randomRun(seed + run * 7919u, startUs, 8000, totals);
    }
    expectCoverage(totals);
}

}  // namespace

static void test_random_sequences() { many(0xC0520001u, 5000000u); }
static void test_random_sequences_across_the_millisecond_wrap()
{
    many(0xC0520002u, (0x100000000ull - 20000) * 1000u);
}
static void test_random_sequences_across_the_microsecond_wrap()
{
    many(0xC0520003u, 0x100000000ull - 20000000u);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_random_sequences);
    RUN_TEST(test_random_sequences_across_the_millisecond_wrap);
    RUN_TEST(test_random_sequences_across_the_microsecond_wrap);
    return UNITY_END();
}
