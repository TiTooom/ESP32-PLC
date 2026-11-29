// Random inputs on Program::load. Every accepted program is then run.
// Each case derives from (seed, phase, iteration), so a failure can be replayed.
// The binary is read from a buffer that ends right before an inaccessible page.
#include <plc/memory.h>
#include <plc/program.h>
#include <plc/vm.h>
#include <unity.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "../common/guarded_buffer.h"
#include "../common/program_builder.h"
#include "../common/random.h"
#include "../common/test_blocks.h"

namespace op = pb::op;
namespace hdr = pb::header;

static uint32_t seed = 0;
static uint32_t currentPhase = 0;
static uint32_t currentIteration = 0;

static plc::BlockRegistry registry;
static fx::FakeResolver resolver;
static plc::Program program;
static GuardedBuffer buffer;
static const uint8_t* loaded = nullptr;  // the binary given to the last load

static struct {
    uint8_t front[256];
    plc::Memory memory;
    uint8_t back[256];
} guarded;

void setUp() {}
void tearDown() {}

// A trap, assertion or access violation ends the process: say which case caused it.
static void onCrash(int number)
{
    std::printf("\nCRASH signal %d: seed 0x%08lX, phase %lu, iteration %lu\n", number,
                static_cast<unsigned long>(seed), static_cast<unsigned long>(currentPhase),
                static_cast<unsigned long>(currentIteration));
    std::fflush(stdout);
    std::_Exit(70);
}

static const char* where()
{
    static char text[96];
    std::snprintf(text, sizeof(text), "seed 0x%08lX, phase %lu, iteration %lu",
                  static_cast<unsigned long>(seed), static_cast<unsigned long>(currentPhase),
                  static_cast<unsigned long>(currentIteration));
    return text;
}

static Rng caseRng(uint32_t phase, uint32_t iteration)
{
    currentPhase = phase;
    currentIteration = iteration;
    uint32_t mixed = seed ^ (phase * 0x9E3779B9u) ^ (iteration * 0x85EBCA6Bu);
    mixed ^= mixed >> 16;
    mixed *= 0x7FEB352Du;
    Rng rng(mixed ^ (mixed >> 15));
    rng.next();
    return rng;
}

static int32_t interestingValue(Rng& rng)
{
    static const int32_t values[] = {0,          1,          -1,        2,         3,
                                     31,         32,         33,        63,        64,
                                     255,        256,        32767,     32768,     -32768,
                                     -32769,     65535,      65536,     INT32_MAX, INT32_MIN,
                                     0x3F800000, 0x7F800000, 0x7FC00000, 0x7F7FFFFF,
                                     static_cast<int>(0xFF800000u), 0x4F000000};
    if (rng.percent(25)) {
        return static_cast<int32_t>(rng.next());
    }
    return values[rng.below(sizeof(values) / sizeof(values[0]))];
}

// ---- independent checks on an accepted binary

static uint16_t read16(const std::vector<uint8_t>& bytes, size_t at)
{
    return static_cast<uint16_t>(bytes[at] | (bytes[at + 1] << 8));
}

static uint32_t read32(const std::vector<uint8_t>& bytes, size_t at)
{
    return static_cast<uint32_t>(read16(bytes, at)) |
           (static_cast<uint32_t>(read16(bytes, at + 2)) << 16);
}

static void checkAcceptedBinary(const pb::Binary& binary)
{
    const std::vector<uint8_t>& bytes = binary.bytes;
    TEST_ASSERT_TRUE_MESSAGE(bytes.size() >= 56 && bytes.size() <= 32768, where());
    TEST_ASSERT_TRUE_MESSAGE(std::memcmp(bytes.data(), "EPLC", 4) == 0, where());
    TEST_ASSERT_TRUE_MESSAGE(read16(bytes, hdr::kVersion) == 1, where());
    TEST_ASSERT_TRUE_MESSAGE(read16(bytes, hdr::kHeaderSize) == 48, where());
    TEST_ASSERT_TRUE_MESSAGE(read32(bytes, hdr::kTotalSize) == bytes.size(), where());
    TEST_ASSERT_TRUE_MESSAGE(read32(bytes, hdr::kCrc) == binary.computeCrc(), where());
    TEST_ASSERT_TRUE_MESSAGE(
        read16(bytes, hdr::kRetainedBits) <= read16(bytes, hdr::kMemoryBits), where());
    TEST_ASSERT_TRUE_MESSAGE(
        read16(bytes, hdr::kRetainedCells) <= read16(bytes, hdr::kDataCells), where());
    const struct {
        size_t offset;
        uint16_t limit;
    } counts[] = {{hdr::kInputBits, 256},  {hdr::kOutputBits, 256}, {hdr::kMemoryBits, 256},
                  {hdr::kInputWords, 64},  {hdr::kOutputWords, 64}, {hdr::kDataCells, 512},
                  {hdr::kStrings, 32},     {hdr::kBlocks, 64},      {hdr::kSymbols, 256},
                  {hdr::kInstructions, 4000}};
    for (const auto& count : counts) {
        TEST_ASSERT_TRUE_MESSAGE(read16(bytes, count.offset) <= count.limit, where());
    }
    const size_t instructions = read16(bytes, hdr::kInstructions);
    TEST_ASSERT_TRUE_MESSAGE(instructions >= 1, where());
    TEST_ASSERT_TRUE_MESSAGE(bytes.size() >= 48 + 8 * instructions, where());
    std::set<uint8_t> counters;
    for (size_t i = 0; i < instructions; ++i) {
        const size_t at = pb::Binary::instructionOffset(i);
        const uint8_t code = bytes[at];
        bool known = false;
        for (const pb::OpInfo& info : pb::kOps) {
            known = known || info.code == code;
        }
        TEST_ASSERT_TRUE_MESSAGE(known, where());
        if (code == op::JMP || code == op::JZ) {
            const int64_t target = static_cast<int32_t>(read32(bytes, at + 4));
            TEST_ASSERT_TRUE_MESSAGE(target > static_cast<int64_t>(i) &&
                                         target < static_cast<int64_t>(instructions),
                                     where());
        }
        if (code == op::LOOP) {
            const int64_t target = static_cast<int32_t>(read32(bytes, at + 4));
            TEST_ASSERT_TRUE_MESSAGE(target >= 0 && target < static_cast<int64_t>(i), where());
            TEST_ASSERT_TRUE_MESSAGE(
                bytes[at + 1] < 64 && counters.insert(bytes[at + 1]).second, where());
        }
    }
    TEST_ASSERT_TRUE_MESSAGE(bytes[pb::Binary::instructionOffset(instructions - 1)] == op::END,
                             where());
}

static size_t padded(size_t length) { return (length + 3) / 4 * 4; }

// A name of the file, which must not contain a zero byte.
static std::string nameAt(const std::vector<uint8_t>& bytes, size_t at, size_t length)
{
    TEST_ASSERT_TRUE_MESSAGE(length <= 47 && at + length <= bytes.size(), where());
    const std::string name(reinterpret_cast<const char*>(bytes.data()) + at, length);
    TEST_ASSERT_TRUE_MESSAGE(name.find('\0') == std::string::npos, where());
    return name;
}

// Walks the sections on its own: names are valid and unique, the file ends after the
// last symbol, and the accessors and the reset memory agree with the bytes.
static void checkSections(const pb::Binary& binary)
{
    const std::vector<uint8_t>& bytes = binary.bytes;
    size_t at = 48 + 8 * static_cast<size_t>(read16(bytes, hdr::kInstructions));
    std::set<std::string> components;
    for (size_t i = 0; i < read16(bytes, hdr::kBlocks); ++i) {
        TEST_ASSERT_TRUE_MESSAGE(at + 8 <= bytes.size(), where());
        const size_t length = bytes[at + 6];
        const std::string name = nameAt(bytes, at + 8, length);
        if (length != 0) {
            TEST_ASSERT_TRUE_MESSAGE(components.insert(name).second, where());
        }
        TEST_ASSERT_TRUE_MESSAGE(program.isComponent(i) == (length != 0), where());
        at += 8 + padded(length);
    }
    const size_t strings = read16(bytes, hdr::kStrings);
    for (size_t i = 0; i < strings; ++i) {
        TEST_ASSERT_TRUE_MESSAGE(at + 4 <= bytes.size(), where());
        const size_t length = bytes[at + 1];
        TEST_ASSERT_TRUE_MESSAGE(at + 4 + length <= bytes.size(), where());
        const plc::StringSlot& slot = guarded.memory.strings[i];
        TEST_ASSERT_TRUE_MESSAGE(slot.capacity == bytes[at] && slot.length == length, where());
        TEST_ASSERT_TRUE_MESSAGE(
            length == 0 || std::memcmp(slot.text, &bytes[at + 4], length) == 0, where());
        at += 4 + padded(length);
    }
    const size_t data = read16(bytes, hdr::kDataCells);
    for (size_t i = 0; i < data; ++i) {
        TEST_ASSERT_TRUE_MESSAGE(at + 4 <= bytes.size(), where());
        TEST_ASSERT_TRUE_MESSAGE(
            static_cast<uint32_t>(guarded.memory.data[i]) == read32(bytes, at), where());
        at += 4;
    }
    std::set<std::string> symbols;
    TEST_ASSERT_TRUE_MESSAGE(program.symbolCount() == read16(bytes, hdr::kSymbols), where());
    for (size_t i = 0; i < read16(bytes, hdr::kSymbols); ++i) {
        TEST_ASSERT_TRUE_MESSAGE(at + 8 <= bytes.size(), where());
        const size_t length = bytes[at + 3];
        TEST_ASSERT_TRUE_MESSAGE(length >= 1, where());
        TEST_ASSERT_TRUE_MESSAGE(symbols.insert(nameAt(bytes, at + 8, length)).second, where());
        // Symbol i is the i-th of the file.
        const plc::SymbolInfo info = program.symbol(i);
        TEST_ASSERT_TRUE_MESSAGE(
            reinterpret_cast<const uint8_t*>(info.name) == loaded + at + 8, where());
        TEST_ASSERT_TRUE_MESSAGE(info.nameLength == length &&
                                     info.index == read16(bytes, at + 4),
                                 where());
        at += 8 + padded(length);
    }
    TEST_ASSERT_TRUE_MESSAGE(at == bytes.size(), where());
}

static void checkMemoryAfterRun(const std::vector<uint8_t>& bytes)
{
    const plc::Memory& memory = guarded.memory;
    for (size_t i = 0; i < sizeof(guarded.front); ++i) {
        TEST_ASSERT_TRUE_MESSAGE(guarded.front[i] == 0xC3 && guarded.back[i] == 0xC3, where());
    }
    const size_t outputBits = read16(bytes, hdr::kOutputBits);
    const size_t memoryBits = read16(bytes, hdr::kMemoryBits);
    const size_t outputWords = read16(bytes, hdr::kOutputWords);
    const size_t data = read16(bytes, hdr::kDataCells);
    const size_t strings = read16(bytes, hdr::kStrings);
    const size_t blocks = read16(bytes, hdr::kBlocks);
    bool good = true;
    for (size_t i = 0; i < 256; ++i) {
        good = good && memory.output.bits[i] <= (i < outputBits ? 1 : 0);
        good = good && memory.memoryBits[i] <= (i < memoryBits ? 1 : 0);
    }
    TEST_ASSERT_TRUE_MESSAGE(good, where());
    for (size_t i = outputWords; i < 64; ++i) {
        good = good && memory.output.words[i] == 0;
    }
    for (size_t i = data; i < 512; ++i) {
        good = good && memory.data[i] == 0;
    }
    for (size_t i = blocks; i < 64; ++i) {
        for (size_t pin = 0; pin < 8; ++pin) {
            good = good && memory.pins[i][pin] == 0;
        }
    }
    TEST_ASSERT_TRUE_MESSAGE(good, where());
    for (size_t i = 0; i < 32; ++i) {
        const plc::StringSlot& slot = memory.strings[i];
        if (i < strings) {
            TEST_ASSERT_TRUE_MESSAGE(slot.capacity >= 1 && slot.capacity <= 80, where());
            TEST_ASSERT_TRUE_MESSAGE(slot.length <= slot.capacity, where());
            TEST_ASSERT_TRUE_MESSAGE(slot.text[slot.length] == '\0', where());
            TEST_ASSERT_TRUE_MESSAGE(std::strlen(slot.text) == slot.length, where());
        } else {
            TEST_ASSERT_TRUE_MESSAGE(slot.capacity == 0 && slot.length == 0, where());
        }
    }
}

static void runAccepted(const pb::Binary& binary, Rng& rng)
{
    checkAcceptedBinary(binary);
    plc::Memory& memory = guarded.memory;
    memory.reset(program);
    checkSections(binary);
    for (uint8_t& bit : memory.input.bits) {
        bit = rng.percent(90) ? static_cast<uint8_t>(rng.below(2)) : rng.byte();
    }
    for (int16_t& word : memory.input.words) {
        word = static_cast<int16_t>(rng.next());
    }
    const plc::InputImage input = memory.input;
    const uint16_t instructions = read16(binary.bytes, hdr::kInstructions);
    for (int scan = 0; scan < 3; ++scan) {
        const plc::ExecResult result = plc::run(program, memory, rng.next());
        // kInternal would mean that the validator accepted something unsafe.
        TEST_ASSERT_TRUE_MESSAGE(result.error == plc::ExecError::kNone ||
                                     result.error == plc::ExecError::kDivisionByZero ||
                                     result.error == plc::ExecError::kInvalidReal ||
                                     result.error == plc::ExecError::kLoopLimit,
                                 where());
        if (!result.ok()) {
            TEST_ASSERT_TRUE_MESSAGE(result.instruction < instructions, where());
        }
        TEST_ASSERT_TRUE_MESSAGE(
            std::memcmp(input.bits, memory.input.bits, sizeof(input.bits)) == 0 &&
                std::memcmp(input.words, memory.input.words, sizeof(input.words)) == 0,
            where());
        checkMemoryAfterRun(binary.bytes);
    }
    TEST_ASSERT_TRUE_MESSAGE(fx::componentSteps == 0, where());
}

static bool loadExact(const std::vector<uint8_t>& bytes)
{
    loaded = buffer.assignFast(bytes.data(), bytes.size());
    const plc::LoadResult result = program.load(loaded, bytes.size(), registry, &resolver);
    TEST_ASSERT_TRUE_MESSAGE(result.ok() == program.valid(), where());
    TEST_ASSERT_TRUE_MESSAGE(result.ok() == (result.error == plc::LoadError::kNone), where());
    TEST_ASSERT_TRUE_MESSAGE(static_cast<int>(result.error) <=
                                 static_cast<int>(plc::LoadError::kStackMismatch),
                             where());
    return result.ok();
}

// ---- random valid programs

class Generator {
public:
    explicit Generator(Rng& source) : rng(source) {}

    pb::ProgramBuilder make()
    {
        builder = pb::ProgramBuilder();
        names.clear();
        builder.inputBits = count(256);
        builder.outputBits = count(256);
        builder.memoryBits = count(256);
        builder.inputWords = count(64);
        builder.outputWords = count(64);
        for (uint16_t i = count(512); i > 0; --i) {
            builder.data.push_back(interestingValue(rng));
        }
        for (uint16_t i = count(32); i > 0; --i) {
            const uint8_t capacity = static_cast<uint8_t>(1 + rng.below(80));
            builder.strings.push_back({capacity, text(rng.below(capacity + 1u))});
        }
        for (uint16_t i = count(64); i > 0; --i) {
            const uint32_t kind = rng.below(3);
            // Component instance names are unique.
            const std::string instance = "motor" + std::to_string(builder.blocks.size());
            builder.blocks.push_back(kind == 0   ? fx::probeEntry()
                                     : kind == 1 ? fx::fullEntry()
                                                 : fx::motorEntry(instance));
        }
        for (uint16_t i = count(40); i > 0; --i) {
            addSymbol();
        }
        depth = 0;
        const int budget = static_cast<int>(rng.percent(5) ? 300 : 1 + rng.below(40));
        body(budget, 0, 0);
        builder.code.push_back(pb::end());
        return builder;
    }

private:
    Rng& rng;
    pb::ProgramBuilder builder;
    std::set<std::string> names;
    int depth = 0;

    uint16_t count(uint16_t limit)
    {
        const uint32_t kind = rng.below(100);
        if (kind < 15) {
            return 0;
        }
        if (kind < 18) {
            return limit;
        }
        return static_cast<uint16_t>(1 + rng.below(limit < 6 ? limit : 6));
    }

    std::string text(uint32_t length)
    {
        std::string result;
        for (uint32_t i = 0; i < length; ++i) {
            result.push_back(static_cast<char>(1 + rng.below(255)));
        }
        return result;
    }

    uint16_t areaCount(uint8_t area) const
    {
        switch (area) {
            case pb::kI: return builder.inputBits;
            case pb::kQ: return builder.outputBits;
            case pb::kM: return builder.memoryBits;
            case pb::kIW: return builder.inputWords;
            case pb::kQW: return builder.outputWords;
            case pb::kD: return static_cast<uint16_t>(builder.data.size());
            default: return static_cast<uint16_t>(builder.strings.size());
        }
    }

    void addSymbol()
    {
        const uint8_t area = static_cast<uint8_t>(rng.below(7));
        if (areaCount(area) == 0) {
            return;
        }
        uint8_t type = pb::kBool;
        if (area == pb::kIW || area == pb::kQW) {
            type = pb::kInt;
        } else if (area == pb::kD) {
            type = static_cast<uint8_t>(rng.below(5));
        } else if (area == pb::kS) {
            type = pb::kString;
        }
        const bool readOnly = area == pb::kI || area == pb::kIW;
        const std::string name = text(1 + rng.below(rng.percent(30) ? 2 : 47));
        if (!names.insert(name).second) {
            return;
        }
        builder.symbols.push_back({area, type,
                                   static_cast<uint8_t>(rng.below(readOnly ? 2 : 3)),
                                   static_cast<uint16_t>(rng.below(areaCount(area))), name});
    }

    void emit(const pb::Instruction& instruction, int change)
    {
        builder.code.push_back(instruction);
        depth += change;
    }

    // Emits instructions that never go below `floor` and end at `floor`.
    void body(int budget, int floor, int nesting)
    {
        while (budget-- > 0) {
            const uint32_t kind = rng.below(100);
            if (kind < 6 && nesting < 4 && depth < 31) {
                emit(pb::push(static_cast<int32_t>(rng.below(2))), 1);
                const size_t branch = builder.code.size();
                emit(pb::jz(0), -1);
                body(static_cast<int>(rng.below(6)), depth, nesting + 1);
                builder.code[branch].c = static_cast<int32_t>(builder.code.size());
            } else if (kind < 10 && depth < 31) {
                emit(pb::push(static_cast<int32_t>(rng.below(2))), 1);
                const size_t branch = builder.code.size();
                emit(pb::jz(0), -1);
                emit(pb::push(interestingValue(rng)), 1);
                const size_t skip = builder.code.size();
                emit(pb::jmp(0), 0);
                builder.code[branch].c = static_cast<int32_t>(builder.code.size());
                depth -= 1;  // the else path starts without the value
                emit(pb::push(interestingValue(rng)), 1);
                builder.code[skip].c = static_cast<int32_t>(builder.code.size());
            } else if (kind < 12) {
                while (depth < 32) {
                    emit(pb::push(interestingValue(rng)), 1);
                }
            } else if (kind < 40 && depth < 32) {
                emit(pb::push(interestingValue(rng)), 1);
            } else {
                simple(floor);
            }
        }
        while (depth > floor) {
            emit(pb::ins(op::DROP), -1);
        }
    }

    // One random instruction other than a jump or END, if its needs are met.
    void simple(int floor)
    {
        const pb::OpInfo& info = pb::kOps[rng.below(sizeof(pb::kOps) / sizeof(pb::kOps[0]))];
        const int change = info.pushes - info.pops;
        if (info.code == op::END || info.code == op::JMP || info.code == op::JZ ||
            info.code == op::LOOP || depth - floor < info.pops || depth + change > 32) {
            return;
        }
        pb::Instruction instruction = pb::ins(info.code);
        const uint16_t strings = static_cast<uint16_t>(builder.strings.size());
        if (info.code == op::PUSH) {
            instruction.c = interestingValue(rng);
        } else if (info.code == op::LOAD || info.code == op::STORE) {
            static const uint8_t writable[] = {pb::kQ, pb::kM, pb::kQW, pb::kD};
            const uint8_t area = info.code == op::LOAD ? static_cast<uint8_t>(rng.below(6))
                                                       : writable[rng.below(4)];
            if (areaCount(area) == 0) {
                return;
            }
            instruction = pb::ins(info.code, area, index(areaCount(area)));
        } else if (info.code == op::SETPIN || info.code == op::GETPIN) {
            if (builder.blocks.empty()) {
                return;
            }
            const uint16_t instance = index(static_cast<uint16_t>(builder.blocks.size()));
            const bool input = info.code == op::SETPIN;
            const uint32_t key = builder.blocks[instance].typeKey;
            uint8_t first = 0;
            uint8_t pins = 0;
            if (key == fx::kProbeKey) {
                first = input ? 0 : 2;
                pins = input ? 2 : 3;
            } else if (key == fx::kFullKey) {
                first = input ? 0 : 4;
                pins = 4;
            } else {
                first = input ? 0 : 1;
                pins = 1;
            }
            instruction =
                pb::ins(info.code, static_cast<uint8_t>(first + rng.below(pins)), instance);
        } else if (info.code == op::CALL) {
            if (builder.blocks.empty()) {
                return;
            }
            const uint16_t instance = index(static_cast<uint16_t>(builder.blocks.size()));
            if (!builder.blocks[instance].name.empty()) {
                return;
            }
            instruction = pb::call(instance);
        } else if (info.code == op::SCOPY || info.code == op::SEQ) {
            if (strings == 0) {
                return;
            }
            instruction = pb::ins(info.code, 0, index(strings), index(strings));
        }
        emit(instruction, change);
    }

    uint16_t index(uint16_t count_)
    {
        if (rng.percent(20)) {
            return static_cast<uint16_t>(count_ - 1);
        }
        return static_cast<uint16_t>(rng.below(count_));
    }
};

static void test_random_valid_programs_are_accepted_and_run()
{
    for (uint32_t i = 0; i < 5000; ++i) {
        Rng rng = caseRng(1, i);
        const pb::Binary binary = Generator(rng).make().build();
        if (binary.size() > 32768) {
            continue;
        }
        TEST_ASSERT_TRUE_MESSAGE(loadExact(binary.bytes), where());
        runAccepted(binary, rng);
    }
}

// ---- mutated programs

static void mutate(pb::Binary& binary, Rng& rng)
{
    std::vector<uint8_t>& bytes = binary.bytes;
    const uint32_t edits = 1 + (rng.percent(60) ? 0 : rng.below(5));
    for (uint32_t edit = 0; edit < edits; ++edit) {
        if (bytes.size() < 16) {
            return;
        }
        const size_t at = rng.below(static_cast<uint32_t>(bytes.size()));
        switch (rng.below(10)) {
            case 0:
                bytes[at] = static_cast<uint8_t>(bytes[at] ^ (1u << rng.below(8)));
                break;
            case 1:
                bytes[at] = static_cast<uint8_t>(interestingValue(rng));
                break;
            case 2: {  // a header count
                const size_t offset = hdr::kInputBits + 2 * rng.below(10);
                if (bytes.size() >= hdr::kSize) {
                    const uint16_t value =
                        rng.percent(60)
                            ? static_cast<uint16_t>(binary.u16(offset) + rng.below(5) - 2)
                            : static_cast<uint16_t>(interestingValue(rng));
                    binary.setU16(offset, value);
                }
                break;
            }
            case 3:
            case 4: {  // one field of one instruction
                if (bytes.size() < hdr::kSize + pb::kInstructionSize) {
                    break;
                }
                size_t instructions = binary.u16(hdr::kInstructions);
                const size_t room = (bytes.size() - hdr::kSize) / pb::kInstructionSize;
                if (instructions > room) {
                    instructions = room;
                }
                if (instructions == 0) {
                    break;
                }
                const uint32_t chosen = rng.below(static_cast<uint32_t>(instructions));
                const size_t start = pb::Binary::instructionOffset(chosen);
                switch (rng.below(4)) {
                    case 0:
                        binary.setU8(start,
                                     pb::kOps[rng.below(sizeof(pb::kOps) / sizeof(pb::kOps[0]))]
                                         .code);
                        break;
                    case 1:
                        binary.setU8(start + 1, static_cast<uint8_t>(rng.below(10)));
                        break;
                    case 2:
                        binary.setU16(start + 2, rng.percent(70)
                                                     ? static_cast<uint16_t>(rng.below(70))
                                                     : static_cast<uint16_t>(
                                                           interestingValue(rng)));
                        break;
                    default:
                        binary.setU32(start + 4,
                                      rng.percent(60)
                                          ? chosen + rng.below(7) - 3
                                          : static_cast<uint32_t>(interestingValue(rng)));
                        break;
                }
                break;
            }
            case 5:  // cut the end
                bytes.resize(bytes.size() - 1 - rng.below(rng.percent(80) ? 8 : 15));
                break;
            case 6:  // add bytes at the end
                for (uint32_t n = 1 + rng.below(16); n > 0; --n) {
                    bytes.push_back(rng.percent(50) ? 0 : rng.byte());
                }
                break;
            case 7:  // a 32-bit value anywhere
                if (at + 4 <= bytes.size()) {
                    binary.setU32(at, static_cast<uint32_t>(interestingValue(rng)));
                }
                break;
            case 8: {  // give a symbol the name of another
                if (binary.symbolOffsets.size() < 2) {
                    break;
                }
                const uint32_t count = static_cast<uint32_t>(binary.symbolOffsets.size());
                const size_t source = binary.symbolOffsets[rng.below(count)];
                const size_t target = binary.symbolOffsets[rng.below(count)];
                if (source + 8 > bytes.size() || target + 8 > bytes.size()) {
                    break;
                }
                const size_t length = bytes[source + 3];
                if (padded(length) != padded(bytes[target + 3]) ||
                    source + 8 + padded(length) > bytes.size() ||
                    target + 8 + padded(length) > bytes.size()) {
                    break;
                }
                bytes[target + 3] = bytes[source + 3];
                for (size_t n = 0; n < padded(length); ++n) {
                    bytes[target + 8 + n] = bytes[source + 8 + n];
                }
                break;
            }
            default: {  // copy a piece over another
                const size_t from = rng.below(static_cast<uint32_t>(bytes.size()));
                for (size_t n = 0; n < 8 && at + n < bytes.size() && from + n < bytes.size();
                     ++n) {
                    bytes[at + n] = bytes[from + n];
                }
                break;
            }
        }
    }
}

static void test_mutated_programs()
{
    uint32_t accepted = 0;
    for (uint32_t i = 0; i < 60000; ++i) {
        Rng rng = caseRng(2, i);
        pb::Binary binary = Generator(rng).make().build();
        mutate(binary, rng);
        if (binary.size() >= 16 && rng.percent(97)) {
            if (rng.percent(97)) {
                binary.fixSize();
            }
            binary.fixCrc();
        }
        if (loadExact(binary.bytes)) {
            ++accepted;
            runAccepted(binary, rng);
        }
    }
    std::printf("mutated programs accepted: %lu\n", static_cast<unsigned long>(accepted));
    TEST_ASSERT_TRUE_MESSAGE(accepted > 1000, "too few mutants reach the virtual machine");
}

// ---- random bytes

static void test_random_bytes()
{
    std::vector<uint8_t> bytes;
    for (uint32_t i = 0; i < 20000; ++i) {
        Rng rng = caseRng(3, i);
        bytes.resize(rng.percent(1) ? rng.below(40000) : rng.below(200));
        for (uint8_t& byte : bytes) {
            byte = rng.byte();
        }
        TEST_ASSERT_FALSE_MESSAGE(loadExact(bytes), where());
    }
}

// Correct magic, version, sizes and CRC; counts and content are random.
static void test_random_content_behind_a_valid_header()
{
    for (uint32_t i = 0; i < 60000; ++i) {
        Rng rng = caseRng(4, i);
        pb::Binary binary = pb::minimalProgram().build();
        binary.bytes.resize(hdr::kSize);
        const uint32_t size = rng.percent(1) ? rng.below(32000) : rng.below(160);
        const uint32_t zeroes = rng.below(101);
        for (uint32_t n = 0; n < size; ++n) {
            binary.bytes.push_back(rng.percent(zeroes) ? 0 : rng.byte());
        }
        for (size_t offset = hdr::kInputBits; offset < hdr::kRetainedBits; offset += 2) {
            const uint16_t value = rng.percent(90) ? static_cast<uint16_t>(rng.below(4))
                                                   : static_cast<uint16_t>(rng.next());
            binary.setU16(offset, rng.percent(40) ? 0 : value);
        }
        binary.seal();
        if (loadExact(binary.bytes)) {
            runAccepted(binary, rng);
        }
    }
}

// ---- random code against a reference model of the code rules

// Resources of the random code: two of everything, a probe and a component.
static bool referenceAccepts(const std::vector<pb::Instruction>& code)
{
    const int count = static_cast<int>(code.size());
    std::vector<int> depth(code.size(), -1);
    std::set<uint8_t> counters;
    depth[0] = 0;
    for (int i = 0; i < count; ++i) {
        const pb::Instruction& x = code[static_cast<size_t>(i)];
        const pb::OpInfo* info = nullptr;
        for (const pb::OpInfo& candidate : pb::kOps) {
            if (candidate.code == x.opcode) {
                info = &candidate;
            }
        }
        if (info == nullptr || depth[static_cast<size_t>(i)] < 0) {
            return false;
        }
        if ((!info->usesA && x.a != 0) || (!info->usesB && x.b != 0) ||
            (!info->usesC && x.c != 0)) {
            return false;
        }
        const bool twoStrings = x.b < 2 && x.c >= 0 && x.c < 2;
        switch (x.opcode) {
            case op::LOAD:
                if (x.a > 5 || x.b >= 2) return false;
                break;
            case op::STORE:
                if (!(x.a == 1 || x.a == 2 || x.a == 4 || x.a == 5) || x.b >= 2) return false;
                break;
            case op::SETPIN:
                if (!((x.b == 0 && x.a < 2) || (x.b == 1 && x.a == 0))) return false;
                break;
            case op::GETPIN:
                if (!((x.b == 0 && x.a >= 2 && x.a < 5) || (x.b == 1 && x.a == 1))) return false;
                break;
            case op::CALL:
                if (x.b != 0) return false;
                break;
            case op::SCOPY:
            case op::SEQ:
                if (!twoStrings) return false;
                break;
            default:
                break;
        }
        int after = depth[static_cast<size_t>(i)] - info->pops;
        if (after < 0) {
            return false;
        }
        after += info->pushes;
        if (after > 32) {
            return false;
        }
        if (x.opcode == op::END) {
            if (after != 0) return false;
            continue;
        }
        std::vector<int> next;
        if (x.opcode == op::JMP || x.opcode == op::JZ) {
            if (x.c <= i || x.c >= count) return false;
            next.push_back(x.c);
        }
        if (x.opcode == op::LOOP) {
            if (x.c < 0 || x.c >= i || x.a >= 64 || !counters.insert(x.a).second) return false;
            next.push_back(x.c);
        }
        if (x.opcode != op::JMP && x.opcode != op::LOOP) {
            if (i + 1 >= count) return false;
            next.push_back(i + 1);
        }
        for (int target : next) {
            int& known = depth[static_cast<size_t>(target)];
            if (known >= 0 && known != after) return false;
            known = after;
        }
    }
    return code.back().opcode == op::END;
}

static std::vector<pb::Instruction> randomCode(Rng& rng)
{
    const uint32_t length = rng.percent(3) ? 30 + rng.below(60) : 1 + rng.below(12);
    std::vector<pb::Instruction> code;
    int depth = rng.percent(3) ? 31 : 0;
    for (int i = 0; i < depth; ++i) {
        code.push_back(pb::push(i));
    }
    for (uint32_t n = 0; n < length; ++n) {
        const pb::OpInfo* info = nullptr;
        for (int attempt = 0; attempt < 8; ++attempt) {
            info = &pb::kOps[rng.below(sizeof(pb::kOps) / sizeof(pb::kOps[0]))];
            if (info->pops <= depth || rng.percent(2)) {
                break;
            }
        }
        pb::Instruction x = pb::ins(info->code);
        if (info->usesA) {
            x.a = static_cast<uint8_t>(rng.below(info->code == op::LOAD ||
                                                         info->code == op::STORE
                                                     ? 7
                                                     : 6));
        }
        if (info->usesB) {
            x.b = static_cast<uint16_t>(rng.percent(95) ? rng.below(2) : 2);
        }
        if (info->usesC) {
            x.c = static_cast<int32_t>(rng.percent(95) ? rng.below(2) : 2);
        }
        if (info->code == op::JMP || info->code == op::JZ) {
            const int32_t here = static_cast<int32_t>(code.size());
            x.c = here + (rng.percent(95) ? 1 + static_cast<int32_t>(rng.below(4))
                                          : static_cast<int32_t>(rng.below(3)) - 2);
        }
        if (info->code == op::LOOP) {
            const int32_t here = static_cast<int32_t>(code.size());
            x.a = static_cast<uint8_t>(rng.percent(95) ? rng.below(12) : 60 + rng.below(8));
            x.c = rng.percent(95) ? here - 1 - static_cast<int32_t>(rng.below(4))
                                  : here + static_cast<int32_t>(rng.below(3)) - 1;
        }
        if (rng.percent(1)) {
            x.a = static_cast<uint8_t>(x.a + 1);
        }
        code.push_back(x);
        depth += info->pushes - info->pops;
        if (depth < 0) {
            depth = 0;
        }
    }
    while (depth > 0 && rng.percent(97)) {
        code.push_back(pb::ins(op::DROP));
        --depth;
    }
    if (rng.percent(97)) {
        code.push_back(pb::end());
    }
    return code;
}

static void test_random_code_matches_the_rules()
{
    uint32_t accepted = 0;
    const uint32_t rounds = 100000;
    for (uint32_t i = 0; i < rounds; ++i) {
        Rng rng = caseRng(5, i);
        pb::ProgramBuilder builder = pb::programWith(randomCode(rng));
        builder.inputBits = builder.outputBits = builder.memoryBits = 2;
        builder.inputWords = builder.outputWords = 2;
        builder.data = {interestingValue(rng), interestingValue(rng)};
        builder.strings = {{3, "ab"}, {1, ""}};
        builder.blocks = {fx::probeEntry(), fx::motorEntry()};
        const pb::Binary binary = builder.build();
        const bool expected = referenceAccepts(builder.code);
        const bool actual = loadExact(binary.bytes);
        TEST_ASSERT_TRUE_MESSAGE(expected == actual, where());
        if (actual) {
            ++accepted;
            runAccepted(binary, rng);
        }
    }
    std::printf("random code accepted: %lu of %lu\n", static_cast<unsigned long>(accepted),
                static_cast<unsigned long>(rounds));
    TEST_ASSERT_TRUE(accepted > rounds / 20);
    TEST_ASSERT_TRUE(accepted < rounds - rounds / 20);
}

// ---- unique names, compared with a set

// Short names from a few letters, so that duplicates and shared prefixes are common.
static std::vector<std::string> randomNames(Rng& rng, uint32_t count)
{
    const uint32_t letters = 2 + rng.below(20);
    const uint32_t longest = 1 + rng.below(8);
    std::vector<std::string> names;
    for (uint32_t i = 0; i < count; ++i) {
        std::string name(1 + rng.below(longest), 'a');
        for (char& ch : name) {
            ch = static_cast<char>('a' + rng.below(letters));
        }
        names.push_back(name);
    }
    return names;
}

static void test_random_names_are_unique_per_section()
{
    uint32_t accepted = 0;
    const uint32_t rounds = 20000;
    for (uint32_t i = 0; i < rounds; ++i) {
        Rng rng = caseRng(6, i);
        const bool large = rng.percent(5);
        const std::vector<std::string> symbols =
            randomNames(rng, rng.below(large ? 257 : 12));
        const std::vector<std::string> components =
            randomNames(rng, rng.below(large ? 65 : 6));
        pb::ProgramBuilder builder = pb::minimalProgram();
        builder.data = {1};
        for (const std::string& name : symbols) {
            builder.symbols.push_back({pb::kD, pb::kDint, 0, 0, name});
        }
        for (const std::string& name : components) {
            builder.blocks.push_back(fx::motorEntry(name));
        }
        const bool expected =
            std::set<std::string>(symbols.begin(), symbols.end()).size() == symbols.size() &&
            std::set<std::string>(components.begin(), components.end()).size() ==
                components.size();
        const pb::Binary binary = builder.build();
        const bool actual = loadExact(binary.bytes);
        TEST_ASSERT_TRUE_MESSAGE(expected == actual, where());
        if (actual) {
            ++accepted;
            runAccepted(binary, rng);
        }
    }
    std::printf("random name sets accepted: %lu of %lu\n", static_cast<unsigned long>(accepted),
                static_cast<unsigned long>(rounds));
    TEST_ASSERT_TRUE(accepted > rounds / 20);
    TEST_ASSERT_TRUE(accepted < rounds - rounds / 20);
}

int main()
{
    std::signal(SIGILL, onCrash);
    std::signal(SIGSEGV, onCrash);
    std::signal(SIGABRT, onCrash);
    std::signal(SIGFPE, onCrash);
    seed = testSeed(0x0E91C001u);
    registry.add(fx::kProbe);
    registry.add(fx::kFull);
    resolver.anyName = true;
    std::memset(guarded.front, 0xC3, sizeof(guarded.front));
    std::memset(guarded.back, 0xC3, sizeof(guarded.back));
    UNITY_BEGIN();
    char message[48];
    std::snprintf(message, sizeof(message), "random seed 0x%08lX",
                  static_cast<unsigned long>(seed));
    TEST_MESSAGE(message);
    RUN_TEST(test_random_valid_programs_are_accepted_and_run);
    RUN_TEST(test_mutated_programs);
    RUN_TEST(test_random_bytes);
    RUN_TEST(test_random_content_behind_a_valid_header);
    RUN_TEST(test_random_code_matches_the_rules);
    RUN_TEST(test_random_names_are_unique_per_section);
    return UNITY_END();
}
