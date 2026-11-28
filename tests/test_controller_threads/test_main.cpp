// Controller: requestRun, requestStop and requestAcknowledge called from other threads
// while the cycle runs. Everything else stays on the main thread, which is also the only
// one that asserts: a failed assertion must not skip a join.
#include <plc/controller.h>
#include <unity.h>

#include <atomic>
#include <cstdio>
#include <thread>

#include "../common/controller_fixture.h"

using ct::bench;

void setUp() { ct::reset(); }
void tearDown() { ct::slot().reset(); }

static void fromAnotherThread(void (plc::Controller::*request)())
{
    std::thread worker([request] { (bench().plc().*request)(); });
    worker.join();
}

static void test_requests_from_another_thread()
{
    ct::bootPlant(__LINE__);
    fromAnotherThread(&plc::Controller::requestRun);
    bench().scan();
    EXPECT_STATE(kRun);
    fromAnotherThread(&plc::Controller::requestStop);
    bench().scan();
    EXPECT_STATE(kStop);
    ct::startRun(__LINE__);
    ct::provokeDivisionFault(__LINE__);
    fromAnotherThread(&plc::Controller::requestAcknowledge);
    bench().scan();
    EXPECT_STATE(kStop);
}

// The state matches what the cycle just wrote.
static bool consistent()
{
    if (bench().faultCode() != plc::FaultCode::kNone || bench().io.log.size() != 1) {
        return false;
    }
    if (bench().state() == plc::State::kRun) return bench().io.log[0].image.words[2] == 1;
    return bench().state() == plc::State::kStop &&
           ct::sameImage(bench().io.log[0].image, bench().config.safeOutputs);
}

// A worker sends one request at a random moment of the cycling; once it is sent, one more
// cycle must have taken it into account.
static void test_no_request_is_lost()
{
    constexpr int kRounds = 4000;
    ct::bootPlant(__LINE__);

    std::atomic<int> asked{0};
    std::atomic<int> sent{0};
    std::thread worker([&asked, &sent] {
        for (int round = 1; round <= kRounds; ++round) {
            while (asked.load(std::memory_order_acquire) < round) std::this_thread::yield();
            // Shift the request within the cycle.
            for (volatile int spin = 0; spin < (round * 37) % 500; spin = spin + 1) {
            }
            if (round % 2 != 0) {
                bench().plc().requestRun();
            } else {
                bench().plc().requestStop();
            }
            sent.store(round, std::memory_order_release);
        }
    });

    int lost = 0;
    int inconsistent = 0;
    int firstLost = 0;
    for (int round = 1; round <= kRounds; ++round) {
        asked.store(round, std::memory_order_release);
        while (sent.load(std::memory_order_acquire) < round) {
            bench().scan();
            if (!consistent()) ++inconsistent;
            std::this_thread::yield();
        }
        bench().scan();
        if (!consistent()) ++inconsistent;
        const plc::State expected = round % 2 != 0 ? plc::State::kRun : plc::State::kStop;
        if (bench().state() != expected) {
            if (lost == 0) firstLost = round;
            ++lost;
        }
    }
    worker.join();

    char message[96];
    std::snprintf(message, sizeof(message), "%d requests lost, first in round %d", lost,
                  firstLost);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, lost, message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, inconsistent, "state and outputs disagreed");
}

static void test_concurrent_requests()
{
    ct::bootPlant(__LINE__);
    std::atomic<bool> finish{false};
    const auto spam = [&finish](void (plc::Controller::*request)(), int pause) {
        while (!finish.load()) {
            (bench().plc().*request)();
            for (volatile int spin = 0; spin < pause; spin = spin + 1) {
            }
            std::this_thread::yield();
        }
    };
    std::thread run(spam, &plc::Controller::requestRun, 50);
    std::thread stop(spam, &plc::Controller::requestStop, 900);
    std::thread acknowledge(spam, &plc::Controller::requestAcknowledge, 300);

    int inconsistent = 0;
    for (int i = 0; i < 100000; ++i) {
        bench().scan();
        if (!consistent()) ++inconsistent;
    }
    finish.store(true);
    run.join();
    stop.join();
    acknowledge.join();

    TEST_ASSERT_EQUAL_INT(0, inconsistent);
    bench().scan();  // takes what is still pending
    bench().plc().requestStop();
    bench().scan();
    EXPECT_STATE(kStop);
    bench().scans(3);
    EXPECT_STATE(kStop);
}

// An acknowledge from another thread, before and after a fault.
static void test_acknowledge_from_another_thread_applies_to_one_fault()
{
    ct::bootRun(__LINE__);
    for (uint32_t round = 1; round <= 200; ++round) {
        fromAnotherThread(&plc::Controller::requestAcknowledge);  // before the fault
        ct::provokeDivisionFault(__LINE__);
        bench().scan();
        EXPECT_FAULT(kDivisionByZero);
        fromAnotherThread(&plc::Controller::requestAcknowledge);
        bench().scan();
        EXPECT_STATE(kStop);
        TEST_ASSERT_EQUAL_UINT32(round, bench().plc().faultCount());
        ct::startRun(__LINE__);
    }
}

// Faults appear while another thread acknowledges without pause. An execution fault is
// never cleared by the cycle that raises it, and every fault gets cleared.
static void test_concurrent_acknowledges_and_faults()
{
    ct::bootRun(__LINE__);
    std::atomic<bool> finish{false};
    std::thread worker([&finish] {
        while (!finish.load()) {
            bench().plc().requestAcknowledge();
            for (volatile int spin = 0; spin < 200; spin = spin + 1) {
            }
            std::this_thread::yield();
        }
    });

    constexpr uint32_t kFaults = 3000;
    int clearedAtOnce = 0;
    int stuck = 0;
    int wrongState = 0;
    for (uint32_t round = 1; round <= kFaults && stuck == 0; ++round) {
        bench().io.inputs.bits[1] = 1;
        bench().scan();
        bench().io.inputs.bits[1] = 0;
        if (bench().state() != plc::State::kFault) ++clearedAtOnce;
        for (int i = 0; bench().state() == plc::State::kFault; ++i) {
            if (i == 1000000) {
                ++stuck;
                break;
            }
            std::this_thread::yield();
            bench().scan();
        }
        bench().plc().requestRun();
        bench().scan();
        if (bench().state() != plc::State::kRun || bench().plc().faultCount() != round) {
            ++wrongState;
        }
    }
    finish.store(true);
    worker.join();

    TEST_ASSERT_EQUAL_INT(0, clearedAtOnce);
    TEST_ASSERT_EQUAL_INT(0, stuck);
    TEST_ASSERT_EQUAL_INT(0, wrongState);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_requests_from_another_thread);
    RUN_TEST(test_no_request_is_lost);
    RUN_TEST(test_concurrent_requests);
    RUN_TEST(test_acknowledge_from_another_thread_applies_to_one_fault);
    RUN_TEST(test_concurrent_acknowledges_and_faults);
    return UNITY_END();
}
