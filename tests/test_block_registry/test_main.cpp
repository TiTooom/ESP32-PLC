// BlockRegistry: add and find, duplicates, capacity, size limits.
#include <plc/block.h>
#include <plc/config.h>
#include <unity.h>

#include <cstdio>

#include "../common/test_blocks.h"

void setUp() {}
void tearDown() {}

static void nothing(void*, int32_t*, uint32_t) {}

// A copy of the PROBE type with another key.
static plc::BlockType typeWithKey(uint32_t key)
{
    plc::BlockType type = fx::kProbe;
    type.typeKey = key;
    type.step = &nothing;
    return type;
}

static void test_empty_registry_finds_nothing()
{
    const plc::BlockRegistry registry;
    TEST_ASSERT_NULL(registry.find(0));
    TEST_ASSERT_NULL(registry.find(fx::kProbeKey));
    TEST_ASSERT_NULL(registry.find(0xFFFFFFFFu));
}

static void test_find_returns_the_added_type()
{
    plc::BlockRegistry registry;
    TEST_ASSERT_TRUE(registry.add(fx::kProbe));
    TEST_ASSERT_TRUE(registry.add(fx::kFull));
    TEST_ASSERT_EQUAL_PTR(&fx::kProbe, registry.find(fx::kProbeKey));
    TEST_ASSERT_EQUAL_PTR(&fx::kFull, registry.find(fx::kFullKey));
    TEST_ASSERT_NULL(registry.find(fx::kProbeKey + 100));
}

static void test_extreme_keys()
{
    static const plc::BlockType low = typeWithKey(1);
    static const plc::BlockType high = typeWithKey(0xFFFFFFFFu);
    plc::BlockRegistry registry;
    TEST_ASSERT_TRUE(registry.add(low));
    TEST_ASSERT_TRUE(registry.add(high));
    TEST_ASSERT_EQUAL_PTR(&low, registry.find(1));
    TEST_ASSERT_EQUAL_PTR(&high, registry.find(0xFFFFFFFFu));
}

static void test_duplicate_is_refused_and_first_is_kept()
{
    static plc::BlockType other = typeWithKey(fx::kProbeKey);
    other.version = 9;
    plc::BlockRegistry registry;
    TEST_ASSERT_TRUE(registry.add(fx::kProbe));
    TEST_ASSERT_FALSE(registry.add(fx::kProbe));
    TEST_ASSERT_FALSE(registry.add(other));
    TEST_ASSERT_EQUAL_PTR(&fx::kProbe, registry.find(fx::kProbeKey));
}

static void test_registries_are_independent()
{
    plc::BlockRegistry first;
    plc::BlockRegistry second;
    TEST_ASSERT_TRUE(first.add(fx::kProbe));
    TEST_ASSERT_NULL(second.find(fx::kProbeKey));
    TEST_ASSERT_TRUE(second.add(fx::kProbe));
}

static void test_capacity_is_32_types()
{
    TEST_ASSERT_EQUAL_INT(32, static_cast<int>(plc::kMaxBlockTypes));
    static plc::BlockType types[33];
    plc::BlockRegistry registry;
    for (uint32_t i = 0; i < 33; ++i) {
        types[i] = typeWithKey(1000 + i);
    }
    for (uint32_t i = 0; i < 32; ++i) {
        TEST_ASSERT_TRUE(registry.add(types[i]));
    }
    TEST_ASSERT_FALSE(registry.add(types[32]));
    TEST_ASSERT_NULL(registry.find(1032));
    TEST_ASSERT_FALSE(registry.add(types[0]));
    for (uint32_t i = 0; i < 32; ++i) {
        TEST_ASSERT_EQUAL_PTR(&types[i], registry.find(1000 + i));
    }
}

static void test_pin_count_limit()
{
    static const plc::PinInfo pins[17] = {
        {"0", fx::valueType(0), fx::kIn},  {"1", fx::valueType(0), fx::kIn},
        {"2", fx::valueType(0), fx::kIn},  {"3", fx::valueType(0), fx::kIn},
        {"4", fx::valueType(0), fx::kIn},  {"5", fx::valueType(0), fx::kIn},
        {"6", fx::valueType(0), fx::kIn},  {"7", fx::valueType(0), fx::kIn},
        {"8", fx::valueType(0), fx::kIn},  {"9", fx::valueType(0), fx::kIn},
        {"10", fx::valueType(0), fx::kIn}, {"11", fx::valueType(0), fx::kIn},
        {"12", fx::valueType(0), fx::kIn}, {"13", fx::valueType(0), fx::kIn},
        {"14", fx::valueType(0), fx::kIn}, {"15", fx::valueType(0), fx::kIn},
        {"16", fx::valueType(0), fx::kIn}};
    static plc::BlockType sixteen = typeWithKey(10);
    static plc::BlockType seventeen = typeWithKey(11);
    static plc::BlockType many = typeWithKey(12);
    sixteen.pins = pins;
    sixteen.pinCount = 16;
    seventeen.pins = pins;
    seventeen.pinCount = 17;
    many.pins = pins;
    many.pinCount = 255;
    plc::BlockRegistry registry;
    TEST_ASSERT_TRUE(registry.add(sixteen));
    TEST_ASSERT_FALSE(registry.add(seventeen));
    TEST_ASSERT_FALSE(registry.add(many));
    TEST_ASSERT_NULL(registry.find(11));
    TEST_ASSERT_NULL(registry.find(12));
}

static void test_state_size_limit()
{
    static plc::BlockType none = typeWithKey(20);
    static plc::BlockType full = typeWithKey(21);
    static plc::BlockType over = typeWithKey(22);
    static plc::BlockType huge = typeWithKey(23);
    none.stateSize = 0;
    full.stateSize = 32;
    over.stateSize = 33;
    huge.stateSize = 0xFFFF;
    plc::BlockRegistry registry;
    TEST_ASSERT_TRUE(registry.add(none));
    TEST_ASSERT_TRUE(registry.add(full));
    TEST_ASSERT_FALSE(registry.add(over));
    TEST_ASSERT_FALSE(registry.add(huge));
    TEST_ASSERT_NULL(registry.find(22));
    TEST_ASSERT_NULL(registry.find(23));
}

static void test_pins_must_be_given_when_counted()
{
    static plc::BlockType missing = typeWithKey(24);
    static plc::BlockType none = typeWithKey(25);
    missing.pins = nullptr;
    missing.pinCount = 1;
    none.pins = nullptr;
    none.pinCount = 0;
    plc::BlockRegistry registry;
    TEST_ASSERT_FALSE(registry.add(missing));
    TEST_ASSERT_NULL(registry.find(24));
    TEST_ASSERT_TRUE(registry.add(none));
}

static void test_null_step_is_refused()
{
    static plc::BlockType type = typeWithKey(30);
    type.step = nullptr;
    plc::BlockRegistry registry;
    TEST_ASSERT_FALSE(registry.add(type));
    TEST_ASSERT_NULL(registry.find(30));
}

static void test_refusals_do_not_use_slots()
{
    static plc::BlockType bad = typeWithKey(40);
    bad.step = nullptr;
    static plc::BlockType types[32];
    plc::BlockRegistry registry;
    for (int i = 0; i < 100; ++i) {
        TEST_ASSERT_FALSE(registry.add(bad));
    }
    for (uint32_t i = 0; i < 32; ++i) {
        types[i] = typeWithKey(2000 + i);
        TEST_ASSERT_TRUE(registry.add(types[i]));
        TEST_ASSERT_FALSE(registry.add(types[0]));
    }
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_empty_registry_finds_nothing);
    RUN_TEST(test_find_returns_the_added_type);
    RUN_TEST(test_extreme_keys);
    RUN_TEST(test_duplicate_is_refused_and_first_is_kept);
    RUN_TEST(test_registries_are_independent);
    RUN_TEST(test_capacity_is_32_types);
    RUN_TEST(test_pin_count_limit);
    RUN_TEST(test_state_size_limit);
    RUN_TEST(test_pins_must_be_given_when_counted);
    RUN_TEST(test_null_step_is_refused);
    RUN_TEST(test_refusals_do_not_use_slots);
    return UNITY_END();
}
