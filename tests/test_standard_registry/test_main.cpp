// Standard blocks: registration, descriptors, memory discipline, first scan.
#include <plc/config.h>
#include <unity.h>

#include <cstdio>
#include <cstring>

#include "../common/block_fixture.h"
#include "../common/random.h"

void setUp() {}
void tearDown() { bt::slot().reset(); }

static void dummyStep(void*, int32_t*, uint32_t) {}

// Custom types that fill a registry.
static plc::BlockType fillers[plc::kMaxBlockTypes];

static void fill(plc::BlockRegistry& registry, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        fillers[i] = {static_cast<uint32_t>(0x1000 + i), 1, "FILL", nullptr, 0, 0, &dummyStep, 0};
        TEST_ASSERT_TRUE(registry.add(fillers[i]));
    }
}

static void test_registers_keys_1_to_9()
{
    static plc::BlockRegistry registry;
    TEST_ASSERT_TRUE(plc::registerStandardBlocks(registry));
    for (uint32_t key = 1; key <= 9; ++key) {
        const plc::BlockType* type = registry.find(key);
        TEST_ASSERT_NOT_NULL_MESSAGE(type, bt::specOf(key).name);
        TEST_ASSERT_EQUAL_UINT32(key, type->typeKey);
        TEST_ASSERT_EQUAL_UINT16(1, type->version);
    }
    TEST_ASSERT_NULL(registry.find(0));
    TEST_ASSERT_NULL(registry.find(10));
}

static void test_descriptors_match_the_format()
{
    plc::BlockRegistry registry;
    TEST_ASSERT_TRUE(plc::registerStandardBlocks(registry));
    for (const bt::BlockSpec& spec : bt::kSpecs) {
        const plc::BlockType* type = registry.find(spec.key);
        TEST_ASSERT_NOT_NULL_MESSAGE(type, spec.name);
        TEST_ASSERT_EQUAL_STRING(spec.name, type->name);
        TEST_ASSERT_NOT_NULL(type->step);
        TEST_ASSERT_TRUE_MESSAGE(type->stateSize <= plc::kBlockStateSize, spec.name);
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(spec.pinCount, type->pinCount, spec.name);
        for (int pin = 0; pin < spec.pinCount; ++pin) {
            TEST_ASSERT_EQUAL_STRING_MESSAGE(spec.pins[pin].name, type->pins[pin].name,
                                             spec.name);
            TEST_ASSERT_EQUAL_INT_MESSAGE(spec.pins[pin].type,
                                          static_cast<int>(type->pins[pin].type), spec.name);
            TEST_ASSERT_TRUE_MESSAGE((type->pins[pin].direction ==
                                      plc::PinDirection::kOutput) == spec.pins[pin].output,
                                     spec.name);
        }
    }
}

static void test_standard_blocks_cost_330_cycles()
{
    plc::BlockRegistry registry;
    TEST_ASSERT_TRUE(plc::registerStandardBlocks(registry));
    for (const bt::BlockSpec& spec : bt::kSpecs) {
        const plc::BlockType* type = registry.find(spec.key);
        TEST_ASSERT_NOT_NULL_MESSAGE(type, spec.name);
        TEST_ASSERT_EQUAL_UINT16_MESSAGE(330, type->costCycles, spec.name);
    }
}

static void test_every_registry_gets_the_blocks()
{
    plc::BlockRegistry first;
    plc::BlockRegistry second;
    TEST_ASSERT_TRUE(plc::registerStandardBlocks(first));
    TEST_ASSERT_TRUE(plc::registerStandardBlocks(second));
    for (uint32_t key = 1; key <= 9; ++key) {
        TEST_ASSERT_NOT_NULL(first.find(key));
        TEST_ASSERT_NOT_NULL(second.find(key));
    }
}

static void test_registering_twice_fails()
{
    plc::BlockRegistry registry;
    TEST_ASSERT_TRUE(plc::registerStandardBlocks(registry));
    TEST_ASSERT_FALSE(plc::registerStandardBlocks(registry));
    for (uint32_t key = 1; key <= 9; ++key) {
        TEST_ASSERT_NOT_NULL(registry.find(key));
    }
}

static void test_taken_key_fails()
{
    for (uint32_t taken = 1; taken <= 9; ++taken) {
        static plc::BlockType other;
        other = {taken, 1, "OTHER", nullptr, 0, 0, &dummyStep, 0};
        plc::BlockRegistry registry;
        TEST_ASSERT_TRUE(registry.add(other));
        TEST_ASSERT_FALSE(plc::registerStandardBlocks(registry));
        TEST_ASSERT_EQUAL_PTR(&other, registry.find(taken));
    }
}

static void test_needs_nine_free_slots()
{
    plc::BlockRegistry enough;
    fill(enough, plc::kMaxBlockTypes - 9);
    TEST_ASSERT_TRUE(plc::registerStandardBlocks(enough));

    for (size_t free = 0; free < 9; ++free) {
        plc::BlockRegistry full;
        fill(full, plc::kMaxBlockTypes - free);
        TEST_ASSERT_FALSE(plc::registerStandardBlocks(full));
    }
}

// All inputs false or zero: only the counters report Q, as CV >= PV and CV <= 0.
static void test_first_scan_with_zero_inputs()
{
    const std::vector<uint32_t> keys = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    for (uint32_t now : {0u, 1u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu}) {
        bt::Harness& h = bt::start(keys, __LINE__);
        for (int scan = 0; scan < 3; ++scan) {
            h.scan(now + static_cast<uint32_t>(scan) * 1000u, __LINE__);
            for (size_t i = 0; i < keys.size(); ++i) {
                const bt::BlockSpec& spec = bt::specOf(keys[i]);
                for (int pin = 0; pin < spec.pinCount; ++pin) {
                    if (!spec.pins[pin].output) continue;
                    const bool counterQ =
                        (keys[i] == bt::kCtu || keys[i] == bt::kCtd) && pin == 3;
                    TEST_ASSERT_EQUAL_INT32_MESSAGE(counterQ ? 1 : 0, h.get(pin, i), spec.name);
                }
            }
        }
    }
}

// Two instances of each type do not share state.
static void test_instances_are_independent()
{
    for (uint32_t key = 1; key <= 9; ++key) {
        bt::Harness& pair = bt::start({key, key}, __LINE__);
        static bt::Harness alone;
        alone.build({key}, __LINE__);
        const bt::BlockSpec& spec = bt::specOf(key);
        Rng rng(1000 + key);
        for (uint32_t scan = 0; scan < 400; ++scan) {
            const uint32_t now = scan * 7;
            for (int pin = 0; pin < spec.pinCount; ++pin) {
                if (spec.pins[pin].output) continue;
                const bool boolean = spec.pins[pin].type == pb::kBool;
                // Instance 1 of the pair gets what the lone block gets.
                const int32_t value = boolean ? static_cast<int32_t>(rng.below(2)) : 20;
                const int32_t noise = boolean ? static_cast<int32_t>(rng.below(2)) : 3;
                pair.set(pin, noise, 0);
                pair.set(pin, value, 1);
                alone.set(pin, value, 0);
            }
            pair.scan(now, __LINE__);
            alone.scan(now, __LINE__);
            for (int pin = 0; pin < spec.pinCount; ++pin) {
                if (!spec.pins[pin].output) continue;
                TEST_ASSERT_EQUAL_INT32_MESSAGE(alone.get(pin, 0), pair.get(pin, 1), spec.name);
            }
        }
    }
}

// A step writes only its output pins and its declared state, whatever the inputs.
static void test_step_stays_in_its_memory()
{
    plc::BlockRegistry registry;
    TEST_ASSERT_TRUE(plc::registerStandardBlocks(registry));
    Rng rng(testSeed(0xB10C0001u));
    const int32_t extremes[] = {0, 1, -1, 2, INT32_MAX, INT32_MIN, 1000};

    for (uint32_t key = 1; key <= 9; ++key) {
        const plc::BlockType& type = *registry.find(key);
        const bt::BlockSpec& spec = bt::specOf(key);
        alignas(8) uint8_t state[plc::kBlockStateSize * 2];
        int32_t pins[plc::kMaxPins * 2];
        std::memset(state, 0, sizeof(state));
        std::memset(state + type.stateSize, 0xC3, sizeof(state) - type.stateSize);
        for (int32_t& pin : pins) pin = 0x5EED;
        uint32_t now = rng.next();

        for (int scan = 0; scan < 3000; ++scan) {
            for (int pin = 0; pin < spec.pinCount; ++pin) {
                if (spec.pins[pin].output) continue;
                pins[pin] = spec.pins[pin].type == pb::kBool
                                ? static_cast<int32_t>(rng.below(2))
                                : extremes[rng.below(7)];
            }
            int32_t before[plc::kMaxPins * 2];
            std::memcpy(before, pins, sizeof(pins));
            now += rng.percent(5) ? rng.next() : rng.below(500);
            type.step(state, pins, now);
            for (int pin = 0; pin < static_cast<int>(plc::kMaxPins * 2); ++pin) {
                const bool output = pin < spec.pinCount && spec.pins[pin].output;
                if (!output) {
                    TEST_ASSERT_EQUAL_INT32_MESSAGE(before[pin], pins[pin], spec.name);
                } else if (spec.pins[pin].type == pb::kBool) {
                    TEST_ASSERT_TRUE_MESSAGE(pins[pin] == 0 || pins[pin] == 1, spec.name);
                }
            }
            for (size_t i = type.stateSize; i < sizeof(state); ++i) {
                TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xC3, state[i], spec.name);
            }
        }
    }
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_registers_keys_1_to_9);
    RUN_TEST(test_descriptors_match_the_format);
    RUN_TEST(test_standard_blocks_cost_330_cycles);
    RUN_TEST(test_every_registry_gets_the_blocks);
    RUN_TEST(test_registering_twice_fails);
    RUN_TEST(test_taken_key_fails);
    RUN_TEST(test_needs_nine_free_slots);
    RUN_TEST(test_first_scan_with_zero_inputs);
    RUN_TEST(test_instances_are_independent);
    RUN_TEST(test_step_stays_in_its_memory);
    return UNITY_END();
}
