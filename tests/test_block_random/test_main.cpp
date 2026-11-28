// Random inputs and time steps on all standard blocks, against reference models that keep
// time on 64 bits.
#include <unity.h>

#include <cstdint>
#include <cstdio>

#include "../common/block_fixture.h"
#include "../common/random.h"

void setUp() {}
void tearDown() { bt::slot().reset(); }

namespace {

struct Out {
    int32_t q = 0;
    int32_t value = 0;      // ET or CV
    bool eitherZero = false;  // ET may also be 0 (end of a pulse with IN false)
};

struct Model {
    // timers
    bool running = false;
    bool done = false;
    uint64_t start = 0;
    // edges, counters, latches
    bool previous = false;
    bool armed = false;
    int32_t cv = 0;
    bool q1 = false;

    Out ton(uint64_t now, bool in, int32_t pt)
    {
        const int64_t preset = pt > 0 ? pt : 0;
        if (!in) {
            running = done = false;
            return {};
        }
        if (!running) {
            running = true;
            start = now;
        }
        const int64_t elapsed = static_cast<int64_t>(now - start);
        done = done || elapsed >= preset;
        return {done ? 1 : 0, static_cast<int32_t>(done ? preset : elapsed), false};
    }

    Out tof(uint64_t now, bool in, int32_t pt)
    {
        const int64_t preset = pt > 0 ? pt : 0;
        if (in) {
            armed = true;
            running = done = false;
            return {1, 0, false};
        }
        if (armed) {
            armed = false;
            running = true;
            start = now;
        }
        if (!running) return {};
        const int64_t elapsed = static_cast<int64_t>(now - start);
        done = done || elapsed >= preset;
        return {done ? 0 : 1, static_cast<int32_t>(done ? preset : elapsed), false};
    }

    // True if the current pulse ends at this time.
    bool pulseEnds(uint64_t now, int32_t pt) const
    {
        return running && static_cast<int64_t>(now - start) >= (pt > 0 ? pt : 0);
    }

    Out tp(uint64_t now, bool in, int32_t pt)
    {
        const int32_t preset = pt > 0 ? pt : 0;
        const bool rising = in && !previous;
        previous = in;
        if (!running && rising) {
            running = true;
            done = false;
            start = now;
        }
        if (running) {
            const int64_t elapsed = static_cast<int64_t>(now - start);
            if (elapsed < preset) return {1, static_cast<int32_t>(elapsed), false};
            running = false;
            done = in;
            return {0, preset, !in};
        }
        done = done && in;
        return {0, done ? preset : 0, false};
    }

    bool edge(bool input)
    {
        const bool rising = input && !previous;
        previous = input;
        return rising;
    }

    Out ctu(bool cu, bool reset, int32_t pv)
    {
        const bool rising = edge(cu);
        if (reset) {
            cv = 0;
        } else if (rising && cv < INT32_MAX) {
            ++cv;
        }
        return {cv >= pv ? 1 : 0, cv, false};
    }

    Out ctd(bool cd, bool loadValue, int32_t pv)
    {
        const bool rising = edge(cd);
        if (loadValue) {
            cv = pv;
        } else if (rising && cv > INT32_MIN) {
            --cv;
        }
        return {cv <= 0 ? 1 : 0, cv, false};
    }

    Out rTrig(bool clk) { return {edge(clk) ? 1 : 0, 0, false}; }

    // `previous` starts false, so no falling edge exists before CLK has been true.
    Out fTrig(bool clk)
    {
        const bool falling = !clk && previous;
        previous = clk;
        return {falling ? 1 : 0, 0, false};
    }

    Out sr(bool set, bool reset)
    {
        q1 = set || (!reset && q1);
        return {q1 ? 1 : 0, 0, false};
    }

    Out rs(bool set, bool reset)
    {
        q1 = !reset && (set || q1);
        return {q1 ? 1 : 0, 0, false};
    }
};

int32_t randomPreset(Rng& rng)
{
    switch (rng.below(10)) {
        case 0: return 0;
        case 1: return -static_cast<int32_t>(rng.below(1000)) - 1;
        case 2: return INT32_MIN;
        case 3: return INT32_MAX;
        case 4: return static_cast<int32_t>(rng.next() >> 1);
        case 5: return 1;
        default: return static_cast<int32_t>(rng.below(2000));
    }
}

// Below 2^30, so that no timer sees more than a counter period between two scans.
uint32_t randomStep(Rng& rng)
{
    switch (rng.below(20)) {
        case 0: return 0x3FFFFFFFu;
        case 1: return rng.next() >> 2;
        case 2: return 0;
        case 3: return rng.below(100000);
        default: return rng.below(300);
    }
}

uint64_t randomStart(Rng& rng)
{
    switch (rng.below(4)) {
        case 0: return 0;
        case 1: return 0x100000000ull - rng.below(5000);  // near the wrap
        case 2: return 0x80000000ull - rng.below(5000);
        default: return rng.next();
    }
}

void fail(uint32_t key, int episode, int scan, uint64_t now, int32_t a, int32_t b,
          const Out& expected, int32_t q, int32_t value)
{
    char message[240];
    std::snprintf(message, sizeof(message),
                  "%s episode %d scan %d now=%lu in=%ld,%ld: expected Q=%ld V=%ld, got Q=%ld "
                  "V=%ld",
                  bt::specOf(key).name, episode, scan,
                  static_cast<unsigned long>(static_cast<uint32_t>(now)), static_cast<long>(a),
                  static_cast<long>(b), static_cast<long>(expected.q),
                  static_cast<long>(expected.value), static_cast<long>(q),
                  static_cast<long>(value));
    TEST_FAIL_MESSAGE(message);
}

void runTimer(uint32_t key, uint32_t seed)
{
    Rng rng(seed);
    for (int episode = 0; episode < 600; ++episode) {
        bt::Harness& h = bt::start({key}, __LINE__);
        Model model;
        uint64_t now = randomStart(rng);
        bool in = rng.percent(50);
        int32_t pt = randomPreset(rng);
        bool previousIn = false;
        for (int scan = 0; scan < 300; ++scan) {
            if (scan != 0) {
                now += randomStep(rng);
                // Sometimes land just around the expiry.
                const uint64_t expiry = model.start + static_cast<uint64_t>(pt > 0 ? pt : 0);
                if (model.running && expiry > now && rng.percent(20)) {
                    now = expiry - rng.below(2);
                }
                if (rng.percent(25)) in = !in;
            }
            // PT changes only while it cannot matter to a running delay.
            const bool idle = (key == bt::kTon && !in) || (key == bt::kTof && in) ||
                              (key == bt::kTp && !model.running && !in && !previousIn);
            if (idle && rng.percent(30)) pt = randomPreset(rng);
            // A new edge on the very scan that ends a pulse is left to the engine.
            if (key == bt::kTp && model.pulseEnds(now, pt) && !previousIn) in = false;

            const Out expected = key == bt::kTon   ? model.ton(now, in, pt)
                                 : key == bt::kTof ? model.tof(now, in, pt)
                                                   : model.tp(now, in, pt);
            h.set(0, in ? 1 : 0);
            h.set(1, pt);
            h.scan(static_cast<uint32_t>(now), __LINE__);
            const int32_t q = h.get(2);
            const int32_t et = h.get(3);
            const bool valueOk = et == expected.value || (expected.eitherZero && et == 0);
            if (q != expected.q || !valueOk) {
                fail(key, episode, scan, now, in ? 1 : 0, pt, expected, q, et);
            }
            TEST_ASSERT_TRUE_MESSAGE(et >= 0 && et <= (pt > 0 ? pt : 0), "ET out of 0..PT");
            previousIn = in;
        }
    }
}

void runLogic(uint32_t key, uint32_t seed)
{
    Rng rng(seed);
    const bool counting = key == bt::kCtu || key == bt::kCtd;
    for (int episode = 0; episode < 300; ++episode) {
        bt::Harness& h = bt::start({key}, __LINE__);
        Model model;
        int32_t pv = 3;
        for (int scan = 0; scan < 400; ++scan) {
            const bool a = rng.percent(50);
            const bool b = rng.percent(counting ? 8 : 35);
            if (rng.percent(5)) {
                pv = rng.percent(50) ? static_cast<int32_t>(rng.below(40)) - 10
                                     : (rng.percent(50) ? INT32_MIN + static_cast<int32_t>(rng.below(4))
                                                        : INT32_MAX - static_cast<int32_t>(rng.below(4)));
            }
            Out expected;
            switch (key) {
                case bt::kCtu: expected = model.ctu(a, b, pv); break;
                case bt::kCtd: expected = model.ctd(a, b, pv); break;
                case bt::kRTrig: expected = model.rTrig(a); break;
                case bt::kFTrig: expected = model.fTrig(a); break;
                case bt::kSr: expected = model.sr(a, b); break;
                default: expected = model.rs(a, b); break;
            }
            h.set(0, a ? 1 : 0);
            if (bt::specOf(key).pinCount > 2) h.set(1, b ? 1 : 0);
            if (counting) h.set(2, pv);
            const uint32_t now = rng.next();  // time does not matter to these blocks
            h.scan(now, __LINE__);
            const int qPin = bt::specOf(key).pinCount == 2 ? 1 : (counting ? 3 : 2);
            const int32_t q = h.get(qPin);
            const int32_t value = counting ? h.get(4) : 0;
            if (q != expected.q || value != expected.value) {
                fail(key, episode, scan, now, a ? 1 : 0, b ? 1 : 0, expected, q, value);
            }
        }
    }
}

uint32_t seedFor(uint32_t key) { return testSeed(0x71AE0000u + key); }

}  // namespace

static void test_random_ton() { runTimer(bt::kTon, seedFor(bt::kTon)); }
static void test_random_tof() { runTimer(bt::kTof, seedFor(bt::kTof)); }
static void test_random_tp() { runTimer(bt::kTp, seedFor(bt::kTp)); }
static void test_random_ctu() { runLogic(bt::kCtu, seedFor(bt::kCtu)); }
static void test_random_ctd() { runLogic(bt::kCtd, seedFor(bt::kCtd)); }
static void test_random_r_trig() { runLogic(bt::kRTrig, seedFor(bt::kRTrig)); }
static void test_random_f_trig() { runLogic(bt::kFTrig, seedFor(bt::kFTrig)); }
static void test_random_sr() { runLogic(bt::kSr, seedFor(bt::kSr)); }
static void test_random_rs() { runLogic(bt::kRs, seedFor(bt::kRs)); }

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_random_ton);
    RUN_TEST(test_random_tof);
    RUN_TEST(test_random_tp);
    RUN_TEST(test_random_ctu);
    RUN_TEST(test_random_ctd);
    RUN_TEST(test_random_r_trig);
    RUN_TEST(test_random_f_trig);
    RUN_TEST(test_random_sr);
    RUN_TEST(test_random_rs);
    return UNITY_END();
}
