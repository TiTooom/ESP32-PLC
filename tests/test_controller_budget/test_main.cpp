// Controller: a program whose worst-case duration exceeds its share of the period is
// refused.
#include <plc/controller.h>
#include <plc/program.h>
#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "../common/controller_fixture.h"

using ct::bench;

constexpr uint32_t kEndCycles = 140;
constexpr uint32_t kBigCall = 65535;
constexpr uint32_t kLargest = 3999u * kBigCall + kEndCycles;

static void nothing(void*, int32_t*, uint32_t) {}
static plc::BlockType bigType = {0x300, 1, "BIG", nullptr, 0, 0, &nothing, 65535};
static plc::BlockType restType = {0x301, 1, "REST", nullptr, 0, 0, &nothing, 1};

void setUp() {}
void tearDown() { ct::slot().reset(); }

static plc::ControllerConfig budget(uint32_t periodMs, uint16_t cpuMhz, uint8_t percent)
{
    plc::ControllerConfig config = ct::defaultConfig();
    config.periodMs = periodMs;
    config.cpuMhz = cpuMhz;
    config.maxLoadPercent = percent;
    return config;
}

static void start(const plc::ControllerConfig& config)
{
    ct::reset(config);
    TEST_ASSERT_TRUE(bench().blocks.add(bigType));
    TEST_ASSERT_TRUE(bench().blocks.add(restType));
}

// A program of exactly `cycles` worst-case cycles (more than 140).
static pb::ProgramBuilder costing(uint32_t cycles)
{
    const uint32_t calls = cycles - kEndCycles;
    const uint32_t rest = calls % kBigCall;
    restType.costCycles = static_cast<uint16_t>(rest);
    pb::ProgramBuilder builder;
    builder.code.assign(calls / kBigCall, pb::call(0));
    if (rest != 0) builder.code.push_back(pb::call(1));
    builder.code.push_back(pb::end());
    builder.blocks = {{bigType.typeKey, 1, ""}, {restType.typeKey, 1, ""}};
    return builder;
}

// Writes the tag to QW2 and 1 to Q1.
static pb::ProgramBuilder tagProgram(int32_t tag)
{
    pb::ProgramBuilder builder = pb::programWith(
        {pb::push(1), pb::store(pb::kQ, 1), pb::push(tag), pb::store(pb::kQW, 2), pb::end()});
    builder.outputBits = 8;
    builder.outputWords = 4;
    return builder;
}
constexpr uint32_t kTagCycles = 3 * 140 + 2 * 210;

static void expectAccepted(uint32_t cycles, uint32_t us, int line)
{
    const plc::LoadResult result = bench().load(costing(cycles));
    char message[128];
    std::snprintf(message, sizeof(message), "%lu cycles refused: %s",
                  static_cast<unsigned long>(cycles), plc::toString(result.error));
    UNITY_TEST_ASSERT(result.ok(), static_cast<UNITY_LINE_TYPE>(line), message);
    UNITY_TEST_ASSERT_EQUAL_UINT32(us, bench().plc().worstCaseUs(),
                                   static_cast<UNITY_LINE_TYPE>(line), "worstCaseUs");
    UNITY_TEST_ASSERT(bench().plc().hasProgram(), static_cast<UNITY_LINE_TYPE>(line),
                      "hasProgram");
}

static void expectRefused(uint32_t cycles, int line)
{
    const plc::LoadResult result = bench().load(costing(cycles));
    char message[128];
    std::snprintf(message, sizeof(message), "%lu cycles: expected kTooSlow, got %s at %lu",
                  static_cast<unsigned long>(cycles), plc::toString(result.error),
                  static_cast<unsigned long>(result.position));
    UNITY_TEST_ASSERT(result.error == plc::LoadError::kTooSlow,
                      static_cast<UNITY_LINE_TYPE>(line), message);
    UNITY_TEST_ASSERT(!result.ok(), static_cast<UNITY_LINE_TYPE>(line), message);
    UNITY_TEST_ASSERT_EQUAL_UINT32(0, result.position, static_cast<UNITY_LINE_TYPE>(line),
                                   "position");
}

#define EXPECT_ACCEPTED_CYCLES(cycles, us) expectAccepted((cycles), (us), __LINE__)
#define EXPECT_REFUSED_CYCLES(cycles) expectRefused((cycles), __LINE__)

// `largest` cycles are accepted and one more is refused.
static void checkBoundary(const plc::ControllerConfig& config, uint32_t largest, uint32_t us,
                          int line)
{
    start(config);
    expectAccepted(largest, us, line);
    expectRefused(largest + 1, line);
}

static void test_helper_builds_the_asked_cost()
{
    start(budget(10, 1, 0));
    for (uint32_t cycles : {141u, 500u, 65675u, 65676u, 1200239u}) {
        const pb::Binary binary = costing(cycles).build();
        static plc::Program program;
        TEST_ASSERT_TRUE(program.load(binary.bytes.data(), binary.size(), bench().blocks).ok());
        TEST_ASSERT_EQUAL_UINT32(cycles, program.worstCaseCycles());
    }
}

static void test_default_budget()
{
    const plc::ControllerConfig config;
    TEST_ASSERT_EQUAL_UINT16(240, config.cpuMhz);
    TEST_ASSERT_EQUAL_UINT8(50, config.maxLoadPercent);
    // 10 ms, 240 MHz, 50 %: 5000 us. The division by the frequency rounds down.
    checkBoundary(ct::defaultConfig(), 5000 * 240 + 239, 5000, __LINE__);
}

static void test_exact_limit()
{
    checkBoundary(budget(1, 1, 50), 500, 500, __LINE__);
    checkBoundary(budget(1, 1, 100), 1000, 1000, __LINE__);
    checkBoundary(budget(1, 1, 99), 990, 990, __LINE__);
    checkBoundary(budget(3, 1, 33), 990, 990, __LINE__);
    checkBoundary(budget(1000, 1, 1), 10000, 10000, __LINE__);
    checkBoundary(budget(1000, 1, 100), 1000000, 1000000, __LINE__);
    checkBoundary(budget(1, 240, 1), 10 * 240 + 239, 10, __LINE__);
    checkBoundary(budget(1, 160, 50), 500 * 160 + 159, 500, __LINE__);
    checkBoundary(budget(2, 80, 25), 500 * 80 + 79, 500, __LINE__);
}

static void test_period_is_bounded_before_the_limit()
{
    checkBoundary(budget(0, 1, 50), 500, 500, __LINE__);
    checkBoundary(budget(5000, 1, 50), 500000, 500000, __LINE__);
    checkBoundary(budget(0xFFFFFFFFu, 1, 1), 10000, 10000, __LINE__);
}

static void test_percent_above_100()
{
    for (uint8_t percent : {101, 200, 255}) {
        checkBoundary(budget(1, 1, percent), 1000, 1000, __LINE__);
    }
}

static void test_percent_0_means_no_limit()
{
    start(budget(1, 1, 0));
    EXPECT_ACCEPTED_CYCLES(1001, 1001);
    EXPECT_ACCEPTED_CYCLES(kLargest, kLargest);
}

static void test_frequency_0_counts_as_1()
{
    checkBoundary(budget(1, 0, 50), 500, 500, __LINE__);
    start(budget(1, 0, 0));
    EXPECT_ACCEPTED_CYCLES(100000, 100000);
}

// The limit times the frequency does not fit in 32 bits.
static void test_high_frequency_and_long_period()
{
    for (uint16_t mhz : {4295, 8590, 65535}) {
        start(budget(1000, mhz, 100));
        EXPECT_ACCEPTED_CYCLES(100000, 100000u / mhz);
        EXPECT_ACCEPTED_CYCLES(kLargest, kLargest / mhz);
    }
}

static void test_the_largest_program_is_too_slow_by_default()
{
    start(ct::defaultConfig());
    EXPECT_REFUSED_CYCLES(kLargest);
}

// ---- worstCaseUs

static void test_worst_case_us_of_the_current_program()
{
    start(ct::defaultConfig());
    TEST_ASSERT_EQUAL_UINT32(0, bench().plc().worstCaseUs());
    TEST_ASSERT_TRUE(bench().load(pb::minimalProgram()).ok());
    TEST_ASSERT_EQUAL_UINT32(0, bench().plc().worstCaseUs());  // 140 / 240
    EXPECT_ACCEPTED_CYCLES(479, 1);
    EXPECT_ACCEPTED_CYCLES(480, 2);
    EXPECT_ACCEPTED_CYCLES(240000, 1000);
    TEST_ASSERT_TRUE(bench().load(tagProgram(1)).ok());
    TEST_ASSERT_EQUAL_UINT32(kTagCycles / 240, bench().plc().worstCaseUs());
    bench().scan();
    ct::startRun(__LINE__);
    TEST_ASSERT_EQUAL_UINT32(kTagCycles / 240, bench().plc().worstCaseUs());
}

// ---- a refusal changes nothing

static void test_refusal_without_a_program()
{
    start(budget(1, 1, 50));
    EXPECT_REFUSED_CYCLES(501);
    TEST_ASSERT_FALSE(bench().plc().hasProgram());
    TEST_ASSERT_EQUAL_UINT32(0, bench().plc().worstCaseUs());
    bench().scan();
    bench().plc().requestRun();
    bench().scans(2);
    EXPECT_STATE(kStop);
    EXPECT_NO_FAULT();
}

static void test_refusal_keeps_the_current_program()
{
    start(budget(1, 1, 100));  // 1000 cycles
    bench().scan();
    for (int32_t tag = 1; tag <= 4; ++tag) {
        TEST_ASSERT_TRUE(bench().load(tagProgram(tag)).ok());
        bench().io.inputs.words[0] = 55;
        bench().scan();
        EXPECT_REFUSED_CYCLES(1001);
        EXPECT_REFUSED_CYCLES(100000);
        TEST_ASSERT_TRUE(bench().plc().hasProgram());
        TEST_ASSERT_EQUAL_UINT32(kTagCycles, bench().plc().worstCaseUs());
        EXPECT_STATE(kStop);
        EXPECT_NO_FAULT();
        TEST_ASSERT_EQUAL_INT16(55, bench().memory().input.words[0]);
        ct::startRun(__LINE__);
        EXPECT_PLANT_OUTPUTS(tag);
        bench().plc().requestStop();
        bench().scan();
    }
}

static void test_refusal_keeps_the_memory()
{
    start(budget(1, 1, 100));
    pb::ProgramBuilder builder = tagProgram(7);
    builder.data = {41, 42};
    TEST_ASSERT_TRUE(bench().load(builder).ok());
    bench().scan();
    ct::startRun(__LINE__);
    bench().plc().requestStop();
    bench().scan();
    EXPECT_REFUSED_CYCLES(1001);
    TEST_ASSERT_EQUAL_INT32(41, bench().data(0));
    TEST_ASSERT_EQUAL_INT16(7, bench().memory().output.words[2]);
}

static void test_refusal_keeps_a_run_request()
{
    start(budget(1, 1, 100));
    TEST_ASSERT_TRUE(bench().load(tagProgram(3)).ok());
    bench().scan();
    bench().plc().requestRun();
    EXPECT_REFUSED_CYCLES(1001);
    bench().scan();
    EXPECT_STATE(kRun);
    EXPECT_PLANT_OUTPUTS(3);
}

static void test_refusal_before_an_automatic_start()
{
    plc::ControllerConfig config = budget(1, 1, 50);
    config.autoStart = true;
    start(config);
    EXPECT_REFUSED_CYCLES(501);
    bench().scans(3);
    EXPECT_STATE(kStop);
}

// An invalid binary is reported as such, however slow it would be.
static void test_validation_comes_first()
{
    start(budget(1, 1, 50));
    std::vector<uint8_t> bytes = costing(100000).build().bytes;
    bytes.back() = static_cast<uint8_t>(bytes.back() ^ 1);
    TEST_ASSERT_TRUE(bench().load(bytes).error == plc::LoadError::kBadCrc);
    pb::ProgramBuilder builder = costing(100000);
    builder.code.pop_back();
    TEST_ASSERT_TRUE(bench().load(builder).error == plc::LoadError::kMissingEnd);
}

static void test_busy_comes_first()
{
    start(budget(1, 1, 100));
    TEST_ASSERT_TRUE(bench().load(tagProgram(1)).ok());
    bench().scan();
    ct::startRun(__LINE__);
    TEST_ASSERT_TRUE(bench().load(costing(1001)).error == plc::LoadError::kBusy);
}

// The limit belongs to the controller: the validation alone accepts the program.
static void test_program_validation_has_no_limit()
{
    start(budget(1, 1, 50));
    const pb::Binary binary = costing(100000).build();
    static plc::Program program;
    TEST_ASSERT_TRUE(program.load(binary.bytes.data(), binary.size(), bench().blocks).ok());
}

static void test_the_text_of_the_error()
{
    const char* text = plc::toString(plc::LoadError::kTooSlow);
    TEST_ASSERT_NOT_NULL(text);
    TEST_ASSERT_TRUE(text[0] != '\0');
    TEST_ASSERT_TRUE(std::strcmp(text, plc::toString(static_cast<plc::LoadError>(200))) != 0);
    TEST_ASSERT_TRUE(std::strcmp(text, plc::toString(plc::LoadError::kBusy)) != 0);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_helper_builds_the_asked_cost);
    RUN_TEST(test_default_budget);
    RUN_TEST(test_exact_limit);
    RUN_TEST(test_period_is_bounded_before_the_limit);
    RUN_TEST(test_percent_above_100);
    RUN_TEST(test_percent_0_means_no_limit);
    RUN_TEST(test_frequency_0_counts_as_1);
    RUN_TEST(test_high_frequency_and_long_period);
    RUN_TEST(test_the_largest_program_is_too_slow_by_default);
    RUN_TEST(test_worst_case_us_of_the_current_program);
    RUN_TEST(test_refusal_without_a_program);
    RUN_TEST(test_refusal_keeps_the_current_program);
    RUN_TEST(test_refusal_keeps_the_memory);
    RUN_TEST(test_refusal_keeps_a_run_request);
    RUN_TEST(test_refusal_before_an_automatic_start);
    RUN_TEST(test_validation_comes_first);
    RUN_TEST(test_busy_comes_first);
    RUN_TEST(test_program_validation_has_no_limit);
    RUN_TEST(test_the_text_of_the_error);
    return UNITY_END();
}
