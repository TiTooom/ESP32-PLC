// Stack effect and used operands of each instruction.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/types.h>

namespace plc {

inline constexpr uint8_t kOperandA = 1;
inline constexpr uint8_t kOperandB = 2;
inline constexpr uint8_t kOperandC = 4;

struct OpcodeInfo {
    bool known;
    uint8_t pops;
    uint8_t pushes;
    uint8_t operands;  // mask of kOperandA, kOperandB, kOperandC
};

// Source of the table below.
constexpr OpcodeInfo describeOpcode(Opcode opcode)
{
    switch (opcode) {
        case Opcode::kNop:
        case Opcode::kEnd:
            return {true, 0, 0, 0};
        case Opcode::kPush:
            return {true, 0, 1, kOperandC};
        case Opcode::kLoad:
            return {true, 0, 1, kOperandA | kOperandB};
        case Opcode::kStore:
            return {true, 1, 0, kOperandA | kOperandB};
        case Opcode::kDup:
            return {true, 1, 2, 0};
        case Opcode::kDrop:
            return {true, 1, 0, 0};
        case Opcode::kSwap:
            return {true, 2, 2, 0};
        case Opcode::kSel:
            return {true, 3, 1, 0};
        case Opcode::kAnd:
        case Opcode::kOr:
        case Opcode::kXor:
        case Opcode::kAdd:
        case Opcode::kSub:
        case Opcode::kMul:
        case Opcode::kDiv:
        case Opcode::kMod:
        case Opcode::kMin:
        case Opcode::kMax:
        case Opcode::kEq:
        case Opcode::kNe:
        case Opcode::kLt:
        case Opcode::kLe:
        case Opcode::kGt:
        case Opcode::kGe:
        case Opcode::kFAdd:
        case Opcode::kFSub:
        case Opcode::kFMul:
        case Opcode::kFDiv:
        case Opcode::kFMin:
        case Opcode::kFMax:
        case Opcode::kFEq:
        case Opcode::kFNe:
        case Opcode::kFLt:
        case Opcode::kFLe:
        case Opcode::kFGt:
        case Opcode::kFGe:
            return {true, 2, 1, 0};
        case Opcode::kNot:
        case Opcode::kNeg:
        case Opcode::kAbs:
        case Opcode::kFNeg:
        case Opcode::kFAbs:
        case Opcode::kIToF:
        case Opcode::kFToI:
        case Opcode::kIToInt:
        case Opcode::kIToBool:
            return {true, 1, 1, 0};
        case Opcode::kJmp:
            return {true, 0, 0, kOperandC};
        case Opcode::kJz:
            return {true, 1, 0, kOperandC};
        case Opcode::kLoop:
            return {true, 0, 0, kOperandA | kOperandB | kOperandC};
        case Opcode::kSetPin:
            return {true, 1, 0, kOperandA | kOperandB};
        case Opcode::kGetPin:
            return {true, 0, 1, kOperandA | kOperandB};
        case Opcode::kCall:
            return {true, 0, 0, kOperandB};
        case Opcode::kSCopy:
            return {true, 0, 0, kOperandB | kOperandC};
        case Opcode::kSEq:
            return {true, 0, 1, kOperandB | kOperandC};
    }
    return {false, 0, 0, 0};  // a byte that names no instruction
}

inline constexpr size_t kOpcodeValues = 256;  // every value of an opcode byte

struct OpcodeTable {
    OpcodeInfo entries[kOpcodeValues];
};

constexpr OpcodeTable makeOpcodeTable()
{
    OpcodeTable table = {};
    for (size_t code = 0; code < kOpcodeValues; ++code) {
        table.entries[code] = describeOpcode(static_cast<Opcode>(code));
    }
    return table;
}

// Built at compile time: a lookup is one indexed read.
inline constexpr OpcodeTable kOpcodeTable = makeOpcodeTable();

inline const OpcodeInfo& opcodeInfo(Opcode opcode)
{
    return kOpcodeTable.entries[static_cast<uint8_t>(opcode)];
}

}  // namespace plc
