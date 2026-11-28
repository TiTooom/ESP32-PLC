// Memory image of a running program.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/config.h>
#include <plc/program.h>
#include <plc/types.h>

namespace plc {

// Fixed size, enough for the largest program. Large object, meant for static storage.
class Memory {
public:
    // Restores the initial values of the program, zero elsewhere. The input image
    // belongs to the I/O and is left unchanged.
    void reset(const Program& program);

    // State of a block instance: kBlockStateSize bytes aligned on 8. nullptr if the
    // instance is out of range.
    void* blockState(size_t instance)
    {
        return instance < kMaxBlocks ? states_[instance] : nullptr;
    }

    InputImage input = {};
    OutputImage output = {};
    uint8_t memoryBits[kMaxBits] = {};
    int32_t data[kMaxDataCells] = {};
    StringSlot strings[kMaxStrings] = {};
    int32_t pins[kMaxBlocks][kMaxPins] = {};

private:
    static constexpr size_t kStateAlignment = 8;
    static_assert(kBlockStateSize % kStateAlignment == 0, "every state must stay aligned");

    alignas(kStateAlignment) uint8_t states_[kMaxBlocks][kBlockStateSize] = {};
};

}  // namespace plc
