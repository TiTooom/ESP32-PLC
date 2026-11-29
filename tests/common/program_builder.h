// Builds binaries following docs/program-format.md and lets tests corrupt them.
// Independent of the engine: it includes no engine header.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace pb {

// CRC-32, reflected, polynomial 0xEDB88320 (bitwise).
inline uint32_t crc32(const uint8_t* data, size_t size, uint32_t seed = 0)
{
    uint32_t crc = ~seed;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1u) != 0u ? 0xEDB88320u : 0u);
        }
    }
    return ~crc;
}

// Type codes.
constexpr uint8_t kBool = 0;
constexpr uint8_t kInt = 1;
constexpr uint8_t kDint = 2;
constexpr uint8_t kReal = 3;
constexpr uint8_t kTime = 4;
constexpr uint8_t kString = 5;

// Area codes.
constexpr uint8_t kI = 0;
constexpr uint8_t kQ = 1;
constexpr uint8_t kM = 2;
constexpr uint8_t kIW = 3;
constexpr uint8_t kQW = 4;
constexpr uint8_t kD = 5;
constexpr uint8_t kS = 6;

// Symbol access codes.
constexpr uint8_t kInternal = 0;
constexpr uint8_t kExternalRead = 1;
constexpr uint8_t kExternalWrite = 2;

namespace op {
constexpr uint8_t NOP = 0x00, END = 0x01;
constexpr uint8_t PUSH = 0x10, LOAD = 0x11, STORE = 0x12, DUP = 0x13, DROP = 0x14,
                  SWAP = 0x15, SEL = 0x16;
constexpr uint8_t AND = 0x20, OR = 0x21, XOR = 0x22, NOT = 0x23;
constexpr uint8_t ADD = 0x30, SUB = 0x31, MUL = 0x32, DIV = 0x33, MOD = 0x34, NEG = 0x35,
                  ABS = 0x36, MIN = 0x37, MAX = 0x38;
constexpr uint8_t EQ = 0x40, NE = 0x41, LT = 0x42, LE = 0x43, GT = 0x44, GE = 0x45;
constexpr uint8_t FADD = 0x50, FSUB = 0x51, FMUL = 0x52, FDIV = 0x53, FNEG = 0x55,
                  FABS = 0x56, FMIN = 0x57, FMAX = 0x58;
constexpr uint8_t FEQ = 0x60, FNE = 0x61, FLT = 0x62, FLE = 0x63, FGT = 0x64, FGE = 0x65;
constexpr uint8_t ITOF = 0x70, FTOI = 0x71, ITOINT = 0x72, ITOBOOL = 0x73;
constexpr uint8_t JMP = 0x80, JZ = 0x81, LOOP = 0x82;
constexpr uint8_t SETPIN = 0x90, GETPIN = 0x91, CALL = 0x92;
constexpr uint8_t SCOPY = 0xA0, SEQ = 0xA1;
}  // namespace op

struct OpInfo {
    uint8_t code;
    const char* name;
    int pops;
    int pushes;
    bool usesA;
    bool usesB;
    bool usesC;
};

// Every instruction of the format, with its stack effect and used operands.
constexpr OpInfo kOps[] = {
    {op::NOP, "NOP", 0, 0, false, false, false},
    {op::END, "END", 0, 0, false, false, false},
    {op::PUSH, "PUSH", 0, 1, false, false, true},
    {op::LOAD, "LOAD", 0, 1, true, true, false},
    {op::STORE, "STORE", 1, 0, true, true, false},
    {op::DUP, "DUP", 1, 2, false, false, false},
    {op::DROP, "DROP", 1, 0, false, false, false},
    {op::SWAP, "SWAP", 2, 2, false, false, false},
    {op::SEL, "SEL", 3, 1, false, false, false},
    {op::AND, "AND", 2, 1, false, false, false},
    {op::OR, "OR", 2, 1, false, false, false},
    {op::XOR, "XOR", 2, 1, false, false, false},
    {op::NOT, "NOT", 1, 1, false, false, false},
    {op::ADD, "ADD", 2, 1, false, false, false},
    {op::SUB, "SUB", 2, 1, false, false, false},
    {op::MUL, "MUL", 2, 1, false, false, false},
    {op::DIV, "DIV", 2, 1, false, false, false},
    {op::MOD, "MOD", 2, 1, false, false, false},
    {op::NEG, "NEG", 1, 1, false, false, false},
    {op::ABS, "ABS", 1, 1, false, false, false},
    {op::MIN, "MIN", 2, 1, false, false, false},
    {op::MAX, "MAX", 2, 1, false, false, false},
    {op::EQ, "EQ", 2, 1, false, false, false},
    {op::NE, "NE", 2, 1, false, false, false},
    {op::LT, "LT", 2, 1, false, false, false},
    {op::LE, "LE", 2, 1, false, false, false},
    {op::GT, "GT", 2, 1, false, false, false},
    {op::GE, "GE", 2, 1, false, false, false},
    {op::FADD, "FADD", 2, 1, false, false, false},
    {op::FSUB, "FSUB", 2, 1, false, false, false},
    {op::FMUL, "FMUL", 2, 1, false, false, false},
    {op::FDIV, "FDIV", 2, 1, false, false, false},
    {op::FNEG, "FNEG", 1, 1, false, false, false},
    {op::FABS, "FABS", 1, 1, false, false, false},
    {op::FMIN, "FMIN", 2, 1, false, false, false},
    {op::FMAX, "FMAX", 2, 1, false, false, false},
    {op::FEQ, "FEQ", 2, 1, false, false, false},
    {op::FNE, "FNE", 2, 1, false, false, false},
    {op::FLT, "FLT", 2, 1, false, false, false},
    {op::FLE, "FLE", 2, 1, false, false, false},
    {op::FGT, "FGT", 2, 1, false, false, false},
    {op::FGE, "FGE", 2, 1, false, false, false},
    {op::ITOF, "ITOF", 1, 1, false, false, false},
    {op::FTOI, "FTOI", 1, 1, false, false, false},
    {op::ITOINT, "ITOINT", 1, 1, false, false, false},
    {op::ITOBOOL, "ITOBOOL", 1, 1, false, false, false},
    {op::JMP, "JMP", 0, 0, false, false, true},
    {op::JZ, "JZ", 1, 0, false, false, true},
    {op::LOOP, "LOOP", 0, 0, true, true, true},
    {op::SETPIN, "SETPIN", 1, 0, true, true, false},
    {op::GETPIN, "GETPIN", 0, 1, true, true, false},
    {op::CALL, "CALL", 0, 0, false, true, false},
    {op::SCOPY, "SCOPY", 0, 0, false, true, true},
    {op::SEQ, "SEQ", 0, 1, false, true, true},
};

struct Instruction {
    uint8_t opcode = 0;
    uint8_t a = 0;
    uint16_t b = 0;
    int32_t c = 0;
};

inline Instruction ins(uint8_t opcode, uint8_t a = 0, uint16_t b = 0, int32_t c = 0)
{
    Instruction i;
    i.opcode = opcode;
    i.a = a;
    i.b = b;
    i.c = c;
    return i;
}

inline int32_t realBits(float value)
{
    int32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

inline Instruction end() { return ins(op::END); }
inline Instruction push(int32_t value) { return ins(op::PUSH, 0, 0, value); }
inline Instruction pushReal(float value) { return push(realBits(value)); }
inline Instruction load(uint8_t area, uint16_t index) { return ins(op::LOAD, area, index); }
inline Instruction store(uint8_t area, uint16_t index) { return ins(op::STORE, area, index); }
inline Instruction jmp(int32_t target) { return ins(op::JMP, 0, 0, target); }
inline Instruction jz(int32_t target) { return ins(op::JZ, 0, 0, target); }
inline Instruction setPin(uint8_t pin, uint16_t instance) { return ins(op::SETPIN, pin, instance); }
inline Instruction getPin(uint8_t pin, uint16_t instance) { return ins(op::GETPIN, pin, instance); }
inline Instruction call(uint16_t instance) { return ins(op::CALL, 0, instance); }
inline Instruction scopy(uint16_t destination, int32_t source)
{
    return ins(op::SCOPY, 0, destination, source);
}

// Back to `target`, `limit` times a scan at most, counted by the counter `counter`.
inline Instruction loop(uint8_t counter, uint16_t limit, int32_t target)
{
    return ins(op::LOOP, counter, limit, target);
}
inline Instruction seq(uint16_t left, int32_t right) { return ins(op::SEQ, 0, left, right); }

struct BlockEntry {
    uint32_t typeKey = 0;
    uint16_t version = 1;
    std::string name;  // empty for a standard block
    std::vector<uint16_t> texts;  // string bound to each STRING pin

    BlockEntry() = default;
    BlockEntry(uint32_t key, uint16_t blockVersion, std::string instance = {})
        : typeKey(key), version(blockVersion), name(std::move(instance))
    {
    }
};

struct StringEntry {
    uint8_t capacity = 1;
    std::string text;
};

struct SymbolEntry {
    uint8_t area = kD;
    uint8_t type = kDint;
    uint8_t access = kInternal;
    uint16_t index = 0;
    std::string name = "s";
};

// Header field offsets.
namespace header {
constexpr size_t kMagic = 0, kVersion = 4, kHeaderSize = 6, kTotalSize = 8, kCrc = 12,
                 kSourceHash = 16, kInputBits = 24, kOutputBits = 26, kMemoryBits = 28,
                 kInputWords = 30, kOutputWords = 32, kDataCells = 34, kStrings = 36,
                 kBlocks = 38, kSymbols = 40, kInstructions = 42, kRetainedBits = 44,
                 kRetainedCells = 46, kSize = 48;
}

constexpr size_t kInstructionSize = 8;

// A built program: raw bytes and where each entry starts.
struct Binary {
    std::vector<uint8_t> bytes;
    std::vector<size_t> blockOffsets;
    std::vector<size_t> stringOffsets;
    std::vector<size_t> symbolOffsets;
    size_t dataOffset = header::kSize;

    static size_t instructionOffset(size_t index) { return header::kSize + index * kInstructionSize; }

    size_t size() const { return bytes.size(); }
    uint8_t u8(size_t at) const { return bytes.at(at); }
    uint16_t u16(size_t at) const
    {
        return static_cast<uint16_t>(u8(at) | (u8(at + 1) << 8));
    }
    uint32_t u32(size_t at) const
    {
        return static_cast<uint32_t>(u16(at)) | (static_cast<uint32_t>(u16(at + 2)) << 16);
    }
    void setU8(size_t at, uint8_t value) { bytes.at(at) = value; }
    void setU16(size_t at, uint16_t value)
    {
        setU8(at, static_cast<uint8_t>(value & 0xFFu));
        setU8(at + 1, static_cast<uint8_t>(value >> 8));
    }
    void setU32(size_t at, uint32_t value)
    {
        setU16(at, static_cast<uint16_t>(value & 0xFFFFu));
        setU16(at + 2, static_cast<uint16_t>(value >> 16));
    }

    // CRC of the whole file with the CRC field taken as 0.
    uint32_t computeCrc() const
    {
        const uint8_t zeros[4] = {0, 0, 0, 0};
        uint32_t crc = crc32(bytes.data(), header::kCrc);
        crc = crc32(zeros, sizeof(zeros), crc);
        return crc32(bytes.data() + header::kCrc + 4, bytes.size() - header::kCrc - 4, crc);
    }
    // Both need at least the first 16 bytes.
    void fixSize() { setU32(header::kTotalSize, static_cast<uint32_t>(bytes.size())); }
    void fixCrc() { setU32(header::kCrc, computeCrc()); }
    void seal()
    {
        fixSize();
        fixCrc();
    }
};

inline void append8(std::vector<uint8_t>& out, uint8_t value) { out.push_back(value); }
inline void append16(std::vector<uint8_t>& out, uint16_t value)
{
    append8(out, static_cast<uint8_t>(value & 0xFFu));
    append8(out, static_cast<uint8_t>(value >> 8));
}
inline void append32(std::vector<uint8_t>& out, uint32_t value)
{
    append16(out, static_cast<uint16_t>(value & 0xFFFFu));
    append16(out, static_cast<uint16_t>(value >> 16));
}
inline void appendPadded(std::vector<uint8_t>& out, const std::string& text)
{
    for (char ch : text) {
        out.push_back(static_cast<uint8_t>(ch));
    }
    for (size_t n = text.size(); n % 4 != 0; ++n) {
        out.push_back(0);
    }
}

// Fields are written as given, even when they break a rule.
struct ProgramBuilder {
    uint16_t inputBits = 0;
    uint16_t outputBits = 0;
    uint16_t memoryBits = 0;
    uint16_t inputWords = 0;
    uint16_t outputWords = 0;
    uint16_t retainedBits = 0;
    uint16_t retainedCells = 0;
    uint8_t sourceHash[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    std::vector<Instruction> code;
    std::vector<BlockEntry> blocks;
    std::vector<StringEntry> strings;
    std::vector<int32_t> data;
    std::vector<SymbolEntry> symbols;

    Binary build() const
    {
        Binary result;
        std::vector<uint8_t>& out = result.bytes;
        for (char ch : {'E', 'P', 'L', 'C'}) {
            append8(out, static_cast<uint8_t>(ch));
        }
        append16(out, 1);
        append16(out, header::kSize);
        append32(out, 0);  // total size
        append32(out, 0);  // CRC
        for (uint8_t byte : sourceHash) {
            append8(out, byte);
        }
        append16(out, inputBits);
        append16(out, outputBits);
        append16(out, memoryBits);
        append16(out, inputWords);
        append16(out, outputWords);
        append16(out, static_cast<uint16_t>(data.size()));
        append16(out, static_cast<uint16_t>(strings.size()));
        append16(out, static_cast<uint16_t>(blocks.size()));
        append16(out, static_cast<uint16_t>(symbols.size()));
        append16(out, static_cast<uint16_t>(code.size()));
        append16(out, retainedBits);
        append16(out, retainedCells);

        for (const Instruction& i : code) {
            append8(out, i.opcode);
            append8(out, i.a);
            append16(out, i.b);
            append32(out, static_cast<uint32_t>(i.c));
        }
        for (const BlockEntry& block : blocks) {
            result.blockOffsets.push_back(out.size());
            append32(out, block.typeKey);
            append16(out, block.version);
            append8(out, static_cast<uint8_t>(block.name.size()));
            append8(out, 0);
            appendPadded(out, block.name);
            for (uint16_t text : block.texts) {
                append16(out, text);
            }
            if (block.texts.size() % 2 != 0) {
                append16(out, 0);
            }
        }
        for (const StringEntry& entry : strings) {
            result.stringOffsets.push_back(out.size());
            append8(out, entry.capacity);
            append8(out, static_cast<uint8_t>(entry.text.size()));
            append16(out, 0);
            appendPadded(out, entry.text);
        }
        result.dataOffset = out.size();
        for (int32_t value : data) {
            append32(out, static_cast<uint32_t>(value));
        }
        for (const SymbolEntry& symbol : symbols) {
            result.symbolOffsets.push_back(out.size());
            append8(out, symbol.area);
            append8(out, symbol.type);
            append8(out, symbol.access);
            append8(out, static_cast<uint8_t>(symbol.name.size()));
            append16(out, symbol.index);
            append16(out, 0);
            appendPadded(out, symbol.name);
        }
        result.seal();
        return result;
    }
};

// A name of exactly `length` bytes, different for every index below 10000.
inline std::string numberedName(int index, size_t length = 4)
{
    std::string name(length, 'n');
    for (size_t i = 0; i < 4 && i < length; ++i) {
        name[length - 1 - i] = static_cast<char>('0' + index % 10);
        index /= 10;
    }
    return name;
}

// A program with the given code and no data.
inline ProgramBuilder programWith(std::vector<Instruction> code)
{
    ProgramBuilder builder;
    builder.code = std::move(code);
    return builder;
}

// The smallest valid program: a single END.
inline ProgramBuilder minimalProgram() { return programWith({end()}); }

}  // namespace pb
