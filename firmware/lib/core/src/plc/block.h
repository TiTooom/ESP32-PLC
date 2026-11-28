// Block types and their registry.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/config.h>
#include <plc/types.h>

namespace plc {

enum class PinDirection : uint8_t { kInput, kOutput };

struct PinInfo {
    const char* name;
    ValueType type;
    PinDirection direction;
};

// Static description of a block. The state of an instance starts as all zeros.
struct BlockType {
    uint32_t typeKey;
    uint16_t version;
    const char* name;
    const PinInfo* pins;
    uint8_t pinCount;
    uint16_t stateSize;
    // state: kBlockStateSize bytes aligned on 8; pins: kMaxPins cells.
    // The state is a byte buffer: access it with memcpy or create the object in it
    // with placement new, never by casting the pointer.
    void (*step)(void* state, int32_t* pins, uint32_t nowMs);
    uint16_t costCycles;  // worst case of one step in processor cycles; 0 means the default
};

// True if the pins and the state of the type fit in the engine memory.
bool fitsEngine(const BlockType& type);

// Holds pointers to block types, which must outlive the registry and its programs.
class BlockRegistry {
public:
    // False if the registry is full, the key is taken, a size is out of range, a pin
    // is a STRING or there is no step function.
    bool add(const BlockType& type);
    bool add(const BlockType&&) = delete;  // a temporary would leave a dangling pointer
    const BlockType* find(uint32_t typeKey) const;
    // The types added, in order. nullptr out of range.
    size_t count() const { return count_; }
    const BlockType* at(size_t index) const { return index < count_ ? types_[index] : nullptr; }

private:
    const BlockType* types_[kMaxBlockTypes] = {};
    size_t count_ = 0;
};

}  // namespace plc
