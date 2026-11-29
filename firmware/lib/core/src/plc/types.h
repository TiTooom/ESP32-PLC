// Value types, memory areas, instruction codes and I/O images.
#pragma once

#include <cstdint>

#include <plc/config.h>

namespace plc {

// Codes of the program format.
enum class ValueType : uint8_t {
    kBool = 0,
    kInt = 1,
    kDint = 2,
    kReal = 3,
    kTime = 4,
    kString = 5,
};

enum class Area : uint8_t {
    kI = 0,
    kQ = 1,
    kM = 2,
    kIW = 3,
    kQW = 4,
    kD = 5,
    kS = 6,
};

// External access of a symbol.
enum class Access : uint8_t {
    kInternal = 0,
    kRead = 1,
    kReadWrite = 2,
};

enum class Opcode : uint8_t {
    kNop = 0x00,
    kEnd = 0x01,
    kPush = 0x10,
    kLoad = 0x11,
    kStore = 0x12,
    kDup = 0x13,
    kDrop = 0x14,
    kSwap = 0x15,
    kSel = 0x16,
    kAnd = 0x20,
    kOr = 0x21,
    kXor = 0x22,
    kNot = 0x23,
    kAdd = 0x30,
    kSub = 0x31,
    kMul = 0x32,
    kDiv = 0x33,
    kMod = 0x34,
    kNeg = 0x35,
    kAbs = 0x36,
    kMin = 0x37,
    kMax = 0x38,
    kEq = 0x40,
    kNe = 0x41,
    kLt = 0x42,
    kLe = 0x43,
    kGt = 0x44,
    kGe = 0x45,
    kFAdd = 0x50,
    kFSub = 0x51,
    kFMul = 0x52,
    kFDiv = 0x53,
    kFNeg = 0x55,
    kFAbs = 0x56,
    kFMin = 0x57,
    kFMax = 0x58,
    kFEq = 0x60,
    kFNe = 0x61,
    kFLt = 0x62,
    kFLe = 0x63,
    kFGt = 0x64,
    kFGe = 0x65,
    kIToF = 0x70,
    kFToI = 0x71,
    kIToInt = 0x72,
    kIToBool = 0x73,
    kJmp = 0x80,
    kJz = 0x81,
    kLoop = 0x82,
    kSetPin = 0x90,
    kGetPin = 0x91,
    kCall = 0x92,
    kSCopy = 0xA0,
    kSEq = 0xA1,
};

struct InputImage {
    uint8_t bits[kMaxBits];
    int16_t words[kMaxWords];
};

struct OutputImage {
    uint8_t bits[kMaxBits];
    int16_t words[kMaxWords];
};

// text[length] is always '\0'.
struct StringSlot {
    uint8_t capacity;
    uint8_t length;
    char text[kMaxStringCapacity + 1];
};

}  // namespace plc
