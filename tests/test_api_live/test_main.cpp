// Live values: the list watched, the frames sampled by the scan and read by the web.
#include <plc/live_values.h>
#include <unity.h>

#include <atomic>
#include <memory>
#include <string>
#include <thread>

using plc::Area;
using plc::LiveFrame;
using plc::LiveValues;
using plc::parseWatch;
using plc::WatchItem;

void setUp() {}
void tearDown() {}

static void test_addresses_are_read()
{
    WatchItem items[plc::kMaxWatched];
    TEST_ASSERT_EQUAL(6, parseWatch("  I0 Q255  M3 IW63 QW0 D511 ", items));
    const WatchItem expected[] = {{Area::kI, 0},   {Area::kQ, 255}, {Area::kM, 3},
                                  {Area::kIW, 63}, {Area::kQW, 0},  {Area::kD, 511}};
    for (size_t i = 0; i < 6; ++i) {
        TEST_ASSERT_TRUE(items[i].area == expected[i].area);
        TEST_ASSERT_EQUAL(expected[i].index, items[i].index);
    }
}

static void test_wrong_lists_are_refused()
{
    WatchItem items[plc::kMaxWatched];
    for (const char* text :
         {"", " ", "I", "0", "I256", "Q256", "M256", "IW64", "QW64", "D512", "S0", "i0",
          "I-1", "I1x", "I1,Q2", "I1 X2", "I999999999999", "QQ1", "I 1", "I0\n"}) {
        TEST_ASSERT_EQUAL_MESSAGE(0, parseWatch(text, items), text);
    }
    std::string many;
    for (size_t i = 0; i < plc::kMaxWatched; ++i) many += "M1 ";
    TEST_ASSERT_EQUAL(plc::kMaxWatched, parseWatch(many, items));
    TEST_ASSERT_EQUAL(0, parseWatch(many + "M1", items));
}

struct Fixture {
    std::unique_ptr<plc::Memory> memory{new plc::Memory()};
    LiveValues live;
};

static void test_frames_follow_the_list()
{
    Fixture f;
    f.memory->input.bits[1] = 1;
    f.memory->output.words[2] = -5;
    f.memory->data[7] = INT32_MIN;
    f.memory->memoryBits[4] = 1;
    f.memory->output.bits[3] = 1;
    f.memory->input.words[5] = 99;
    f.live.observe(*f.memory, 0);
    TEST_ASSERT_NULL(f.live.next());
    const WatchItem items[] = {{Area::kI, 1}, {Area::kQW, 2}, {Area::kD, 7},
                               {Area::kM, 4}, {Area::kQ, 3},  {Area::kIW, 5}};
    const uint32_t view = f.live.watch(items, 6);
    TEST_ASSERT_TRUE(view != 0);
    TEST_ASSERT_NULL(f.live.next());
    f.live.observe(*f.memory, 1000);
    const LiveFrame* frame = f.live.next();
    TEST_ASSERT_NOT_NULL(frame);
    TEST_ASSERT_EQUAL(view, frame->view);
    TEST_ASSERT_EQUAL(1000, frame->ms);
    const int32_t expected[] = {1, -5, INT32_MIN, 1, 1, 99};
    TEST_ASSERT_EQUAL(6, frame->count);
    TEST_ASSERT_EQUAL_INT32_ARRAY(expected, frame->values, 6);
    TEST_ASSERT_NULL(f.live.next());  // given once
}

static void test_ten_frames_a_second_at_most()
{
    Fixture f;
    const WatchItem item = {Area::kD, 0};
    f.live.watch(&item, 1);
    int frames = 0;
    for (uint32_t ms = 0; ms < 10000; ms += 10) {
        f.memory->data[0] = static_cast<int32_t>(ms);
        f.live.observe(*f.memory, 0xFFFFF000u + ms);  // across the wrap
        if (f.live.next() != nullptr) ++frames;
    }
    TEST_ASSERT_EQUAL(100, frames);
}

static void test_a_slow_reader_gets_the_latest_frame()
{
    Fixture f;
    const WatchItem item = {Area::kD, 0};
    f.live.watch(&item, 1);
    for (int i = 1; i <= 20; ++i) {
        f.memory->data[0] = i;
        f.live.observe(*f.memory, static_cast<uint32_t>(i) * 100);
    }
    const LiveFrame* frame = f.live.next();
    TEST_ASSERT_NOT_NULL(frame);
    TEST_ASSERT_EQUAL(20, frame->values[0]);
    TEST_ASSERT_NULL(f.live.next());
}

static void test_a_new_view_replaces_the_former()
{
    Fixture f;
    const WatchItem one = {Area::kD, 0};
    const WatchItem two[] = {{Area::kD, 1}, {Area::kD, 2}};
    const uint32_t first = f.live.watch(&one, 1);
    f.live.observe(*f.memory, 0);
    const uint32_t second = f.live.watch(two, 2);
    TEST_ASSERT_TRUE(first != second);
    TEST_ASSERT_NULL(f.live.next());  // the frame of the former view
    f.live.observe(*f.memory, 100);
    TEST_ASSERT_EQUAL(second, f.live.next()->view);
    f.live.stop();
    f.live.observe(*f.memory, 200);
    TEST_ASSERT_NULL(f.live.next());
}

static void test_refused_lists_keep_the_view()
{
    Fixture f;
    const WatchItem good = {Area::kM, 0};
    const WatchItem bad[] = {{Area::kM, plc::kMaxBits}, {Area::kS, 0}};
    const uint32_t view = f.live.watch(&good, 1);
    TEST_ASSERT_EQUAL(0, f.live.watch(&bad[0], 1));
    TEST_ASSERT_EQUAL(0, f.live.watch(&bad[1], 1));
    TEST_ASSERT_EQUAL(0, f.live.watch(&good, 0));
    TEST_ASSERT_EQUAL(0, f.live.watch(nullptr, 1));
    TEST_ASSERT_EQUAL(0, f.live.watch(&good, plc::kMaxWatched + 1));
    f.live.observe(*f.memory, 0);
    TEST_ASSERT_EQUAL(view, f.live.next()->view);
}

// The scan and the web on two threads: a frame is whole and answers the current list.
static void test_two_threads()
{
    Fixture f;
    std::atomic<bool> over{false};
    std::thread scan([&] {
        uint32_t ms = 0;
        while (!over.load()) f.live.observe(*f.memory, ms += plc::kLivePeriodMs);
    });
    for (int i = 0; i < 64; ++i) f.memory->memoryBits[i] = 0;
    int wrong = 0;
    for (int round = 0; round < 3000; ++round) {
        WatchItem items[plc::kMaxWatched];
        const size_t count = 1 + round % plc::kMaxWatched;
        for (size_t i = 0; i < count; ++i) items[i] = {Area::kM, static_cast<uint16_t>(i)};
        const uint32_t view = f.live.watch(items, count);
        for (int tries = 0; tries < 20; ++tries) {
            const LiveFrame* frame = f.live.next();
            if (frame != nullptr && (frame->view != view || frame->count != count)) ++wrong;
        }
    }
    over.store(true);
    scan.join();
    TEST_ASSERT_EQUAL(0, wrong);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_addresses_are_read);
    RUN_TEST(test_wrong_lists_are_refused);
    RUN_TEST(test_frames_follow_the_list);
    RUN_TEST(test_ten_frames_a_second_at_most);
    RUN_TEST(test_a_slow_reader_gets_the_latest_frame);
    RUN_TEST(test_a_new_view_replaces_the_former);
    RUN_TEST(test_refused_lists_keep_the_view);
    RUN_TEST(test_two_threads);
    return UNITY_END();
}
