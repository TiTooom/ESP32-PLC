#include <plc/program.h>

#include <algorithm>
#include <cstring>

#include <plc/crc32.h>
#include <plc/opcode_info.h>

namespace plc {

namespace {

// Header field offsets (docs/program-format.md).
constexpr size_t kVersionOffset = 4;
constexpr size_t kHeaderSizeOffset = 6;
constexpr size_t kTotalSizeOffset = 8;
constexpr size_t kCrcOffset = 12;
constexpr size_t kCrcSize = 4;
constexpr size_t kCountsOffset = 24;
constexpr size_t kRetainedOffset = 44;  // bits, then cells
constexpr uint16_t kFormatVersion = 1;

// Fixed part of the section entries.
constexpr size_t kBlockEntrySize = 8;
constexpr size_t kStringEntrySize = 4;
constexpr size_t kDataEntrySize = 4;
constexpr size_t kSymbolEntrySize = 8;

constexpr uint8_t kUnreached = 0xFF;

LoadResult failure(LoadError error, size_t position)
{
    return {error, static_cast<uint32_t>(position)};
}

constexpr size_t padded(size_t length) { return (length + 3u) & ~static_cast<size_t>(3u); }

constexpr uint8_t typeBit(ValueType type)
{
    return static_cast<uint8_t>(1u << static_cast<uint8_t>(type));
}

// Symbol types allowed in each area, indexed by area code.
constexpr uint8_t kAreaTypes[] = {
    typeBit(ValueType::kBool),
    typeBit(ValueType::kBool),
    typeBit(ValueType::kBool),
    typeBit(ValueType::kInt),
    typeBit(ValueType::kInt),
    static_cast<uint8_t>(typeBit(ValueType::kBool) | typeBit(ValueType::kInt) |
                         typeBit(ValueType::kDint) | typeBit(ValueType::kReal) |
                         typeBit(ValueType::kTime)),
    typeBit(ValueType::kString),
};

uint32_t fileCrc(const uint8_t* data, size_t size)
{
    const uint8_t zeros[kCrcSize] = {};
    uint32_t crc = crc32(data, kCrcOffset);
    crc = crc32(zeros, kCrcSize, crc);
    const size_t after = kCrcOffset + kCrcSize;
    return crc32(data + after, size - after, crc);
}

}  // namespace

const char* toString(LoadError error)
{
    switch (error) {
        case LoadError::kNone: return "no error";
        case LoadError::kTooLarge: return "program too large";
        case LoadError::kTruncated: return "program truncated";
        case LoadError::kBadMagic: return "not a program";
        case LoadError::kBadVersion: return "unsupported format version";
        case LoadError::kBadHeader: return "invalid header";
        case LoadError::kBadSize: return "wrong program size";
        case LoadError::kBadCrc: return "wrong checksum";
        case LoadError::kReserved: return "reserved byte not zero";
        case LoadError::kLimit: return "engine limit exceeded";
        case LoadError::kBadName: return "invalid or duplicate name";
        case LoadError::kBadString: return "invalid string";
        case LoadError::kBadSymbol: return "invalid symbol";
        case LoadError::kUnknownBlock: return "unknown block";
        case LoadError::kBlockVersion: return "block version mismatch";
        case LoadError::kBadOpcode: return "unknown instruction";
        case LoadError::kBadOperand: return "invalid operand";
        case LoadError::kBadJump: return "invalid jump";
        case LoadError::kMissingEnd: return "missing END";
        case LoadError::kUnreachable: return "unreachable instruction";
        case LoadError::kStackUnderflow: return "stack underflow";
        case LoadError::kStackOverflow: return "stack overflow";
        case LoadError::kStackMismatch: return "stack depth mismatch";
        case LoadError::kBusy: return "engine busy";
        case LoadError::kTooSlow: return "program too slow for the scan period";
    }
    return "unknown error";
}

LoadResult Program::load(const uint8_t* data, size_t size, const BlockRegistry& blocks,
                         const ComponentResolver* components)
{
    clear();
    LoadResult result = readHeader(data, size);
    size_t offset = kHeaderSize;
    if (result.ok()) result = readCode(offset);
    if (result.ok()) result = readBlocks(offset, blocks, components);
    if (result.ok()) result = readStrings(offset);
    if (result.ok()) result = readData(offset);
    if (result.ok()) result = readSymbols(offset);
    if (result.ok() && offset != size_) result = failure(LoadError::kBadSize, offset);
    if (result.ok()) result = checkSymbolNames();
    if (result.ok()) result = checkCode();
    if (result.ok()) result = checkFlow();
    if (result.ok()) {
        worstCaseCycles_ = sumCycles();
        valid_ = true;
    } else {
        clear();
    }
    return result;
}

void Program::clear()
{
    valid_ = false;
    data_ = nullptr;
    size_ = 0;
    dataOffset_ = 0;
    counts_ = Counts{};
    worstCaseCycles_ = 0;
    crc_ = 0;
    components_ = 0;
    std::fill_n(blockTypes_, kMaxBlocks, nullptr);
}

// Sets the buffer and the counts if the header is correct.
LoadResult Program::readHeader(const uint8_t* data, size_t size)
{
    if (size > kMaxProgramSize) return failure(LoadError::kTooLarge, 0);
    if (data == nullptr || size < kHeaderSize) return failure(LoadError::kTruncated, 0);
    if (std::memcmp(data, "EPLC", 4) != 0) return failure(LoadError::kBadMagic, 0);
    if (readU16(data + kVersionOffset) != kFormatVersion) {
        return failure(LoadError::kBadVersion, kVersionOffset);
    }
    if (readU16(data + kHeaderSizeOffset) != kHeaderSize) {
        return failure(LoadError::kBadHeader, kHeaderSizeOffset);
    }
    if (readU32(data + kTotalSizeOffset) != size) {
        return failure(LoadError::kBadSize, kTotalSizeOffset);
    }
    if (readU32(data + kCrcOffset) != fileCrc(data, size)) {
        return failure(LoadError::kBadCrc, kCrcOffset);
    }
    crc_ = readU32(data + kCrcOffset);

    // In header order.
    const struct {
        uint16_t Counts::* field;
        size_t limit;
    } fields[] = {
        {&Counts::inputBits, kMaxBits},     {&Counts::outputBits, kMaxBits},
        {&Counts::memoryBits, kMaxBits},    {&Counts::inputWords, kMaxWords},
        {&Counts::outputWords, kMaxWords},  {&Counts::dataCells, kMaxDataCells},
        {&Counts::strings, kMaxStrings},    {&Counts::blocks, kMaxBlocks},
        {&Counts::symbols, kMaxSymbols},    {&Counts::instructions, kMaxInstructions},
    };
    size_t at = kCountsOffset;
    for (const auto& entry : fields) {
        const uint16_t value = readU16(data + at);
        if (value > entry.limit) return failure(LoadError::kLimit, at);
        counts_.*(entry.field) = value;
        at += 2;
    }
    if (counts_.instructions == 0) return failure(LoadError::kLimit, at - 2);
    counts_.retainedBits = readU16(data + kRetainedOffset);
    if (counts_.retainedBits > counts_.memoryBits) {
        return failure(LoadError::kLimit, kRetainedOffset);
    }
    counts_.retainedCells = readU16(data + kRetainedOffset + 2);
    if (counts_.retainedCells > counts_.dataCells) {
        return failure(LoadError::kLimit, kRetainedOffset + 2);
    }

    data_ = data;
    size_ = size;
    return {};
}

LoadResult Program::readCode(size_t& offset) const
{
    const size_t length = counts_.instructions * kInstructionSize;
    if (size_ - offset < length) return failure(LoadError::kTruncated, offset);
    offset += length;
    return {};
}

// A name or a text of `length` bytes, padded with zeros to a multiple of 4.
LoadResult Program::checkText(size_t offset, size_t length, LoadError zeroError) const
{
    const size_t total = padded(length);
    if (size_ - offset < total) return failure(LoadError::kTruncated, offset);
    for (size_t i = 0; i < total; ++i) {
        const bool zero = data_[offset + i] == 0;
        if (i < length && zero) return failure(zeroError, offset + i);
        if (i >= length && !zero) return failure(LoadError::kReserved, offset + i);
    }
    return {};
}

// True if an earlier instance has the name of the entry at `offset`.
bool Program::componentNameTaken(size_t instance, size_t offset) const
{
    const uint8_t* entry = data_ + offset;
    const uint8_t length = entry[6];
    for (size_t other = 0; other < instance; ++other) {
        const uint8_t* previous = data_ + blockOffsets_[other];
        if (previous[6] == length &&
            std::memcmp(previous + kBlockEntrySize, entry + kBlockEntrySize, length) == 0) {
            return true;
        }
    }
    return false;
}

LoadResult Program::readBlocks(size_t& offset, const BlockRegistry& blocks,
                               const ComponentResolver* components)
{
    for (size_t i = 0; i < counts_.blocks; ++i) {
        if (size_ - offset < kBlockEntrySize) return failure(LoadError::kTruncated, offset);
        const uint8_t* entry = data_ + offset;
        const uint32_t typeKey = readU32(entry);
        const uint16_t version = readU16(entry + 4);
        const uint8_t nameLength = entry[6];
        if (entry[7] != 0) return failure(LoadError::kReserved, offset + 7);
        if (nameLength > kMaxNameLength) return failure(LoadError::kBadName, offset + 6);
        const LoadResult name =
            checkText(offset + kBlockEntrySize, nameLength, LoadError::kBadName);
        if (!name.ok()) return name;

        const bool component = nameLength != 0;
        const BlockType* type = nullptr;
        if (!component) {
            type = blocks.find(typeKey);
        } else {
            if (componentNameTaken(i, offset)) return failure(LoadError::kBadName, offset);
            if (components != nullptr) {
                const char* text = reinterpret_cast<const char*>(entry + kBlockEntrySize);
                type = components->find(typeKey, text, nameLength);
            }
        }
        if (type == nullptr) return failure(LoadError::kUnknownBlock, offset);
        if (type->version != version) return failure(LoadError::kBlockVersion, offset + 4);
        if (!fitsEngine(*type)) return failure(LoadError::kLimit, offset);

        blockTypes_[i] = type;
        blockOffsets_[i] = static_cast<uint16_t>(offset);
        if (component) components_ |= static_cast<uint64_t>(1) << i;
        offset += kBlockEntrySize + padded(nameLength);

        // One string index for each STRING pin, in pin order.
        size_t texts = 0;
        for (size_t pin = 0; pin < type->pinCount; ++pin) {
            if (type->pins[pin].type == ValueType::kString) ++texts;
        }
        const size_t length = padded(2 * texts);
        if (size_ - offset < length) return failure(LoadError::kTruncated, offset);
        bindingOffsets_[i] = static_cast<uint16_t>(offset);
        for (size_t text = 0; text < texts; ++text) {
            if (readU16(data_ + offset + 2 * text) >= counts_.strings) {
                return failure(LoadError::kBadString, offset + 2 * text);
            }
        }
        for (size_t at = 2 * texts; at < length; ++at) {
            if (data_[offset + at] != 0) return failure(LoadError::kReserved, offset + at);
        }
        offset += length;
    }
    return {};
}

int Program::boundString(size_t instance, size_t pin) const
{
    const BlockType* type = blockType(instance);
    if (type == nullptr || pin >= type->pinCount || type->pins[pin].type != ValueType::kString) {
        return -1;
    }
    size_t before = 0;
    for (size_t i = 0; i < pin; ++i) {
        if (type->pins[i].type == ValueType::kString) ++before;
    }
    // Checked again: the buffer may have changed since the load.
    const uint16_t index = readU16(data_ + bindingOffsets_[instance] + 2 * before);
    return index < counts_.strings ? index : -1;
}

LoadResult Program::readStrings(size_t& offset)
{
    for (size_t i = 0; i < counts_.strings; ++i) {
        if (size_ - offset < kStringEntrySize) return failure(LoadError::kTruncated, offset);
        const uint8_t* entry = data_ + offset;
        const uint8_t capacity = entry[0];
        const uint8_t length = entry[1];
        if (readU16(entry + 2) != 0) return failure(LoadError::kReserved, offset + 2);
        if (capacity == 0 || capacity > kMaxStringCapacity) {
            return failure(LoadError::kBadString, offset);
        }
        if (length > capacity) return failure(LoadError::kBadString, offset + 1);
        const LoadResult text =
            checkText(offset + kStringEntrySize, length, LoadError::kBadString);
        if (!text.ok()) return text;

        stringOffsets_[i] = static_cast<uint16_t>(offset);
        offset += kStringEntrySize + padded(length);
    }
    return {};
}

LoadResult Program::readData(size_t& offset)
{
    const size_t length = counts_.dataCells * kDataEntrySize;
    if (size_ - offset < length) return failure(LoadError::kTruncated, offset);
    dataOffset_ = offset;
    offset += length;
    return {};
}

LoadResult Program::readSymbols(size_t& offset)
{
    for (size_t i = 0; i < counts_.symbols; ++i) {
        if (size_ - offset < kSymbolEntrySize) return failure(LoadError::kTruncated, offset);
        const uint8_t* entry = data_ + offset;
        const uint8_t area = entry[0];
        const uint8_t type = entry[1];
        const uint8_t access = entry[2];
        const uint8_t nameLength = entry[3];
        const uint16_t index = readU16(entry + 4);
        if (readU16(entry + 6) != 0) return failure(LoadError::kReserved, offset + 6);
        if (nameLength == 0 || nameLength > kMaxNameLength) {
            return failure(LoadError::kBadName, offset + 3);
        }
        const LoadResult name =
            checkText(offset + kSymbolEntrySize, nameLength, LoadError::kBadName);
        if (!name.ok()) return name;

        if (area > static_cast<uint8_t>(Area::kS) ||
            type > static_cast<uint8_t>(ValueType::kString) ||
            (kAreaTypes[area] & (1u << type)) == 0u) {
            return failure(LoadError::kBadSymbol, offset);
        }
        const bool readOnly = area == static_cast<uint8_t>(Area::kI) ||
                              area == static_cast<uint8_t>(Area::kIW);
        if (access > static_cast<uint8_t>(Access::kReadWrite) ||
            (readOnly && access == static_cast<uint8_t>(Access::kReadWrite))) {
            return failure(LoadError::kBadSymbol, offset + 2);
        }
        if (index >= areaSize(static_cast<Area>(area))) {
            return failure(LoadError::kBadSymbol, offset + 4);
        }

        symbolOffsets_[i] = static_cast<uint16_t>(offset);
        offset += kSymbolEntrySize + padded(nameLength);
    }
    return {};
}

int Program::compareSymbolNames(uint16_t left, uint16_t right) const
{
    const uint8_t leftLength = data_[left + 3];
    const uint8_t rightLength = data_[right + 3];
    if (leftLength != rightLength) return leftLength < rightLength ? -1 : 1;
    return std::memcmp(data_ + left + kSymbolEntrySize, data_ + right + kSymbolEntrySize,
                       leftLength);
}

// Sorts the offsets by name to find a duplicate, then restores the file order.
// Heap sort: no recursion, no extra memory, O(n log n).
LoadResult Program::checkSymbolNames()
{
    uint16_t* const first = symbolOffsets_;
    uint16_t* const last = first + counts_.symbols;
    const auto before = [this](uint16_t left, uint16_t right) {
        return compareSymbolNames(left, right) < 0;
    };
    std::make_heap(first, last, before);
    std::sort_heap(first, last, before);

    const uint16_t* const same =
        std::adjacent_find(first, last, [this](uint16_t left, uint16_t right) {
            return compareSymbolNames(left, right) == 0;
        });
    LoadResult result;
    if (same != last) result = failure(LoadError::kBadName, std::max(same[0], same[1]));

    std::make_heap(first, last);
    std::sort_heap(first, last);
    return result;
}

bool Program::pinExists(const Instruction& instruction, PinDirection direction) const
{
    const BlockType* type = blockType(instruction.b);
    return type != nullptr && instruction.a < type->pinCount &&
           type->pins[instruction.a].direction == direction &&
           type->pins[instruction.a].type != ValueType::kString;
}

LoadError Program::checkInstruction(size_t index) const
{
    const Instruction ins = instruction(index);
    const OpcodeInfo info = opcodeInfo(ins.opcode);
    if (!info.known) return LoadError::kBadOpcode;
    if (((info.operands & kOperandA) == 0 && ins.a != 0) ||
        ((info.operands & kOperandB) == 0 && ins.b != 0) ||
        ((info.operands & kOperandC) == 0 && ins.c != 0)) {
        return LoadError::kBadOperand;
    }

    bool valid = true;
    switch (ins.opcode) {
        case Opcode::kLoad:
            valid = ins.a <= static_cast<uint8_t>(Area::kD) &&
                    ins.b < areaSize(static_cast<Area>(ins.a));
            break;
        case Opcode::kStore: {
            const Area area = static_cast<Area>(ins.a);
            const bool writable = area == Area::kQ || area == Area::kM || area == Area::kQW ||
                                  area == Area::kD;
            valid = writable && ins.b < areaSize(area);
            break;
        }
        case Opcode::kSetPin:
            valid = pinExists(ins, PinDirection::kInput);
            break;
        case Opcode::kGetPin:
            valid = pinExists(ins, PinDirection::kOutput);
            break;
        case Opcode::kCall:
            valid = ins.b < counts_.blocks && !isComponent(ins.b);
            break;
        case Opcode::kSCopy:
        case Opcode::kSEq:
            valid = ins.b < counts_.strings && ins.c >= 0 && ins.c < counts_.strings;
            break;
        case Opcode::kJmp:
        case Opcode::kJz:
            // Forward only: LOOP alone goes back.
            if (ins.c <= static_cast<int32_t>(index) || ins.c >= counts_.instructions) {
                return LoadError::kBadJump;
            }
            break;
        case Opcode::kLoop:
            // Back only, with a counter of its own: it is what bounds the scan.
            if (ins.c < 0 || ins.c >= static_cast<int32_t>(index)) return LoadError::kBadJump;
            valid = ins.a < kMaxLoops;
            break;
        default:
            break;
    }
    return valid ? LoadError::kNone : LoadError::kBadOperand;
}

LoadResult Program::checkCode() const
{
    const size_t count = counts_.instructions;
    static_assert(kMaxLoops <= 64, "one bit of the mask for each loop counter");
    uint64_t counters = 0;  // those that a LOOP already has
    for (size_t i = 0; i < count; ++i) {
        const LoadError error = checkInstruction(i);
        if (error != LoadError::kNone) return failure(error, i);
        const Instruction ins = instruction(i);
        if (ins.opcode != Opcode::kLoop) continue;
        const uint64_t counter = uint64_t{1} << ins.a;
        if ((counters & counter) != 0) return failure(LoadError::kBadOperand, i);
        counters |= counter;
    }
    if (instruction(count - 1).opcode != Opcode::kEnd) {
        return failure(LoadError::kMissingEnd, count - 1);
    }
    return {};
}

// Records the stack depth on entry of an instruction; false if another path differs.
bool Program::reach(size_t target, uint8_t depth)
{
    if (depths_[target] == kUnreached) depths_[target] = depth;
    return depths_[target] == depth;
}

// A LOOP goes back to an instruction already visited, and nothing falls through it: one
// pass visits every path.
LoadResult Program::checkFlow()
{
    const size_t count = counts_.instructions;
    std::fill_n(depths_, count, kUnreached);
    depths_[0] = 0;
    for (size_t i = 0; i < count; ++i) {
        if (depths_[i] == kUnreached) return failure(LoadError::kUnreachable, i);
        const Instruction ins = instruction(i);
        const OpcodeInfo info = opcodeInfo(ins.opcode);
        if (depths_[i] < info.pops) return failure(LoadError::kStackUnderflow, i);
        const size_t after = static_cast<size_t>(depths_[i] - info.pops) + info.pushes;
        if (after > kMaxStackDepth) return failure(LoadError::kStackOverflow, i);
        const uint8_t depth = static_cast<uint8_t>(after);

        if (ins.opcode == Opcode::kEnd) {
            if (depth != 0) return failure(LoadError::kStackMismatch, i);
            continue;
        }
        if (ins.opcode == Opcode::kJmp || ins.opcode == Opcode::kJz ||
            ins.opcode == Opcode::kLoop) {
            const size_t target = static_cast<size_t>(ins.c);
            if (!reach(target, depth)) return failure(LoadError::kStackMismatch, target);
        }
        // The last instruction is END, so i + 1 exists here.
        if (ins.opcode != Opcode::kJmp && ins.opcode != Opcode::kLoop &&
            !reach(i + 1, depth)) {
            return failure(LoadError::kStackMismatch, i + 1);
        }
    }
    return {};
}

// Cost of one instruction of a checked program.
uint32_t Program::instructionCycles(const Instruction& instruction) const
{
    switch (instruction.opcode) {
        case Opcode::kNop:
        case Opcode::kEnd:
        case Opcode::kPush:
        case Opcode::kDup:
        case Opcode::kDrop:
        case Opcode::kSwap:
        case Opcode::kSel:
        case Opcode::kJmp:
        case Opcode::kJz:
        case Opcode::kLoop:
            return kCyclesSimple;
        case Opcode::kFAdd:
        case Opcode::kFSub:
        case Opcode::kFMul:
        case Opcode::kFNeg:
        case Opcode::kFAbs:
        case Opcode::kFMin:
        case Opcode::kFMax:
        case Opcode::kFEq:
        case Opcode::kFNe:
        case Opcode::kFLt:
        case Opcode::kFLe:
        case Opcode::kFGt:
        case Opcode::kFGe:
        case Opcode::kIToF:
        case Opcode::kFToI:
            return kCyclesReal;
        case Opcode::kFDiv:
            return kCyclesRealDivision;
        case Opcode::kCall: {
            const BlockType* type = blockType(instruction.b);
            if (type == nullptr || type->costCycles == 0) return kCyclesDefaultCall;
            return type->costCycles;
        }
        case Opcode::kSCopy:
            return kCyclesStringCopy +
                   kCyclesPerCopiedByte * initialString(instruction.b).capacity;
        case Opcode::kSEq: {
            const uint8_t first = initialString(instruction.b).capacity;
            const uint8_t second = initialString(static_cast<size_t>(instruction.c)).capacity;
            return kCyclesStringCompare + kCyclesPerComparedByte * std::min(first, second);
        }
        default:  // memory access, logic, integers and pins
            return kCyclesBasic;
    }
}

// Every instruction once, plus the body of each LOOP as many times as it may go back: an
// instruction runs once more at most each time a LOOP goes back over it. Saturates. At
// most kMaxLoops bodies are added up again, whatever the program.
uint32_t Program::sumCycles() const
{
    const auto add = [](uint64_t total, uint64_t more) {
        return std::min<uint64_t>(total + more, UINT32_MAX);
    };
    uint64_t total = 0;
    for (size_t i = 0; i < counts_.instructions; ++i) {
        const Instruction ins = instruction(i);
        total = add(total, instructionCycles(ins));
        if (ins.opcode != Opcode::kLoop) continue;
        uint64_t body = 0;
        for (size_t k = static_cast<size_t>(ins.c); k <= i; ++k) {
            body = add(body, instructionCycles(instruction(k)));
        }
        // Both below 2^32: the product holds on 64 bits.
        total = add(total, body * ins.b);
    }
    return static_cast<uint32_t>(total);
}

uint16_t Program::areaSize(Area area) const
{
    switch (area) {
        case Area::kI: return counts_.inputBits;
        case Area::kQ: return counts_.outputBits;
        case Area::kM: return counts_.memoryBits;
        case Area::kIW: return counts_.inputWords;
        case Area::kQW: return counts_.outputWords;
        case Area::kD: return counts_.dataCells;
        case Area::kS: return counts_.strings;
    }
    return 0;
}

// The accessors below bound the lengths again, so that a buffer changed after the
// load is never read past its end.

StringInit Program::initialString(size_t index) const
{
    if (index >= counts_.strings) return {0, 0, ""};
    const size_t offset = stringOffsets_[index];
    const uint8_t* entry = data_ + offset;
    const size_t capacity = std::min<size_t>(entry[0], kMaxStringCapacity);
    const size_t length = std::min({static_cast<size_t>(entry[1]), capacity,
                                    size_ - offset - kStringEntrySize});
    return {static_cast<uint8_t>(capacity), static_cast<uint8_t>(length),
            reinterpret_cast<const char*>(entry + kStringEntrySize)};
}

int32_t Program::initialData(size_t index) const
{
    if (index >= counts_.dataCells) return 0;
    return readI32(data_ + dataOffset_ + index * kDataEntrySize);
}

SymbolInfo Program::symbol(size_t index) const
{
    if (index >= counts_.symbols) {
        return {Area::kI, ValueType::kBool, Access::kInternal, 0, 0, ""};
    }
    const size_t offset = symbolOffsets_[index];
    const uint8_t* entry = data_ + offset;
    const size_t length = std::min({static_cast<size_t>(entry[3]), kMaxNameLength,
                                    size_ - offset - kSymbolEntrySize});
    return {static_cast<Area>(entry[0]),
            static_cast<ValueType>(entry[1]),
            static_cast<Access>(entry[2]),
            readU16(entry + 4),
            static_cast<uint8_t>(length),
            reinterpret_cast<const char*>(entry + kSymbolEntrySize)};
}

}  // namespace plc
