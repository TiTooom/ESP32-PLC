// The cycle and the service on two threads, with invariants. The main thread runs the
// controller and is the only one that asserts; a worker serves the components.
#include <plc/component_host.h>
#include <plc/controller.h>
#include <unity.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>

#include "../common/component_fixture.h"
#include "../common/controller_fixture.h"
#include "../common/random.h"

void setUp() {}
void tearDown() {}

namespace {

class SharedClock : public plc::Clock {
public:
    uint32_t nowMs() override { return time_.load(); }
    uint32_t nowUs() override { return time_.load() * 1000u; }
    void advanceMs(uint32_t ms) { time_.fetch_add(ms); }

private:
    std::atomic<uint32_t> time_{5000};
};

class Io : public plc::IoDriver {
public:
    plc::InputImage inputs = {};
    plc::OutputImage outputs = {};
    bool readInputs(plc::InputImage& image) override
    {
        image = inputs;
        return true;
    }
    bool writeOutputs(const plc::OutputImage& image) override
    {
        outputs = image;
        return true;
    }
};

class Dog : public plc::Watchdog {
public:
    void feed() override {}
};

// Pins: TAG, CHECK, execute, RAN, SEQ, MIRROR, COUNT, busy, done, valid, error.
constexpr int kTag = 0, kCheck = 1, kExecute = 2, kRan = 3, kSeq = 4, kMirror = 5, kCount = 6,
              kBusy = 7, kDone = 8, kValid = 9, kError = 10;

// CHECK is -TAG - 1 while the program runs, 0 while it does not. Every call numbers its
// outputs; a start copies the tag.
class Echo : public plc::Component {
public:
    // The default maximum call time is huge: the clock is moved by the other thread, so
    // neither the duration of a call nor a pause of the service thread means anything here.
    Echo(uint32_t seed, bool critical, uint32_t failPercent, uint32_t maxCallMs = 0xFFFFFFFFu)
        : rng_(seed), failPercent_(failPercent)
    {
        desc_.type = "Echo";
        desc_.version = 1;
        desc_.pins = pins_;
        desc_.pinCount = 6;
        desc_.periodMs = 1;
        desc_.maxCallMs = maxCallMs;
        desc_.commandTimeoutMs = 0;
        desc_.hasCommand = true;
        desc_.critical = critical;
        desc_.updatesWhenStopped = true;
    }

    const plc::ComponentDescriptor& descriptor() const override { return desc_; }

    bool begin() override
    {
        enter();
        prepared_ = true;
        active_ = false;
        const bool ok = !rng_.percent(failPercent_);
        if (!ok) prepared_ = false;
        leave();
        return ok;
    }

    plc::UpdateStatus update(const int32_t* inputs, int32_t* outputs, bool start) override
    {
        enter();
        if (!prepared_) ++misuse;
        const int32_t tag = inputs[0];
        const int32_t check = inputs[1];
        if (rng_.percent(5)) std::this_thread::yield();
        const bool zero = tag == 0 && check == 0;
        if (!zero && check != -tag - 1) ++torn;
        if (inputs[0] != tag || inputs[1] != check) ++changed;
        if (tag != 0) {
            if (tag < latestTag_) ++older;
            latestTag_ = tag;
            lastRunningUpdate = ++events;
        }
        if (start) {
            ++starts;
            if (zero) ++startsWhileStopped;
            ran_ = tag;
            active_ = true;
            remaining_ = static_cast<int>(rng_.below(4));
        }
        ++sequence_;
        outputs[0] = ran_;
        outputs[1] = sequence_;
        if (rng_.percent(5)) std::this_thread::yield();
        outputs[2] = -sequence_ - 1;
        outputs[3] = starts;
        plc::UpdateStatus result = plc::UpdateStatus::kOk;
        if (rng_.percent(failPercent_)) {
            result = plc::UpdateStatus::kError;
            prepared_ = false;
            active_ = false;
        } else if (active_) {
            if (remaining_ > 0) {
                --remaining_;
                result = plc::UpdateStatus::kBusy;
            } else {
                active_ = false;
            }
        } else if (rng_.percent(30)) {
            result = plc::UpdateStatus::kBusy;
        }
        leave();
        return result;
    }

    void safeState() override
    {
        enter();
        active_ = false;
        lastSafeState = ++events;
        ++safeStates;
        leave();
    }

    // Read by the main thread after the join, or atomic.
    std::atomic<int> overlaps{0};
    int misuse = 0, torn = 0, changed = 0, older = 0, startsWhileStopped = 0, safeStates = 0;
    int32_t starts = 0;
    uint64_t events = 0, lastRunningUpdate = 0, lastSafeState = 0;

private:
    void enter()
    {
        if (inside_.fetch_add(1) != 0) ++overlaps;
    }
    void leave() { inside_.fetch_sub(1); }

    const plc::PinInfo pins_[6] = {sim::in("TAG"),  sim::in("CHECK"),  sim::out("RAN"),
                                   sim::out("SEQ"), sim::out("MIRROR"), sim::out("COUNT")};
    plc::ComponentDescriptor desc_{};
    Rng rng_;
    const uint32_t failPercent_;
    std::atomic<int> inside_{0};
    bool prepared_ = false;
    bool active_ = false;
    int remaining_ = 0;
    int32_t ran_ = 0;
    int32_t sequence_ = 0;
    int32_t latestTag_ = 0;
};

pb::ProgramBuilder program()
{
    namespace op = pb::op;
    pb::ProgramBuilder builder = pb::programWith(
        {pb::load(pb::kIW, 0), pb::setPin(kTag, 0), pb::load(pb::kIW, 0), pb::ins(op::NEG),
         pb::push(1), pb::ins(op::SUB), pb::setPin(kCheck, 0), pb::load(pb::kI, 0),
         pb::setPin(kExecute, 0), pb::end()});
    builder.inputBits = 8;
    builder.inputWords = 1;
    builder.blocks = {{cf::keyOf("Echo"), 1, "echo"}};
    return builder;
}

struct Plant {
    SharedClock clock;
    Io io;
    Dog dog;
    plc::BlockRegistry blocks;
    Echo echo;
    std::unique_ptr<plc::ComponentHost> host{new plc::ComponentHost(clock)};
    std::unique_ptr<plc::Controller> controller;
    std::vector<uint8_t> bytes;
    std::atomic<bool> finish{false};
    std::atomic<bool> pause{false};  // asked to the service thread
    std::atomic<bool> parked{false};  // and done
    std::atomic<uint32_t> passes{0};  // complete serviceAll
    std::thread worker;

    Plant(uint32_t seed, bool critical, uint32_t failPercent,
          uint32_t maxCallMs = 0xFFFFFFFFu)
        : echo(seed, critical, failPercent, maxCallMs)
    {
        TEST_ASSERT_TRUE(host->add("echo", echo));
        controller.reset(new plc::Controller(clock, io, dog, blocks, ct::defaultConfig(),
                                             host.get()));
        bytes = program().build().bytes;
        TEST_ASSERT_TRUE(controller->load(bytes.data(), bytes.size()).ok());
    }

    void startService(uint32_t seed)
    {
        worker = std::thread([this, seed] {
            Rng rng(seed);
            while (!finish.load()) {
                if (pause.load()) {
                    parked.store(true);
                    std::this_thread::yield();
                    continue;
                }
                parked.store(false);
                host->serviceAll();
                passes.fetch_add(1);
                if (rng.percent(60)) std::this_thread::yield();
                if (rng.percent(1)) {
                    for (int i = 0; i < 20; ++i) std::this_thread::yield();
                }
            }
        });
    }
    void join()
    {
        finish.store(true);
        if (worker.joinable()) worker.join();
    }
    ~Plant() { join(); }

    int32_t pin(int number) const { return controller->memory().pins[0][number]; }
};

}  // namespace

// What the program may see of its commands, whatever the interleaving.
struct Seen {
    long cycles = 0, accepted = 0, completed = 0, runs = 0, faults = 0;
    long bothBusyAndDone = 0, tornOutputs = 0, olderOutputs = 0, lostCommand = 0,
         falseDone = 0, ghost = 0, status = 0;
};

static void drive(Plant& plant, Seen& seen, uint32_t seed, long wantedCompleted,
                  long wantedRuns, uint32_t stepMs, bool failures)
{
    Rng rng(seed);
    plc::Controller& plc = *plant.controller;
    bool wasRunning = false;
    bool execute = false;
    bool previousExecute = false;
    bool lastBusy = false;
    bool asked = false;       // a command was accepted in this run
    bool counted = false;     // its completion has been counted
    int32_t countAtAsk = 0;   // starts the program had seen when it asked
    int32_t askedTag = 0;
    int32_t latestSequence = 0;
    int16_t tag = 0;
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(30);

    while ((seen.completed < wantedCompleted || seen.runs < wantedRuns) &&
           std::chrono::steady_clock::now() < limit) {
        ++seen.cycles;
        // Binding again while the service runs.
        if (plc.state() == plc::State::kStop && rng.percent(10)) {
            if (!plc.load(plant.bytes.data(), plant.bytes.size()).ok()) ++seen.status;
        }
        if (wasRunning) {
            if (!execute && rng.percent(35) && tag < 32000) {
                execute = true;
                // Busy cannot come back in a run: this edge is certain to be accepted.
                if (!lastBusy) ++tag;
            } else if (execute && rng.percent(40)) {
                execute = false;
            }
            if (rng.below(150) == 0) plc.requestStop();
        } else if (rng.percent(60)) {
            plc.requestRun();
        }
        if (plc.state() == plc::State::kFault) plc.requestAcknowledge();
        plant.io.inputs.bits[0] = execute ? 1 : 0;
        plant.io.inputs.words[0] = tag;
        plant.clock.advanceMs(stepMs);
        const plc::State before = plc.state();
        plc.scan();

        const bool running = plc.state() == plc::State::kRun;
        const int32_t busy = plant.pin(kBusy);
        const int32_t done = plant.pin(kDone);
        const int32_t sequence = plant.pin(kSeq);
        const int32_t mirror = plant.pin(kMirror);
        if (busy != 0 && done != 0) ++seen.bothBusyAndDone;
        if (!(sequence == 0 && mirror == 0) && mirror != -sequence - 1) ++seen.tornOutputs;
        if (sequence < latestSequence) ++seen.olderOutputs;
        latestSequence = sequence;
        if (plant.pin(kValid) != 0 && plant.pin(kError) != 0) ++seen.status;
        if (done != 0 && plant.pin(kError) != 0) ++seen.status;
        // The pins and the fault come from the same snapshot.
        if (running && plant.echo.descriptor().critical && plant.pin(kError) != 0) ++seen.status;
        if (plc.state() == plc::State::kFault && before == plc::State::kRun) {
            ++seen.faults;
            // The error is still shown: the retry delay (1 s, counted once the failure
            // is published) spans several steps, so a cycle sees it before the recovery.
            if (plc.fault().code != plc::FaultCode::kComponentCritical ||
                plant.pin(kError) == 0) {
                ++seen.status;
            }
        }
        if (!failures && (plant.pin(kError) != 0 || plc.state() == plc::State::kFault)) {
            ++seen.status;
        }

        if (running) {
            if (!wasRunning) {
                ++seen.runs;
                asked = false;
                previousExecute = false;
            }
            if (!asked) {
                if (busy != 0 || done != 0) ++seen.ghost;
            } else {
                if (done != 0 &&
                    (plant.pin(kCount) <= countAtAsk || plant.pin(kRan) != askedTag)) {
                    ++seen.falseDone;
                }
                if (!failures && busy == 0 && done == 0) ++seen.lostCommand;
                if (done != 0 && !counted) {
                    ++seen.completed;
                    counted = true;
                }
            }
            if (execute && !previousExecute && busy == 0) {
                ++seen.accepted;
                asked = true;
                counted = false;
                countAtAsk = plant.pin(kCount);
                askedTag = tag;
            }
            previousExecute = execute;
            lastBusy = busy != 0;
        } else {
            execute = false;
            previousExecute = false;
            lastBusy = false;
        }
        wasRunning = running;
        if (rng.percent(70)) std::this_thread::yield();
    }
}

static void expectInvariants(Plant& plant, const Seen& seen)
{
    // Stop for good, then end the service thread.
    plant.controller->requestStop();
    plant.controller->scan();
    plant.join();
    for (int i = 0; i < 3; ++i) {
        plant.clock.advanceMs(1);
        plant.controller->scan();
        plant.host->serviceAll();
    }
    const Echo& echo = plant.echo;
    std::printf("cycles %ld, runs %ld, accepted %ld, started %ld, completed %ld, faults %ld\n",
                seen.cycles, seen.runs, seen.accepted, static_cast<long>(echo.starts),
                seen.completed, seen.faults);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, echo.overlaps.load(), "two calls at once");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, echo.misuse, "update without begin");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, echo.torn, "torn inputs");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, echo.changed, "inputs changed during a call");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, echo.older, "older inputs after newer ones");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, echo.startsWhileStopped, "start while stopped");
    TEST_ASSERT_TRUE_MESSAGE(echo.starts <= seen.accepted, "more starts than commands");
    TEST_ASSERT_TRUE_MESSAGE(echo.lastSafeState > echo.lastRunningUpdate,
                             "not at rest after the last run");
    TEST_ASSERT_EQUAL_INT32_MESSAGE(0, static_cast<int32_t>(seen.bothBusyAndDone),
                                    "busy and done together");
    TEST_ASSERT_EQUAL_INT32_MESSAGE(0, static_cast<int32_t>(seen.tornOutputs), "torn outputs");
    TEST_ASSERT_EQUAL_INT32_MESSAGE(0, static_cast<int32_t>(seen.olderOutputs),
                                    "older outputs after newer ones");
    TEST_ASSERT_EQUAL_INT32_MESSAGE(0, static_cast<int32_t>(seen.ghost),
                                    "busy or done without a command in this run");
    TEST_ASSERT_EQUAL_INT32_MESSAGE(0, static_cast<int32_t>(seen.falseDone),
                                    "done of another command");
    TEST_ASSERT_EQUAL_INT32_MESSAGE(0, static_cast<int32_t>(seen.lostCommand),
                                    "a command vanished");
    TEST_ASSERT_EQUAL_INT32_MESSAGE(0, static_cast<int32_t>(seen.status),
                                    "inconsistent status or state");
}

static void test_commands_between_two_threads()
{
    const uint32_t seed = testSeed(0xC0510001u);
    Plant plant(seed, false, 0);
    // Prepared before the first run, so that no command is dropped.
    plant.controller->scan();
    plant.host->serviceAll();
    plant.startService(seed ^ 0x1111u);
    Seen seen;
    drive(plant, seen, seed ^ 0x2222u, 2000, 100, 1, false);
    expectInvariants(plant, seen);
    TEST_ASSERT_TRUE_MESSAGE(seen.completed >= 200, "too few commands completed");
    TEST_ASSERT_TRUE_MESSAGE(seen.runs >= 10, "too few runs");
}

static void test_failures_of_a_critical_component_between_two_threads()
{
    const uint32_t seed = testSeed(0xC0510002u);
    Plant plant(seed, true, 2);
    plant.startService(seed ^ 0x1111u);
    Seen seen;
    // Large time steps: a failed component is soon prepared again.
    drive(plant, seen, seed ^ 0x2222u, 500, 50, 100, true);
    expectInvariants(plant, seen);
    TEST_ASSERT_TRUE_MESSAGE(seen.completed >= 50, "too few commands completed");
    TEST_ASSERT_TRUE_MESSAGE(seen.faults >= 5, "too few faults");
}

template <class Condition>
static void await(Condition condition, const char* what)
{
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!condition()) {
        TEST_ASSERT_TRUE_MESSAGE(std::chrono::steady_clock::now() < limit, what);
        std::this_thread::yield();
    }
}

// A service thread which stops is seen by the cycle after the limit, and not before; it is
// forgiven as soon as it serves again.
static void test_a_service_thread_which_stops_and_resumes()
{
    const uint32_t seed = testSeed(0xC0510003u);
    constexpr uint32_t kMaxCall = 100000;
    constexpr uint32_t kLimit = 2 * 1 + kMaxCall + 1000;
    Plant plant(seed, false, 0, kMaxCall);
    plant.startService(seed ^ 0x1111u);
    plc::Controller& plc = *plant.controller;
    const auto onePass = [&plant] {
        const uint32_t before = plant.passes.load();
        await([&] { return plant.passes.load() != before; }, "the service does not run");
    };
    for (int round = 0; round < 50; ++round) {
        for (int i = 0; i < 4; ++i) {
            onePass();
            plant.clock.advanceMs(1);
            plc.scan();
        }
        await(
            [&] {
                plant.clock.advanceMs(1);
                plc.scan();
                return plant.pin(kValid) == 1;
            },
            "never valid");
        TEST_ASSERT_EQUAL_INT32(0, plant.pin(kError));
        plant.pause.store(true);
        await([&] { return plant.parked.load(); }, "the service does not stop");
        // The latest sign of life, given here so that its time is known.
        plant.clock.advanceMs(1);
        plant.host->serviceAll();
        plc.scan();
        const int32_t sequence = plant.pin(kSeq);
        plant.clock.advanceMs(kLimit);
        plc.scan();
        TEST_ASSERT_EQUAL_INT32_MESSAGE(1, plant.pin(kValid), "silent too early");
        plant.clock.advanceMs(1);
        plc.scan();
        TEST_ASSERT_EQUAL_INT32_MESSAGE(0, plant.pin(kValid), "silence not seen");
        TEST_ASSERT_EQUAL_INT32(3, plant.pin(kError));
        TEST_ASSERT_EQUAL_INT32_MESSAGE(sequence, plant.pin(kSeq), "output not kept");
        plant.pause.store(false);
        // Two passes: the second one certainly starts after the pause.
        onePass();
        onePass();
        plc.scan();
        TEST_ASSERT_EQUAL_INT32_MESSAGE(1, plant.pin(kValid), "still silent");
        TEST_ASSERT_EQUAL_INT32(0, plant.pin(kError));
    }
    plant.join();
    TEST_ASSERT_EQUAL_INT(0, plant.echo.overlaps.load());
    TEST_ASSERT_EQUAL_INT(0, plant.echo.misuse);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_commands_between_two_threads);
    RUN_TEST(test_failures_of_a_critical_component_between_two_threads);
    RUN_TEST(test_a_service_thread_which_stops_and_resumes);
    return UNITY_END();
}
