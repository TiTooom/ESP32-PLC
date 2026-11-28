// Validation of a binary program and read access to its content.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/block.h>
#include <plc/bytes.h>
#include <plc/config.h>
#include <plc/types.h>

namespace plc {

enum class LoadError : uint8_t {
    kNone,
    kTooLarge,
    kTruncated,
    kBadMagic,
    kBadVersion,
    kBadHeader,
    kBadSize,
    kBadCrc,
    kReserved,
    kLimit,
    kBadName,
    kBadString,
    kBadSymbol,
    kUnknownBlock,
    kBlockVersion,
    kBadOpcode,
    kBadOperand,
    kBadJump,
    kMissingEnd,
    kUnreachable,
    kStackUnderflow,
    kStackOverflow,
    kStackMismatch,
    kBusy,
    kTooSlow,  // refused by the controller: worst case above its share of the period
};

struct LoadResult {
    LoadError error = LoadError::kNone;
    uint32_t position = 0;  // instruction index for code errors, else byte offset
    bool ok() const { return error == LoadError::kNone; }
};

const char* toString(LoadError error);

// Components present on the board.
class ComponentResolver {
public:
    // The name is not terminated. Returns nullptr if there is no such instance.
    // Must have no side effect: a program may be validated and then refused. The
    // returned type must outlive every Program that uses it.
    virtual const BlockType* find(uint32_t typeKey, const char* name,
                                  size_t nameLength) const = 0;

protected:
    virtual ~ComponentResolver() = default;
};

struct Instruction {
    Opcode opcode;
    uint8_t a;
    uint16_t b;
    int32_t c;
};

struct StringInit {
    uint8_t capacity;
    uint8_t length;
    const char* text;  // not terminated
};

struct SymbolInfo {
    Area area;
    ValueType type;
    Access access;
    uint16_t index;
    uint8_t nameLength;
    const char* name;  // not terminated
};

// A view on a validated binary, which is not copied: the buffer must stay unchanged
// as long as the program is used. Large object, meant for static storage.
class Program {
public:
    // On failure the program is left invalid and empty.
    LoadResult load(const uint8_t* data, size_t size, const BlockRegistry& blocks,
                    const ComponentResolver* components = nullptr);
    bool valid() const { return valid_; }

    uint16_t inputBitCount() const { return counts_.inputBits; }
    uint16_t outputBitCount() const { return counts_.outputBits; }
    uint16_t memoryBitCount() const { return counts_.memoryBits; }
    uint16_t inputWordCount() const { return counts_.inputWords; }
    uint16_t outputWordCount() const { return counts_.outputWords; }
    uint16_t dataCount() const { return counts_.dataCells; }
    uint16_t stringCount() const { return counts_.strings; }
    uint16_t blockCount() const { return counts_.blocks; }
    uint16_t symbolCount() const { return counts_.symbols; }
    uint16_t instructionCount() const { return counts_.instructions; }
    // Retained variables: the first memory bits and the first data cells.
    uint16_t retainedBitCount() const { return counts_.retainedBits; }
    uint16_t retainedDataCount() const { return counts_.retainedCells; }
    // CRC-32 of the binary, which identifies the program; 0 if invalid.
    uint32_t crc() const { return crc_; }
    // Upper bound of the processor cycles of one run, saturated; 0 if invalid.
    uint32_t worstCaseCycles() const { return worstCaseCycles_; }
    // Declared number of entries of an area; 0 for an unknown area.
    uint16_t areaSize(Area area) const;

    // Out of range: an instruction with an unknown opcode.
    Instruction instruction(size_t index) const;
    // Out of range: nullptr.
    const BlockType* blockType(size_t instance) const
    {
        return instance < counts_.blocks ? blockTypes_[instance] : nullptr;
    }
    // String variable bound to a STRING pin of a component instance; -1 for any other pin.
    int boundString(size_t instance, size_t pin) const;
    bool isComponent(size_t instance) const
    {
        return instance < counts_.blocks && ((components_ >> instance) & 1u) != 0u;
    }
    // Out of range: empty values.
    StringInit initialString(size_t index) const;
    int32_t initialData(size_t index) const;
    SymbolInfo symbol(size_t index) const;

private:
    struct Counts {
        uint16_t inputBits;
        uint16_t outputBits;
        uint16_t memoryBits;
        uint16_t inputWords;
        uint16_t outputWords;
        uint16_t dataCells;
        uint16_t strings;
        uint16_t blocks;
        uint16_t symbols;
        uint16_t instructions;
        uint16_t retainedBits;
        uint16_t retainedCells;
    };

    static constexpr size_t kHeaderSize = 48;
    static constexpr size_t kInstructionSize = 8;
    static_assert(kMaxBlocks <= 64, "components_ holds one bit per instance");
    static_assert(kMaxProgramSize <= 0xFFFF, "offsets are stored on 16 bits");

    void clear();
    LoadResult readHeader(const uint8_t* data, size_t size);
    // The section readers advance `offset`, which never passes the end of the file.
    LoadResult readCode(size_t& offset) const;
    LoadResult readBlocks(size_t& offset, const BlockRegistry& blocks,
                          const ComponentResolver* components);
    LoadResult readStrings(size_t& offset);
    LoadResult readData(size_t& offset);
    LoadResult readSymbols(size_t& offset);
    LoadResult checkText(size_t offset, size_t length, LoadError zeroError) const;
    bool componentNameTaken(size_t instance, size_t offset) const;
    LoadResult checkSymbolNames();
    int compareSymbolNames(uint16_t left, uint16_t right) const;
    LoadError checkInstruction(size_t index) const;
    bool pinExists(const Instruction& instruction, PinDirection direction) const;
    LoadResult checkCode() const;
    LoadResult checkFlow();
    bool reach(size_t target, uint8_t depth);
    uint32_t instructionCycles(const Instruction& instruction) const;
    uint32_t sumCycles() const;

    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    size_t dataOffset_ = 0;
    Counts counts_ = {};
    uint32_t worstCaseCycles_ = 0;
    uint32_t crc_ = 0;
    bool valid_ = false;
    uint64_t components_ = 0;
    const BlockType* blockTypes_[kMaxBlocks] = {};
    uint16_t blockOffsets_[kMaxBlocks] = {};
    uint16_t bindingOffsets_[kMaxBlocks] = {};  // string bindings of each instance
    uint16_t stringOffsets_[kMaxStrings] = {};
    uint16_t symbolOffsets_[kMaxSymbols] = {};
    // Work area of the stack analysis: depth on entry of each instruction.
    uint8_t depths_[kMaxInstructions] = {};
};

inline Instruction Program::instruction(size_t index) const
{
    if (index >= counts_.instructions) {
        return {static_cast<Opcode>(0xFF), 0, 0, 0};
    }
    const uint8_t* at = data_ + kHeaderSize + index * kInstructionSize;
    return {static_cast<Opcode>(at[0]), at[1], readU16(at + 2), readI32(at + 4)};
}

}  // namespace plc
