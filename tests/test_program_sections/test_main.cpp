// Program::load: blocks, components, strings, data and symbols.
#include <plc/program.h>
#include <unity.h>

#include <cstdio>
#include <string>
#include <vector>

#include "../common/load_check.h"

// Some tests change the shared resolver.
void setUp()
{
    fx::FakeResolver& resolver = check::loader().resolver;
    resolver.type = &fx::kMotor;
    resolver.instance = "motor1";
    resolver.anyName = false;
}
void tearDown() {}

static pb::ProgramBuilder withBlock(const pb::BlockEntry& entry)
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.blocks = {entry};
    return builder;
}

static pb::ProgramBuilder withString(uint8_t capacity, const std::string& text)
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.strings = {{capacity, text}};
    return builder;
}

// One cell of every area (two for input bits, to tell the areas apart).
static pb::ProgramBuilder withSymbol(const pb::SymbolEntry& symbol)
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.inputBits = 2;
    builder.outputBits = 3;
    builder.memoryBits = 4;
    builder.inputWords = 5;
    builder.outputWords = 6;
    builder.data.assign(7, 0);
    builder.strings.assign(8, {4, ""});
    builder.symbols = {symbol};
    return builder;
}

static pb::Binary patched(pb::Binary binary, size_t at, uint8_t value)
{
    binary.setU8(at, value);
    binary.fixCrc();
    return binary;
}

// ---- blocks

static void test_standard_block_accepted()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.blocks = {fx::probeEntry(), fx::fullEntry(), fx::probeEntry()};
    EXPECT_ACCEPTED(builder.build(), "three standard blocks");
    const plc::Program& program = check::loader().program;
    TEST_ASSERT_EQUAL_PTR(&fx::kProbe, fx::asPointer(program.blockType(0)));
    TEST_ASSERT_EQUAL_PTR(&fx::kFull, fx::asPointer(program.blockType(1)));
    TEST_ASSERT_EQUAL_PTR(&fx::kProbe, fx::asPointer(program.blockType(2)));
    for (int i = 0; i < 3; ++i) {
        TEST_ASSERT_FALSE(program.isComponent(i));
    }
}

static void test_unknown_standard_block()
{
    for (uint32_t key : {0u, 0x99u, 0x102u, 0xFFFFFFFFu}) {
        EXPECT_ERROR(withBlock({key, 1, ""}).build(), kUnknownBlock, "unknown key");
    }
}

static void test_empty_registry_knows_no_block()
{
    const pb::Binary binary = withBlock(fx::probeEntry()).build();
    const plc::BlockRegistry empty;
    plc::Program program;
    const plc::LoadResult result = program.load(binary.bytes.data(), binary.size(), empty);
    TEST_ASSERT_TRUE(result.error == plc::LoadError::kUnknownBlock);
    TEST_ASSERT_FALSE(program.valid());
}

static void test_standard_block_version()
{
    for (uint16_t version : {0, 1, 2, 4, 0x0103, 0xFFFF}) {
        EXPECT_ERROR(withBlock({fx::kProbeKey, version, ""}).build(), kBlockVersion,
                     "other version");
    }
}

static void test_second_block_is_checked_too()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.blocks = {fx::probeEntry(), {0x999, 1, ""}};
    EXPECT_ERROR(builder.build(), kUnknownBlock, "second block unknown");
}

static void test_standard_block_with_a_name()
{
    check::expectOneOf(withBlock({fx::kProbeKey, fx::kProbeVersion, "x"}).build(),
                       {plc::LoadError::kUnknownBlock, plc::LoadError::kBadName},
                       "named standard block", __LINE__);
}

static void test_component_accepted()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.blocks = {fx::probeEntry(), fx::motorEntry()};
    EXPECT_ACCEPTED(builder.build(), "component");
    const check::Loader& loader = check::loader();
    TEST_ASSERT_FALSE(loader.program.isComponent(0));
    TEST_ASSERT_TRUE(loader.program.isComponent(1));
    TEST_ASSERT_EQUAL_PTR(&fx::kMotor, fx::asPointer(loader.program.blockType(1)));
    TEST_ASSERT_EQUAL_HEX32(fx::motorKey(), loader.resolver.lastKey);
    TEST_ASSERT_EQUAL_STRING("motor1", loader.resolver.lastName.c_str());
}

static void test_component_name_lengths()
{
    fx::FakeResolver& resolver = check::loader().resolver;
    for (size_t length : {1u, 2u, 3u, 4u, 5u, 46u, 47u}) {
        resolver.instance = std::string(length, 'm');
        EXPECT_ACCEPTED(withBlock(fx::motorEntry(resolver.instance)).build(), "name length");
        TEST_ASSERT_EQUAL_UINT32(length, resolver.lastName.size());
    }
    resolver.instance = std::string(48, 'm');
    check::expectOneOf(withBlock(fx::motorEntry(resolver.instance)).build(),
                       {plc::LoadError::kBadName, plc::LoadError::kLimit}, "48 byte name",
                       __LINE__);
    resolver.instance = std::string(255, 'm');
    check::expectOneOf(withBlock(fx::motorEntry(resolver.instance)).build(),
                       {plc::LoadError::kBadName, plc::LoadError::kLimit}, "255 byte name",
                       __LINE__);
    resolver.instance = "motor1";
}

static void test_component_without_resolver()
{
    const pb::Binary binary = withBlock(fx::motorEntry()).build();
    plc::Program program;
    const plc::LoadResult result =
        program.load(binary.bytes.data(), binary.size(), check::loader().blocks);
    TEST_ASSERT_TRUE(result.error == plc::LoadError::kUnknownBlock);
    TEST_ASSERT_FALSE(program.valid());
}

static void test_unknown_component()
{
    EXPECT_ERROR(withBlock(fx::motorEntry("motor2")).build(), kUnknownBlock, "other instance");
    EXPECT_ERROR(withBlock(fx::motorEntry("motor")).build(), kUnknownBlock, "shorter name");
    EXPECT_ERROR(withBlock({fx::motorKey() + 1, fx::kMotorVersion, "motor1"}).build(),
                 kUnknownBlock, "other type");
}

// A component is looked up on the board only, never in the standard registry.
static void test_component_key_of_a_standard_block()
{
    EXPECT_ERROR(withBlock({fx::kProbeKey, fx::kProbeVersion, "other"}).build(), kUnknownBlock,
                 "named entry with a registry key");
}

static void test_component_version()
{
    for (uint16_t version : {0, 1, 3, 0xFFFF}) {
        EXPECT_ERROR(withBlock({fx::motorKey(), version, "motor1"}).build(), kBlockVersion,
                     "component version");
    }
}

static void test_component_name_with_zero_byte()
{
    fx::FakeResolver& resolver = check::loader().resolver;
    resolver.instance = std::string("mo\0or1", 6);
    EXPECT_ERROR(withBlock(fx::motorEntry(resolver.instance)).build(), kBadName,
                 "zero byte in a block name");
    resolver.instance = "motor1";
}

static void test_oversized_component_type_is_refused()
{
    static plc::BlockType tooManyPins = fx::kMotor;
    static plc::BlockType tooMuchState = fx::kMotor;
    static plc::BlockType missingPins = fx::kMotor;
    tooManyPins.pinCount = 17;
    tooMuchState.stateSize = 33;
    missingPins.pins = nullptr;
    fx::FakeResolver& resolver = check::loader().resolver;
    for (const plc::BlockType* type : {&tooManyPins, &tooMuchState, &missingPins}) {
        resolver.type = type;
        const plc::LoadResult result =
            check::loader().load(withBlock(fx::motorEntry()).build().bytes, __LINE__);
        TEST_ASSERT_FALSE(result.ok());
        TEST_ASSERT_FALSE(check::loader().program.valid());
    }
    resolver.type = &fx::kMotor;
}

static void test_block_reserved_and_padding()
{
    const pb::Binary standard = withBlock(fx::probeEntry()).build();
    EXPECT_ERROR(patched(standard, standard.blockOffsets[0] + 7, 1), kReserved,
                 "block reserved byte");
    // "motor1" is followed by two padding bytes.
    const pb::Binary component = withBlock(fx::motorEntry()).build();
    const size_t at = component.blockOffsets[0];
    EXPECT_ERROR(patched(component, at + 7, 0x80), kReserved, "component reserved byte");
    EXPECT_ERROR(patched(component, at + 8 + 6, 'x'), kReserved, "first padding byte");
    EXPECT_ERROR(patched(component, at + 8 + 7, 1), kReserved, "last padding byte");
}

// ---- strings

static void test_valid_strings()
{
    EXPECT_ACCEPTED(withString(1, "").build(), "capacity 1, empty");
    EXPECT_ACCEPTED(withString(1, "a").build(), "capacity 1, full");
    EXPECT_ACCEPTED(withString(80, "").build(), "capacity 80, empty");
    EXPECT_ACCEPTED(withString(80, std::string(80, 'z')).build(), "capacity 80, full");
    EXPECT_ACCEPTED(withString(10, "\x01\x7F\x80\xFF").build(), "any non-zero byte");
    pb::ProgramBuilder builder = pb::minimalProgram();
    for (size_t length = 0; length <= 9; ++length) {
        builder.strings.push_back({9, std::string(length, 'p')});
    }
    EXPECT_ACCEPTED(builder.build(), "every padding length");
}

static void test_string_capacity()
{
    for (uint8_t capacity : {0, 81, 128, 255}) {
        EXPECT_ERROR(withString(capacity, "").build(), kBadString, "capacity out of range");
    }
}

static void test_string_longer_than_capacity()
{
    EXPECT_ERROR(withString(1, "ab").build(), kBadString, "2 in 1");
    EXPECT_ERROR(withString(4, "abcde").build(), kBadString, "5 in 4");
    EXPECT_ERROR(withString(80, std::string(81, 'a')).build(), kBadString, "81 in 80");
    EXPECT_ERROR(withString(80, std::string(255, 'a')).build(), kBadString, "255 in 80");
}

static void test_string_with_zero_byte()
{
    for (size_t position = 0; position < 5; ++position) {
        std::string text = "abcde";
        text[position] = '\0';
        EXPECT_ERROR(withString(10, text).build(), kBadString, "zero byte in text");
    }
}

static void test_string_reserved_and_padding()
{
    const pb::Binary binary = withString(8, "ab").build();
    const size_t at = binary.stringOffsets[0];
    EXPECT_ERROR(patched(binary, at + 2, 1), kReserved, "reserved low byte");
    EXPECT_ERROR(patched(binary, at + 3, 1), kReserved, "reserved high byte");
    EXPECT_ERROR(patched(binary, at + 4 + 2, 'c'), kReserved, "first padding byte");
    EXPECT_ERROR(patched(binary, at + 4 + 3, 'c'), kReserved, "last padding byte");
}

static void test_second_string_is_checked_too()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.strings = {{4, "ok"}, {0, ""}};
    EXPECT_ERROR(builder.build(), kBadString, "second string invalid");
}

// ---- data

static void test_any_data_value_is_accepted()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.data = {0, -1, INT32_MIN, INT32_MAX, 0x7FC00000};
    EXPECT_ACCEPTED(builder.build(), "extreme values");
}

// ---- symbols

static void test_symbol_area_type_matrix()
{
    // Bit n set: type code n is allowed in the area.
    const uint8_t allowed[7] = {0x01, 0x01, 0x01, 0x02, 0x02, 0x1F, 0x20};
    for (uint8_t area = 0; area < 7; ++area) {
        for (uint8_t type = 0; type < 6; ++type) {
            char what[48];
            std::snprintf(what, sizeof(what), "area %u type %u", area, type);
            const pb::Binary binary = withSymbol({area, type, 0, 0, "v"}).build();
            if ((allowed[area] & (1u << type)) != 0u) {
                EXPECT_ACCEPTED(binary, what);
            } else {
                EXPECT_ERROR(binary, kBadSymbol, what);
            }
        }
    }
}

static const uint8_t kNaturalType[7] = {pb::kBool, pb::kBool, pb::kBool, pb::kInt,
                                        pb::kInt,  pb::kDint, pb::kString};

static void test_symbol_unknown_codes()
{
    for (uint8_t area : {7, 8, 255}) {
        EXPECT_ERROR(withSymbol({area, pb::kBool, 0, 0, "v"}).build(), kBadSymbol, "area");
    }
    for (uint8_t type : {6, 7, 32, 255}) {
        for (uint8_t area = 0; area < 7; ++area) {
            EXPECT_ERROR(withSymbol({area, type, 0, 0, "v"}).build(), kBadSymbol, "type");
        }
    }
    for (uint8_t access : {3, 4, 255}) {
        EXPECT_ERROR(withSymbol({pb::kD, pb::kDint, access, 0, "v"}).build(), kBadSymbol,
                     "access");
    }
}

static void test_symbol_access()
{
    for (uint8_t area = 0; area < 7; ++area) {
        for (uint8_t access = 0; access < 3; ++access) {
            char what[48];
            std::snprintf(what, sizeof(what), "area %u access %u", area, access);
            const pb::Binary binary =
                withSymbol({area, kNaturalType[area], access, 0, "v"}).build();
            if (access == pb::kExternalWrite && (area == pb::kI || area == pb::kIW)) {
                EXPECT_ERROR(binary, kBadSymbol, what);
            } else {
                EXPECT_ACCEPTED(binary, what);
            }
        }
    }
}

static void test_symbol_index_range()
{
    for (uint8_t area = 0; area < 7; ++area) {
        // withSymbol declares area + 2 entries in each area.
        const uint16_t count = static_cast<uint16_t>(area + 2);
        const uint8_t type = kNaturalType[area];
        char what[48];
        std::snprintf(what, sizeof(what), "area %u", area);
        EXPECT_ACCEPTED(
            withSymbol({area, type, 0, static_cast<uint16_t>(count - 1), "v"}).build(), what);
        for (uint16_t index : {static_cast<int>(count), 256, 512, 0xFFFF}) {
            EXPECT_ERROR(withSymbol({area, type, 0, index, "v"}).build(), kBadSymbol, what);
        }
    }
}

static void test_symbol_in_an_empty_area()
{
    for (uint8_t area = 0; area < 7; ++area) {
        pb::ProgramBuilder builder = pb::minimalProgram();
        builder.symbols = {{area, kNaturalType[area], 0, 0, "v"}};
        EXPECT_ERROR(builder.build(), kBadSymbol, "area with no entry");
    }
}

static void test_symbol_name_lengths()
{
    for (size_t length = 1; length <= 47; ++length) {
        EXPECT_ACCEPTED(withSymbol({pb::kD, pb::kDint, 0, 0, std::string(length, 'n')}).build(),
                        "name length");
    }
    EXPECT_ERROR(withSymbol({pb::kD, pb::kDint, 0, 0, ""}).build(), kBadName, "empty name");
    for (size_t length : {48u, 255u}) {
        check::expectOneOf(
            withSymbol({pb::kD, pb::kDint, 0, 0, std::string(length, 'n')}).build(),
            {plc::LoadError::kBadName, plc::LoadError::kLimit}, "long name", __LINE__);
    }
}

static void test_symbol_name_with_zero_byte()
{
    EXPECT_ERROR(withSymbol({pb::kD, pb::kDint, 0, 0, std::string("a\0b", 3)}).build(),
                 kBadName, "zero byte in a symbol name");
}

static void test_symbol_reserved_and_padding()
{
    const pb::Binary binary = withSymbol({pb::kD, pb::kDint, 0, 0, "ab"}).build();
    const size_t at = binary.symbolOffsets[0];
    EXPECT_ERROR(patched(binary, at + 6, 1), kReserved, "reserved low byte");
    EXPECT_ERROR(patched(binary, at + 7, 1), kReserved, "reserved high byte");
    EXPECT_ERROR(patched(binary, at + 8 + 2, 'c'), kReserved, "first padding byte");
    EXPECT_ERROR(patched(binary, at + 8 + 3, 'c'), kReserved, "last padding byte");
}

static void test_second_symbol_is_checked_too()
{
    pb::ProgramBuilder builder = withSymbol({pb::kD, pb::kDint, 0, 0, "first"});
    builder.symbols.push_back({pb::kD, pb::kDint, 0, 7, "second"});
    EXPECT_ERROR(builder.build(), kBadSymbol, "second symbol out of range");
}

// ---- unique names

// Refused with kBadName, at a position inside one of the two entries with that name.
static void expectDuplicate(const pb::ProgramBuilder& builder, bool symbols, size_t first,
                            size_t second, int line)
{
    const pb::Binary binary = builder.build();
    check::expectError(binary, plc::LoadError::kBadName, "duplicate name", line);
    const uint32_t position = check::loader().load(binary.bytes, line).position;
    const std::vector<size_t>& offsets = symbols ? binary.symbolOffsets : binary.blockOffsets;
    bool inside = false;
    for (size_t entry : {first, second}) {
        const size_t length =
            symbols ? builder.symbols[entry].name.size() : builder.blocks[entry].name.size();
        inside = inside || (position >= offsets[entry] && position < offsets[entry] + 8 + length);
    }
    UNITY_TEST_ASSERT(inside, static_cast<UNITY_LINE_TYPE>(line),
                      "position outside the duplicate entries");
}

// Distinct names, in an order unrelated to any sorting.
static pb::ProgramBuilder manySymbols(int count)
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.data.assign(1, 0);
    for (int i = 0; i < count; ++i) {
        const int k = (i * 97) % 256;
        builder.symbols.push_back(
            {pb::kD, pb::kDint, 0, 0, pb::numberedName(k, 4 + static_cast<size_t>(k % 30))});
    }
    return builder;
}

static void test_many_distinct_symbol_names()
{
    for (int count : {2, 3, 16, 17, 255, 256}) {
        EXPECT_ACCEPTED(manySymbols(count).build(), "distinct names");
    }
}

static void test_duplicate_symbol_names()
{
    for (size_t length : {1u, 4u, 5u, 47u}) {
        pb::ProgramBuilder builder = withSymbol({pb::kD, pb::kDint, 0, 0, std::string(length, 'x')});
        builder.symbols.push_back(builder.symbols[0]);
        expectDuplicate(builder, true, 0, 1, __LINE__);
    }
    // Only the name counts.
    pb::ProgramBuilder builder = withSymbol({pb::kD, pb::kDint, 0, 0, "same"});
    builder.symbols.push_back({pb::kQ, pb::kBool, pb::kExternalWrite, 1, "same"});
    expectDuplicate(builder, true, 0, 1, __LINE__);
    builder.symbols.push_back({pb::kM, pb::kBool, 0, 0, "same"});
    EXPECT_ERROR(builder.build(), kBadName, "three times");
}

static void test_duplicate_symbol_names_anywhere()
{
    const int pairs[][3] = {{3, 0, 2},       {17, 5, 11},     {256, 0, 1},    {256, 0, 255},
                            {256, 254, 255}, {256, 100, 101}, {256, 31, 200}, {255, 127, 128}};
    for (const auto& pair : pairs) {
        pb::ProgramBuilder builder = manySymbols(pair[0]);
        const size_t first = static_cast<size_t>(pair[1]);
        const size_t second = static_cast<size_t>(pair[2]);
        builder.symbols[second].name = builder.symbols[first].name;
        expectDuplicate(builder, true, first, second, __LINE__);
    }
}

static void test_symbol_names_sharing_a_prefix()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.data.assign(1, 0);
    for (size_t i = 0; i < 47; ++i) {
        // Lengths 1 to 47 in a scrambled order.
        builder.symbols.push_back({pb::kD, pb::kDint, 0, 0, std::string((i * 20) % 47 + 1, 'a')});
    }
    for (const char* extra : {"ab", "b", "aab", "ba", "a\x80", "a\x81", "a ", "motor1", "motor",
                              "motor10", "otor1"}) {
        builder.symbols.push_back({pb::kD, pb::kDint, 0, 0, extra});
    }
    EXPECT_ACCEPTED(builder.build(), "shared prefixes and different lengths");
}

static pb::ProgramBuilder components(const std::vector<std::string>& names)
{
    check::loader().resolver.anyName = true;
    pb::ProgramBuilder builder = pb::minimalProgram();
    for (const std::string& text : names) {
        builder.blocks.push_back(fx::motorEntry(text));
    }
    return builder;
}

static void test_distinct_component_names()
{
    EXPECT_ACCEPTED(components({"motor10", "m", "motor", "mm", "motor1", "otor1", "motor2"}).build(),
                    "shared prefixes and different lengths");
    std::vector<std::string> names;
    for (int i = 0; i < 64; ++i) {
        names.push_back(pb::numberedName(i, 47));
    }
    EXPECT_ACCEPTED(components(names).build(), "64 components");
}

static void test_duplicate_component_names()
{
    expectDuplicate(components({"motor1", "motor1"}), false, 0, 1, __LINE__);
    expectDuplicate(components({"a", "bb", "a"}), false, 0, 2, __LINE__);
    std::vector<std::string> names;
    for (int i = 0; i < 64; ++i) {
        names.push_back(pb::numberedName(i));
    }
    names[63] = names[0];
    expectDuplicate(components(names), false, 0, 63, __LINE__);
    pb::ProgramBuilder builder = components({"motor1", "motor1"});
    builder.blocks.insert(builder.blocks.begin() + 1, fx::probeEntry());
    expectDuplicate(builder, false, 0, 2, __LINE__);
}

// Names are unique within a section only.
static void test_same_name_in_both_sections()
{
    pb::ProgramBuilder builder = withSymbol({pb::kD, pb::kDint, 0, 0, "motor1"});
    builder.blocks = {fx::probeEntry(), fx::probeEntry(), fx::motorEntry()};
    EXPECT_ACCEPTED(builder.build(), "a symbol and a component named alike");
}

// ---- positions

static void expectInside(const pb::Binary& binary, size_t from, size_t size, int line)
{
    const plc::LoadResult result = check::loader().load(binary.bytes, line);
    UNITY_TEST_ASSERT(!result.ok(), static_cast<UNITY_LINE_TYPE>(line), "accepted");
    UNITY_TEST_ASSERT(result.position >= from && result.position < from + size,
                      static_cast<UNITY_LINE_TYPE>(line),
                      "position outside the faulty entry");
}

// Outside the code, the position is a byte offset.
static void test_section_errors_give_a_byte_offset()
{
    pb::ProgramBuilder builder = withSymbol({pb::kD, pb::kDint, 0, 0, "first"});
    builder.symbols.push_back({pb::kD, pb::kDint, 0, 7, "second"});
    pb::Binary binary = builder.build();
    expectInside(binary, binary.symbolOffsets[1], 16, __LINE__);

    builder = pb::minimalProgram();
    builder.strings = {{4, "ok"}, {0, ""}};
    binary = builder.build();
    expectInside(binary, binary.stringOffsets[1], 4, __LINE__);

    builder = pb::minimalProgram();
    builder.blocks = {fx::probeEntry(), {0x999, 1, ""}};
    binary = builder.build();
    expectInside(binary, binary.blockOffsets[1], 8, __LINE__);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_standard_block_accepted);
    RUN_TEST(test_unknown_standard_block);
    RUN_TEST(test_empty_registry_knows_no_block);
    RUN_TEST(test_standard_block_version);
    RUN_TEST(test_second_block_is_checked_too);
    RUN_TEST(test_standard_block_with_a_name);
    RUN_TEST(test_component_accepted);
    RUN_TEST(test_component_name_lengths);
    RUN_TEST(test_component_without_resolver);
    RUN_TEST(test_unknown_component);
    RUN_TEST(test_component_key_of_a_standard_block);
    RUN_TEST(test_component_version);
    RUN_TEST(test_component_name_with_zero_byte);
    RUN_TEST(test_oversized_component_type_is_refused);
    RUN_TEST(test_block_reserved_and_padding);
    RUN_TEST(test_valid_strings);
    RUN_TEST(test_string_capacity);
    RUN_TEST(test_string_longer_than_capacity);
    RUN_TEST(test_string_with_zero_byte);
    RUN_TEST(test_string_reserved_and_padding);
    RUN_TEST(test_second_string_is_checked_too);
    RUN_TEST(test_any_data_value_is_accepted);
    RUN_TEST(test_symbol_area_type_matrix);
    RUN_TEST(test_symbol_unknown_codes);
    RUN_TEST(test_symbol_access);
    RUN_TEST(test_symbol_index_range);
    RUN_TEST(test_symbol_in_an_empty_area);
    RUN_TEST(test_symbol_name_lengths);
    RUN_TEST(test_symbol_name_with_zero_byte);
    RUN_TEST(test_symbol_reserved_and_padding);
    RUN_TEST(test_second_symbol_is_checked_too);
    RUN_TEST(test_many_distinct_symbol_names);
    RUN_TEST(test_duplicate_symbol_names);
    RUN_TEST(test_duplicate_symbol_names_anywhere);
    RUN_TEST(test_symbol_names_sharing_a_prefix);
    RUN_TEST(test_distinct_component_names);
    RUN_TEST(test_duplicate_component_names);
    RUN_TEST(test_same_name_in_both_sections);
    RUN_TEST(test_section_errors_give_a_byte_offset);
    return UNITY_END();
}
