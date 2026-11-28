// Program::load: constants, header, CRC, sizes, truncation and count limits.
#include <plc/config.h>
#include <plc/program.h>
#include <plc/types.h>
#include <unity.h>

#include <cstdio>
#include <string>
#include <vector>

#include "../common/load_check.h"

namespace hdr = pb::header;

void setUp() {}
void tearDown() {}

// A program using every section, written out by hand (CRC computed with zlib).
static const uint8_t kReference[] = {
    // header
    0x45, 0x50, 0x4C, 0x43, 0x01, 0x00, 0x30, 0x00, 0x78, 0x00, 0x00, 0x00, 0xC7, 0xAF, 0xBB, 0xF5,
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x01, 0x00,
    0x01, 0x00, 0x01, 0x00, 0x01, 0x00, 0x02, 0x00, 0x01, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00,
    // code: PUSH 1, STORE Q 1, END
    0x10, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x12, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // blocks: PROBE version 3, component "motor1" of type "Motor" version 2
    0x00, 0x01, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x44, 0x2B, 0x92, 0x0A, 0x02, 0x00, 0x06, 0x00,
    0x6D, 0x6F, 0x74, 0x6F, 0x72, 0x31, 0x00, 0x00,
    // string: capacity 5, "Hi"
    0x05, 0x02, 0x00, 0x00, 0x48, 0x69, 0x00, 0x00,
    // data: -2
    0xFE, 0xFF, 0xFF, 0xFF,
    // symbol: Q 1 BOOL read and write, "Out"
    0x01, 0x00, 0x02, 0x03, 0x01, 0x00, 0x00, 0x00, 0x4F, 0x75, 0x74, 0x00};

static pb::ProgramBuilder referenceBuilder()
{
    pb::ProgramBuilder builder =
        pb::programWith({pb::push(1), pb::store(pb::kQ, 1), pb::end()});
    for (uint8_t i = 0; i < 8; ++i) {
        builder.sourceHash[i] = static_cast<uint8_t>(i + 1);
    }
    builder.inputBits = 1;
    builder.outputBits = 2;
    builder.memoryBits = 3;
    builder.inputWords = 1;
    builder.outputWords = 1;
    builder.blocks = {fx::probeEntry(), fx::motorEntry()};
    builder.strings = {{5, "Hi"}};
    builder.data = {-2};
    builder.symbols = {{pb::kQ, pb::kBool, pb::kExternalWrite, 1, "Out"}};
    return builder;
}

static pb::Binary minimal() { return pb::minimalProgram().build(); }

// A program of exactly 32768 + 4 * extraCells bytes.
static pb::Binary sizedProgram(int extraCells)
{
    std::vector<pb::Instruction> code(3999, pb::ins(pb::op::NOP));
    code.push_back(pb::end());
    pb::ProgramBuilder builder = pb::programWith(code);
    builder.data.assign(static_cast<size_t>(180 + extraCells), 7);
    return builder.build();
}

static void test_config_constants()
{
    TEST_ASSERT_EQUAL_INT(32768, static_cast<int>(plc::kMaxProgramSize));
    TEST_ASSERT_EQUAL_INT(4000, static_cast<int>(plc::kMaxInstructions));
    TEST_ASSERT_EQUAL_INT(256, static_cast<int>(plc::kMaxBits));
    TEST_ASSERT_EQUAL_INT(64, static_cast<int>(plc::kMaxWords));
    TEST_ASSERT_EQUAL_INT(512, static_cast<int>(plc::kMaxDataCells));
    TEST_ASSERT_EQUAL_INT(32, static_cast<int>(plc::kMaxStrings));
    TEST_ASSERT_EQUAL_INT(80, static_cast<int>(plc::kMaxStringCapacity));
    TEST_ASSERT_EQUAL_INT(64, static_cast<int>(plc::kMaxBlocks));
    TEST_ASSERT_EQUAL_INT(16, static_cast<int>(plc::kMaxPins));
    TEST_ASSERT_EQUAL_INT(32, static_cast<int>(plc::kBlockStateSize));
    TEST_ASSERT_EQUAL_INT(256, static_cast<int>(plc::kMaxSymbols));
    TEST_ASSERT_EQUAL_INT(47, static_cast<int>(plc::kMaxNameLength));
    TEST_ASSERT_EQUAL_INT(32, static_cast<int>(plc::kMaxStackDepth));
    TEST_ASSERT_EQUAL_INT(32, static_cast<int>(plc::kMaxBlockTypes));
}

static void test_type_and_area_codes_fit_one_byte()
{
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(sizeof(plc::ValueType)));
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(sizeof(plc::Area)));
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(sizeof(plc::Opcode)));
}

static void test_builder_matches_reference_bytes()
{
    const pb::Binary binary = referenceBuilder().build();
    TEST_ASSERT_EQUAL_UINT32(sizeof(kReference), binary.size());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kReference, binary.bytes.data(), sizeof(kReference));
}

static void test_reference_program_is_accepted()
{
    pb::Binary binary;
    binary.bytes.assign(kReference, kReference + sizeof(kReference));
    EXPECT_ACCEPTED(binary, "reference program");
}

static void test_new_program_is_invalid()
{
    const plc::Program program;
    TEST_ASSERT_FALSE(program.valid());
}

static void test_minimal_program_is_accepted()
{
    TEST_ASSERT_EQUAL_UINT32(56, minimal().size());
    EXPECT_ACCEPTED(minimal(), "single END");
}

static void test_valid_load_after_a_refusal()
{
    plc::Program program;
    const plc::BlockRegistry blocks;
    pb::Binary bad = minimal();
    bad.setU8(hdr::kMagic, 'X');
    bad.fixCrc();
    const pb::Binary good = minimal();
    TEST_ASSERT_FALSE(program.load(bad.bytes.data(), bad.size(), blocks).ok());
    TEST_ASSERT_FALSE(program.valid());
    TEST_ASSERT_TRUE(program.load(good.bytes.data(), good.size(), blocks).ok());
    TEST_ASSERT_TRUE(program.valid());
}

static void test_source_hash_is_opaque()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    for (uint8_t& byte : builder.sourceHash) {
        byte = 0xFF;
    }
    EXPECT_ACCEPTED(builder.build(), "hash of all ones");
}

static void test_unaligned_binary_is_accepted()
{
    const pb::Binary binary = referenceBuilder().build();
    GuardedBuffer buffer;
    for (size_t slack = 0; slack < 4; ++slack) {
        const uint8_t* data = buffer.assign(binary.bytes.data(), binary.size(), slack);
        plc::Program program;
        const plc::LoadResult result = program.load(data, binary.size(), check::loader().blocks,
                                                    &check::loader().resolver);
        TEST_ASSERT_TRUE(result.ok());
        TEST_ASSERT_TRUE(program.valid());
    }
}

static void test_bad_magic()
{
    for (size_t i = 0; i < 4; ++i) {
        pb::Binary binary = minimal();
        binary.setU8(hdr::kMagic + i, static_cast<uint8_t>(binary.u8(i) ^ 0x20));
        binary.fixCrc();
        EXPECT_ERROR(binary, kBadMagic, "one magic byte changed");
    }
}

static void test_bad_format_version()
{
    for (uint16_t version : {0, 2, 0x0100, 0x0101, 0xFFFF}) {
        pb::Binary binary = minimal();
        binary.setU16(hdr::kVersion, version);
        binary.fixCrc();
        EXPECT_ERROR(binary, kBadVersion, "format version");
    }
}

static void test_bad_header_size()
{
    for (uint16_t size : {0, 16, 47, 49, 52, 56, 0x0130, 0xFFFF}) {
        pb::Binary binary = minimal();
        binary.setU16(hdr::kHeaderSize, size);
        binary.fixCrc();
        EXPECT_ERROR(binary, kBadHeader, "header size");
    }
}

static void test_bad_crc()
{
    for (int bit = 0; bit < 32; ++bit) {
        pb::Binary binary = referenceBuilder().build();
        binary.setU32(hdr::kCrc, binary.u32(hdr::kCrc) ^ (1u << bit));
        EXPECT_ERROR(binary, kBadCrc, "CRC bit changed");
    }
    pb::Binary hash = referenceBuilder().build();
    hash.setU8(hdr::kSourceHash, 0x55);
    EXPECT_ERROR(hash, kBadCrc, "hash changed, CRC kept");
    pb::Binary data = referenceBuilder().build();
    data.setU8(data.dataOffset, 0x55);
    EXPECT_ERROR(data, kBadCrc, "data changed, CRC kept");
    pb::Binary last = referenceBuilder().build();
    last.setU8(last.size() - 2, 'X');
    EXPECT_ERROR(last, kBadCrc, "last name byte changed, CRC kept");
}

static void test_every_single_bit_flip_is_refused()
{
    const pb::Binary original = referenceBuilder().build();
    for (size_t bit = 0; bit < original.size() * 8; ++bit) {
        pb::Binary binary = original;
        binary.bytes[bit / 8] = static_cast<uint8_t>(binary.bytes[bit / 8] ^ (1u << (bit % 8)));
        const plc::LoadResult result = check::loader().load(binary.bytes, __LINE__);
        char message[48];
        std::snprintf(message, sizeof(message), "bit %lu accepted",
                      static_cast<unsigned long>(bit));
        TEST_ASSERT_FALSE_MESSAGE(result.ok(), message);
        TEST_ASSERT_FALSE_MESSAGE(check::loader().program.valid(), message);
    }
}

static void test_every_truncation_is_refused()
{
    const pb::Binary original = referenceBuilder().build();
    for (size_t size = 0; size < original.size(); ++size) {
        pb::Binary binary = original;
        binary.bytes.resize(size);
        char what[48];
        std::snprintf(what, sizeof(what), "cut to %lu bytes", static_cast<unsigned long>(size));
        if (size < hdr::kSize) {
            EXPECT_ERROR(binary, kTruncated, what);
        } else {
            check::expectOneOf(binary, {plc::LoadError::kTruncated, plc::LoadError::kBadSize},
                               what, __LINE__);
        }
    }
}

// The size field and CRC are consistent: only the content is cut short.
static void test_every_truncation_with_fixed_size_and_crc()
{
    const pb::Binary original = referenceBuilder().build();
    for (size_t size = hdr::kSize; size < original.size(); ++size) {
        pb::Binary binary = original;
        binary.bytes.resize(size);
        binary.seal();
        char what[64];
        std::snprintf(what, sizeof(what), "section cut at %lu bytes",
                      static_cast<unsigned long>(size));
        EXPECT_ERROR(binary, kTruncated, what);
    }
}

static void test_null_and_empty_input()
{
    plc::Program program;
    const plc::BlockRegistry blocks;
    const plc::LoadResult result = program.load(nullptr, 0, blocks);
    TEST_ASSERT_TRUE(result.error == plc::LoadError::kTruncated);
    TEST_ASSERT_FALSE(program.valid());
}

static void test_total_size_field()
{
    pb::Binary larger = minimal();
    larger.setU32(hdr::kTotalSize, static_cast<uint32_t>(larger.size() + 1));
    larger.fixCrc();
    check::expectOneOf(larger, {plc::LoadError::kBadSize, plc::LoadError::kTruncated},
                       "size field one too large", __LINE__);
    pb::Binary smaller = minimal();
    smaller.setU32(hdr::kTotalSize, static_cast<uint32_t>(smaller.size() - 1));
    smaller.fixCrc();
    EXPECT_ERROR(smaller, kBadSize, "size field one too small");
    for (uint32_t value : {0u, 47u, 48u, 0x00010038u, 0x80000000u, 0xFFFFFFFFu}) {
        pb::Binary binary = minimal();
        binary.setU32(hdr::kTotalSize, value);
        binary.fixCrc();
        check::expectOneOf(binary,
                           {plc::LoadError::kBadSize, plc::LoadError::kTruncated,
                            plc::LoadError::kTooLarge},
                           "wrong size field", __LINE__);
    }
}

static void test_data_after_the_last_section()
{
    for (size_t extra : {1u, 3u, 4u, 8u}) {
        pb::Binary stale = minimal();
        stale.bytes.insert(stale.bytes.end(), extra, 0);
        EXPECT_ERROR(stale, kBadSize, "bytes appended, size field unchanged");
        pb::Binary sealed = stale;
        sealed.seal();
        EXPECT_ERROR(sealed, kBadSize, "bytes after the last section");
    }
    pb::Binary full = referenceBuilder().build();
    full.bytes.insert(full.bytes.end(), 4, 0);
    full.seal();
    EXPECT_ERROR(full, kBadSize, "zeros after the symbols");
}

static void test_maximum_program_size()
{
    const pb::Binary exact = sizedProgram(0);
    TEST_ASSERT_EQUAL_UINT32(32768, exact.size());
    EXPECT_ACCEPTED(exact, "32768 bytes");
    const pb::Binary over = sizedProgram(1);
    TEST_ASSERT_EQUAL_UINT32(32772, over.size());
    EXPECT_ERROR(over, kTooLarge, "32772 bytes");
    pb::Binary byOne = exact;
    byOne.bytes.push_back(0);
    byOne.seal();
    EXPECT_ERROR(byOne, kTooLarge, "32769 bytes");
}

static void test_huge_size_argument_is_refused_without_reading()
{
    const pb::Binary binary = minimal();
    GuardedBuffer buffer;
    const uint8_t* data = buffer.assign(binary.bytes.data(), binary.size());
    plc::Program program;
    const plc::BlockRegistry blocks;
    for (size_t size : {static_cast<size_t>(0x10000), static_cast<size_t>(-1)}) {
        const plc::LoadResult result = program.load(data, size, blocks);
        TEST_ASSERT_TRUE(result.error == plc::LoadError::kTooLarge);
        TEST_ASSERT_FALSE(program.valid());
    }
}

static void test_header_retained_counts()
{
    // At most the declared memory bits and data cells.
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.memoryBits = 3;
    builder.data = {1, 2};
    builder.retainedBits = 3;
    builder.retainedCells = 2;
    const pb::Binary whole = builder.build();
    static plc::Program program;
    const plc::BlockRegistry blocks;
    TEST_ASSERT_TRUE(program.load(whole.bytes.data(), whole.size(), blocks).ok());
    TEST_ASSERT_EQUAL_UINT16(3, program.retainedBitCount());
    TEST_ASSERT_EQUAL_UINT16(2, program.retainedDataCount());
    TEST_ASSERT_EQUAL_HEX32(whole.u32(hdr::kCrc), program.crc());

    builder.retainedBits = 4;
    EXPECT_ERROR(builder.build(), kLimit, "more retained bits than memory bits");
    builder.retainedBits = 3;
    builder.retainedCells = 3;
    EXPECT_ERROR(builder.build(), kLimit, "more retained cells than data cells");

    // A refused load leaves nothing.
    const pb::Binary refused = builder.build();
    TEST_ASSERT_FALSE(program.load(refused.bytes.data(), refused.size(), blocks).ok());
    TEST_ASSERT_EQUAL_UINT16(0, program.retainedBitCount());
    TEST_ASSERT_EQUAL_UINT16(0, program.retainedDataCount());
    TEST_ASSERT_EQUAL_HEX32(0, program.crc());
}

struct AreaCount {
    const char* name;
    uint16_t pb::ProgramBuilder::* field;
    size_t offset;
    uint16_t limit;
};

static const AreaCount kAreaCounts[] = {
    {"input bits", &pb::ProgramBuilder::inputBits, hdr::kInputBits, 256},
    {"output bits", &pb::ProgramBuilder::outputBits, hdr::kOutputBits, 256},
    {"memory bits", &pb::ProgramBuilder::memoryBits, hdr::kMemoryBits, 256},
    {"input words", &pb::ProgramBuilder::inputWords, hdr::kInputWords, 64},
    {"output words", &pb::ProgramBuilder::outputWords, hdr::kOutputWords, 64},
};

static void test_area_count_limits()
{
    for (const AreaCount& area : kAreaCounts) {
        pb::ProgramBuilder builder = pb::minimalProgram();
        builder.*(area.field) = area.limit;
        EXPECT_ACCEPTED(builder.build(), area.name);
        builder.*(area.field) = static_cast<uint16_t>(area.limit + 1);
        EXPECT_ERROR(builder.build(), kLimit, area.name);
        for (uint16_t value : {0x0101 + area.limit, 0x8000, 0xFFFF}) {
            builder.*(area.field) = value;
            EXPECT_ERROR(builder.build(), kLimit, area.name);
        }
    }
}

static void test_data_cell_limit()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.data.assign(512, -1);
    EXPECT_ACCEPTED(builder.build(), "512 data cells");
    builder.data.assign(513, -1);
    EXPECT_ERROR(builder.build(), kLimit, "513 data cells");
}

static void test_string_count_limit()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.strings.assign(32, {80, std::string(80, 'x')});
    EXPECT_ACCEPTED(builder.build(), "32 strings of 80");
    builder.strings.assign(33, {1, ""});
    EXPECT_ERROR(builder.build(), kLimit, "33 strings");
}

static void test_block_instance_limit()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.blocks.assign(64, fx::fullEntry());
    EXPECT_ACCEPTED(builder.build(), "64 blocks");
    builder.blocks.assign(65, fx::fullEntry());
    EXPECT_ERROR(builder.build(), kLimit, "65 blocks");
}

static void test_symbol_limit()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.data.assign(1, 0);
    for (int i = 0; i < 256; ++i) {
        builder.symbols.push_back({pb::kD, pb::kDint, 0, 0, pb::numberedName(i, 47)});
    }
    EXPECT_ACCEPTED(builder.build(), "256 symbols");
    builder.symbols.push_back({pb::kD, pb::kDint, 0, 0, pb::numberedName(256)});
    EXPECT_ERROR(builder.build(), kLimit, "257 symbols");
}

static void test_instruction_limit()
{
    std::vector<pb::Instruction> code(3999, pb::ins(pb::op::NOP));
    code.push_back(pb::end());
    EXPECT_ACCEPTED(pb::programWith(code).build(), "4000 instructions");
    code.insert(code.begin(), pb::ins(pb::op::NOP));
    EXPECT_ERROR(pb::programWith(code).build(), kLimit, "4001 instructions");
}

static void test_zero_instructions()
{
    const pb::Binary binary = pb::programWith({}).build();
    TEST_ASSERT_EQUAL_UINT32(48, binary.size());
    check::expectOneOf(binary, {plc::LoadError::kLimit, plc::LoadError::kMissingEnd},
                       "no instruction", __LINE__);
}

static void test_all_limits_together()
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.inputBits = builder.outputBits = builder.memoryBits = 256;
    builder.inputWords = builder.outputWords = 64;
    builder.data.assign(512, 1);
    builder.strings.assign(32, {80, std::string(80, 's')});
    builder.blocks.assign(64, fx::probeEntry());
    for (int i = 0; i < 256; ++i) {
        builder.symbols.push_back({pb::kS, pb::kString, 0, 31, pb::numberedName(i, 40)});
    }
    const pb::Binary binary = builder.build();
    TEST_ASSERT_TRUE(binary.size() <= 32768);
    EXPECT_ACCEPTED(binary, "all areas at their limits");
}

// A count announces more entries than the file holds.
static void test_section_shorter_than_its_count()
{
    const size_t offsets[] = {hdr::kInstructions, hdr::kBlocks, hdr::kStrings, hdr::kDataCells,
                              hdr::kSymbols};
    for (size_t offset : offsets) {
        pb::Binary binary = minimal();
        binary.setU16(offset, static_cast<uint16_t>(binary.u16(offset) + 1));
        binary.fixCrc();
        char what[48];
        std::snprintf(what, sizeof(what), "count at offset %lu",
                      static_cast<unsigned long>(offset));
        EXPECT_ERROR(binary, kTruncated, what);
    }
}

static void test_huge_section_counts()
{
    const size_t offsets[] = {hdr::kInstructions, hdr::kBlocks, hdr::kStrings, hdr::kDataCells,
                              hdr::kSymbols};
    for (size_t offset : offsets) {
        pb::Binary binary = minimal();
        binary.setU16(offset, 0xFFFF);
        binary.fixCrc();
        check::expectOneOf(binary, {plc::LoadError::kLimit, plc::LoadError::kTruncated},
                           "count 0xFFFF", __LINE__);
    }
}

static void expectText(plc::LoadError error)
{
    const char* text = plc::toString(error);
    TEST_ASSERT_NOT_NULL(text);
    TEST_ASSERT_TRUE(text[0] != '\0');
}

static void test_every_error_has_a_text()
{
    for (int code = 0; code <= static_cast<int>(plc::LoadError::kBusy); ++code) {
        expectText(static_cast<plc::LoadError>(code));
    }
    expectText(plc::LoadError::kTooSlow);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_config_constants);
    RUN_TEST(test_type_and_area_codes_fit_one_byte);
    RUN_TEST(test_builder_matches_reference_bytes);
    RUN_TEST(test_reference_program_is_accepted);
    RUN_TEST(test_new_program_is_invalid);
    RUN_TEST(test_minimal_program_is_accepted);
    RUN_TEST(test_valid_load_after_a_refusal);
    RUN_TEST(test_source_hash_is_opaque);
    RUN_TEST(test_unaligned_binary_is_accepted);
    RUN_TEST(test_bad_magic);
    RUN_TEST(test_bad_format_version);
    RUN_TEST(test_bad_header_size);
    RUN_TEST(test_bad_crc);
    RUN_TEST(test_every_single_bit_flip_is_refused);
    RUN_TEST(test_every_truncation_is_refused);
    RUN_TEST(test_every_truncation_with_fixed_size_and_crc);
    RUN_TEST(test_null_and_empty_input);
    RUN_TEST(test_total_size_field);
    RUN_TEST(test_data_after_the_last_section);
    RUN_TEST(test_maximum_program_size);
    RUN_TEST(test_huge_size_argument_is_refused_without_reading);
    RUN_TEST(test_header_retained_counts);
    RUN_TEST(test_area_count_limits);
    RUN_TEST(test_data_cell_limit);
    RUN_TEST(test_string_count_limit);
    RUN_TEST(test_block_instance_limit);
    RUN_TEST(test_symbol_limit);
    RUN_TEST(test_instruction_limit);
    RUN_TEST(test_zero_instructions);
    RUN_TEST(test_all_limits_together);
    RUN_TEST(test_section_shorter_than_its_count);
    RUN_TEST(test_huge_section_counts);
    RUN_TEST(test_every_error_has_a_text);
    return UNITY_END();
}
