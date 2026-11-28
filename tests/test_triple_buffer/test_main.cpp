// TripleBuffer: one producer, one consumer, latest complete value.
#include <plc/triple_buffer.h>
#include <unity.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <thread>

#include "../common/random.h"

void setUp() {}
void tearDown() {}

// Larger than any atomic access, without initializers.
struct Block {
    static constexpr int kWords = 96;
    uint32_t sequence;
    uint32_t words[kWords];
};

static void fill(Block& block, uint32_t sequence)
{
    block.sequence = sequence;
    for (int i = 0; i < Block::kWords; ++i) {
        block.words[i] = sequence * 2654435761u + static_cast<uint32_t>(i);
    }
}

static bool complete(const Block& block)
{
    if (block.sequence == 0 && block.words[0] == 0) {
        for (uint32_t word : block.words) {
            if (word != 0) return false;
        }
        return true;  // nothing published yet
    }
    for (int i = 0; i < Block::kWords; ++i) {
        if (block.words[i] != block.sequence * 2654435761u + static_cast<uint32_t>(i)) {
            return false;
        }
    }
    return true;
}

static void test_value_is_zero_before_any_publication()
{
    using Buffer = plc::TripleBuffer<Block>;
    alignas(Buffer) static unsigned char storage[sizeof(Buffer)];
    std::memset(storage, 0xAA, sizeof(storage));
    Buffer* buffer = new (storage) Buffer;  // no value-initialization
    for (int i = 0; i < 5; ++i) {
        const Block& value = buffer->read();
        TEST_ASSERT_EQUAL_UINT32(0, value.sequence);
        for (uint32_t word : value.words) TEST_ASSERT_EQUAL_UINT32(0, word);
    }
    // Writing without publishing changes nothing.
    fill(buffer->writeSlot(), 7);
    TEST_ASSERT_EQUAL_UINT32(0, buffer->read().sequence);
    buffer->~Buffer();
}

static void test_scalar_starts_at_zero()
{
    plc::TripleBuffer<int32_t> buffer;
    TEST_ASSERT_EQUAL_INT32(0, buffer.read());
}

static void test_published_value_is_read()
{
    plc::TripleBuffer<int32_t> buffer;
    for (int32_t i = 1; i <= 10; ++i) {
        buffer.writeSlot() = i;
        buffer.publish();
        TEST_ASSERT_EQUAL_INT32(i, buffer.read());
    }
}

// Reading again without a new publication never goes back to an older value.
static void test_reading_again_keeps_the_latest()
{
    plc::TripleBuffer<int32_t> buffer;
    buffer.writeSlot() = 1;
    buffer.publish();
    TEST_ASSERT_EQUAL_INT32(1, buffer.read());
    buffer.writeSlot() = 2;
    buffer.publish();
    for (int i = 0; i < 7; ++i) TEST_ASSERT_EQUAL_INT32(2, buffer.read());
}

static void test_only_the_latest_of_several_publications_is_read()
{
    plc::TripleBuffer<int32_t> buffer;
    for (int32_t count = 1; count <= 6; ++count) {
        for (int32_t i = 0; i < count; ++i) {
            buffer.writeSlot() = count * 100 + i;
            buffer.publish();
        }
        TEST_ASSERT_EQUAL_INT32(count * 100 + count - 1, buffer.read());
        TEST_ASSERT_EQUAL_INT32(count * 100 + count - 1, buffer.read());
    }
}

static void test_unpublished_write_is_invisible()
{
    plc::TripleBuffer<int32_t> buffer;
    buffer.writeSlot() = 5;
    buffer.publish();
    buffer.writeSlot() = 99;
    TEST_ASSERT_EQUAL_INT32(5, buffer.read());
    buffer.writeSlot() = 98;
    TEST_ASSERT_EQUAL_INT32(5, buffer.read());
    buffer.publish();
    TEST_ASSERT_EQUAL_INT32(98, buffer.read());
}

// Between two publications the producer keeps one slot.
static void test_write_slot_is_stable_until_publication()
{
    plc::TripleBuffer<Block> buffer;
    for (uint32_t i = 1; i <= 8; ++i) {
        Block* first = &buffer.writeSlot();
        first->sequence = i;
        buffer.read();
        TEST_ASSERT_EQUAL_PTR(first, &buffer.writeSlot());
        buffer.writeSlot().words[0] = i + 1000;
        buffer.publish();
        TEST_ASSERT_EQUAL_UINT32(i, buffer.read().sequence);
        TEST_ASSERT_EQUAL_UINT32(i + 1000, buffer.read().words[0]);
    }
}

// The value returned by read stays unchanged until the next read, whatever the producer
// does meanwhile.
static void test_read_value_is_not_overwritten()
{
    plc::TripleBuffer<Block> buffer;
    uint32_t sequence = 0;
    for (int round = 0; round < 20; ++round) {
        fill(buffer.writeSlot(), ++sequence);
        buffer.publish();
        const Block& held = buffer.read();
        const uint32_t expected = held.sequence;
        TEST_ASSERT_EQUAL_UINT32(sequence, expected);
        for (int i = 0; i < 1 + round % 5; ++i) {
            TEST_ASSERT_TRUE_MESSAGE(&buffer.writeSlot() != &held,
                                     "the producer was given the slot being read");
            fill(buffer.writeSlot(), ++sequence);
            TEST_ASSERT_EQUAL_UINT32(expected, held.sequence);
            buffer.publish();
            TEST_ASSERT_EQUAL_UINT32(expected, held.sequence);
            TEST_ASSERT_TRUE(complete(held));
        }
    }
}

static void test_random_sequences_against_a_model()
{
    Rng rng(testSeed(0x7B1F0001u));
    plc::TripleBuffer<Block> buffer;
    uint32_t written = 0;    // content of the write slot, 0 if not written since publish
    uint32_t published = 0;  // latest publication
    uint32_t sequence = 0;
    const Block* held = nullptr;
    uint32_t heldValue = 0;
    for (int step = 0; step < 200000; ++step) {
        switch (rng.below(3)) {
            case 0:
                written = ++sequence;
                fill(buffer.writeSlot(), written);
                break;
            case 1:
                if (written == 0) break;  // a slot is written entirely before publication
                buffer.publish();
                published = written;
                written = 0;
                break;
            default:
                held = &buffer.read();
                heldValue = published;
                break;
        }
        if (held != nullptr) {
            TEST_ASSERT_EQUAL_UINT32(heldValue, held->sequence);
        }
    }
    TEST_ASSERT_TRUE(complete(buffer.read()));
    TEST_ASSERT_EQUAL_UINT32(published, buffer.read().sequence);
}

static void test_large_type()
{
    struct Large {
        uint8_t bytes[4096];
    };
    std::unique_ptr<plc::TripleBuffer<Large>> buffer(new plc::TripleBuffer<Large>);
    std::memset(buffer->writeSlot().bytes, 3, sizeof(Large));
    buffer->publish();
    const Large& value = buffer->read();
    TEST_ASSERT_EQUAL_UINT8(3, value.bytes[0]);
    TEST_ASSERT_EQUAL_UINT8(3, value.bytes[4095]);
}

// A producer and a consumer at full speed: no torn value, never an older value after a
// newer one, and the last publication is seen in the end.
static void twoThreads(uint32_t seed, uint32_t producerPause, uint32_t consumerPause)
{
    static std::unique_ptr<plc::TripleBuffer<Block>> buffer;
    buffer.reset(new plc::TripleBuffer<Block>);
    constexpr uint32_t kPublications = 150000;

    std::atomic<bool> started{false};
    std::atomic<bool> finished{false};
    std::thread producer([&] {
        Rng rng(seed);
        while (!started.load()) std::this_thread::yield();
        for (uint32_t sequence = 1; sequence <= kPublications; ++sequence) {
            Block& slot = buffer->writeSlot();
            slot.sequence = sequence;
            const bool slow = rng.below(4096) == 0;
            for (int i = 0; i < Block::kWords; ++i) {
                slot.words[i] = sequence * 2654435761u + static_cast<uint32_t>(i);
                if (slow && i == Block::kWords / 2) std::this_thread::yield();
            }
            buffer->publish();
            for (volatile uint32_t spin = 0; spin < producerPause; spin = spin + 1) {
            }
            if (rng.below(1024) == 0) std::this_thread::yield();
        }
        finished.store(true);
    });

    Rng rng(seed ^ 0x5555AAAAu);
    uint32_t latest = 0;
    uint32_t torn = 0;
    uint32_t older = 0;
    uint32_t changedWhileHeld = 0;
    uint32_t distinct = 0;
    started.store(true);
    bool last = false;
    while (!last) {
        last = finished.load();  // one more read after the end
        const Block& value = buffer->read();
        const uint32_t sequence = value.sequence;
        if (!complete(value)) ++torn;
        if (sequence < latest) ++older;
        if (sequence != latest) ++distinct;
        latest = sequence;
        for (volatile uint32_t spin = 0; spin < consumerPause; spin = spin + 1) {
        }
        if (rng.below(512) == 0) std::this_thread::yield();
        if (value.sequence != sequence || !complete(value)) ++changedWhileHeld;
    }
    producer.join();

    std::printf("consumer saw %lu distinct values\n", static_cast<unsigned long>(distinct));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, torn, "torn values");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, older, "an older value after a newer one");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, changedWhileHeld, "a value changed while held");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(kPublications, latest, "the last value was lost");
    TEST_ASSERT_GREATER_THAN_UINT32_MESSAGE(10, distinct, "the threads did not overlap");
}

static void test_two_threads_same_speed()
{
    twoThreads(testSeed(0x7B1F0002u), 0, 0);
}
static void test_two_threads_fast_producer() { twoThreads(testSeed(0x7B1F0003u), 0, 400); }
static void test_two_threads_fast_consumer() { twoThreads(testSeed(0x7B1F0004u), 400, 0); }

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_value_is_zero_before_any_publication);
    RUN_TEST(test_scalar_starts_at_zero);
    RUN_TEST(test_published_value_is_read);
    RUN_TEST(test_reading_again_keeps_the_latest);
    RUN_TEST(test_only_the_latest_of_several_publications_is_read);
    RUN_TEST(test_unpublished_write_is_invisible);
    RUN_TEST(test_write_slot_is_stable_until_publication);
    RUN_TEST(test_read_value_is_not_overwritten);
    RUN_TEST(test_random_sequences_against_a_model);
    RUN_TEST(test_large_type);
    RUN_TEST(test_two_threads_same_speed);
    RUN_TEST(test_two_threads_fast_producer);
    RUN_TEST(test_two_threads_fast_consumer);
    return UNITY_END();
}
