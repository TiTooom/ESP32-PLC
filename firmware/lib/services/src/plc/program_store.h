// Two program slots in flash: the program in use and the one before it.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/storage.h>

namespace plc {

enum class StoreState : uint8_t {
    kEmpty,    // no program was ever saved
    kReady,    // the choice of programs was read
    kCorrupt,  // that choice cannot be read: no program is used
};

// A record file names the slots. It is replaced as a whole after the slot it names has
// been written and read back, so a power cut leaves a whole program in use. The store
// does not check the content of a program: the controller does.
class ProgramStore {
public:
    enum class Which : uint8_t { kActive, kPrevious };

    // The storage must outlive the store.
    explicit ProgramStore(Storage& storage) : storage_(storage) {}

    // To be called once, before any other function.
    StoreState open();

    bool hasActive() const { return active_ != kNone; }
    bool hasPrevious() const { return previous_ != kNone; }

    // Returns the size of the program, or 0 if there is none or it cannot be read.
    size_t read(Which which, uint8_t* data, size_t capacity);

    // Writes the program into the free slot and makes it the active one; the active one
    // becomes the previous one. scratch: at least as large as the program, for the
    // reading back. Writes to flash: never during a run.
    bool save(const uint8_t* data, size_t size, uint8_t* scratch, size_t capacity);

    // The previous program becomes the active one, and there is no previous one any more.
    bool revert();
    // No program is used any more.
    bool discard();

private:
    static constexpr uint8_t kNone = 0xFF;

    bool commit(uint8_t active, uint8_t previous);

    Storage& storage_;
    uint8_t active_ = kNone;
    uint8_t previous_ = kNone;
};

}  // namespace plc
