// Keeps the retained variables: after each run in a memory that a restart of the
// processor keeps, and in flash, when asked, against a loss of power.
#pragma once

#include <cstdint>

#include <plc/config.h>
#include <plc/retain_link.h>
#include <plc/storage.h>

namespace plc {

// One copy of the retained values of a program. No initial value on purpose.
struct RetainedImage {
    uint32_t magic;
    uint32_t sequence;  // of two sound copies, the later one holds; wraps
    uint32_t programCrc;
    uint16_t bitCount;
    uint16_t cellCount;
    uint8_t bits[kMaxBits];
    int32_t cells[kMaxDataCells];
    uint32_t check;  // CRC-32 of the fields above, over the used values only
};

// To be placed in a memory that is not cleared at start-up. Two copies, written in turn,
// so that a restart in the middle of a write leaves one whole.
struct RetainedMemory {
    RetainedImage copies[2];
};

enum class PersistResult : uint8_t { kUnchanged, kWritten, kFailed };

class RetainKeeper final : public RetainLink {
public:
    // Both must outlive the keeper.
    RetainKeeper(RetainedMemory& memory, Storage& storage)
        : memory_(memory), storage_(storage)
    {
    }

    // At start-up, before any other function: keeps the sound copy of the memory, or
    // takes the one in flash when there is none.
    void open();

    void restore(const Program& program, Memory& memory) override;
    void capture(const Program& program, const Memory& memory) override;

    // Writes the latest copy to flash if its values differ from those written before.
    // Never during a run.
    PersistResult persist();

private:
    RetainedMemory& memory_;
    Storage& storage_;
    int latest_ = -1;  // sound copy that holds, -1 if none
    bool opened_ = false;
    bool persisted_ = false;
    uint32_t persistedContent_ = 0;
};

}  // namespace plc
