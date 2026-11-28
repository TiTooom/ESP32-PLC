// CRC-32: known values, chaining, comparison with an independent implementation.
#include <plc/crc32.h>
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <vector>

#include "../common/program_builder.h"
#include "../common/random.h"

static uint32_t seed = 0;

void setUp() {}
void tearDown() {}

static uint32_t crcOf(const char* text) { return plc::crc32(text, std::strlen(text)); }

static void test_check_value()
{
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, crcOf("123456789"));
}

static void test_known_values()
{
    TEST_ASSERT_EQUAL_HEX32(0xE8B7BE43u, crcOf("a"));
    TEST_ASSERT_EQUAL_HEX32(0x414FA339u, crcOf("The quick brown fox jumps over the lazy dog"));
    const uint8_t zeros[4] = {0, 0, 0, 0};
    TEST_ASSERT_EQUAL_HEX32(0xD202EF8Du, plc::crc32(zeros, 1));
    TEST_ASSERT_EQUAL_HEX32(0x2144DF1Cu, plc::crc32(zeros, 4));
}

static void test_builder_crc_matches_check_value()
{
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u,
                            pb::crc32(reinterpret_cast<const uint8_t*>("123456789"), 9));
}

static void test_empty_input_returns_seed()
{
    const uint8_t byte = 0x5A;
    TEST_ASSERT_EQUAL_HEX32(0u, plc::crc32(&byte, 0));
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, plc::crc32(&byte, 0, 0x12345678u));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, plc::crc32(&byte, 0, 0xFFFFFFFFu));
}

static void test_chaining_at_every_split()
{
    const char* text = "123456789";
    for (size_t split = 0; split <= 9; ++split) {
        const uint32_t head = plc::crc32(text, split);
        TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, plc::crc32(text + split, 9 - split, head));
    }
}

static void test_chaining_byte_by_byte()
{
    const char* text = "123456789";
    uint32_t crc = 0;
    for (size_t i = 0; i < 9; ++i) {
        crc = plc::crc32(text + i, 1, crc);
    }
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, crc);
}

static void test_random_inputs_match_reference()
{
    Rng rng(seed);
    std::vector<uint8_t> buffer(4096 + 4);
    for (int round = 0; round < 1000; ++round) {
        for (uint8_t& byte : buffer) {
            byte = rng.byte();
        }
        const size_t offset = rng.below(4);  // unaligned starts included
        const size_t size = rng.below(round % 10 == 0 ? 4097 : 129);
        const uint32_t start = round % 2 == 0 ? 0u : rng.next();
        const size_t split = rng.below(static_cast<uint32_t>(size + 1));
        const uint8_t* data = buffer.data() + offset;
        char message[80];
        std::snprintf(message, sizeof(message), "seed 0x%08lX round %d",
                      static_cast<unsigned long>(seed), round);
        const uint32_t expected = pb::crc32(data, size, start);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(expected, plc::crc32(data, size, start), message);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(
            expected,
            plc::crc32(data + split, size - split, plc::crc32(data, split, start)), message);
    }
}

static void test_maximum_program_size()
{
    std::vector<uint8_t> buffer(32768, 0xFF);
    TEST_ASSERT_EQUAL_HEX32(pb::crc32(buffer.data(), buffer.size()),
                            plc::crc32(buffer.data(), buffer.size()));
}

int main()
{
    seed = testSeed(0x00C2C032u);
    UNITY_BEGIN();
    RUN_TEST(test_check_value);
    RUN_TEST(test_known_values);
    RUN_TEST(test_builder_crc_matches_check_value);
    RUN_TEST(test_empty_input_returns_seed);
    RUN_TEST(test_chaining_at_every_split);
    RUN_TEST(test_chaining_byte_by_byte);
    RUN_TEST(test_random_inputs_match_reference);
    RUN_TEST(test_maximum_program_size);
    return UNITY_END();
}
