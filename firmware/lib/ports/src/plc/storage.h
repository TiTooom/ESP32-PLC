// The files the firmware keeps in flash. Chip code implements it; tests use a fake.
// Writing stalls the processor for a long time: never during a run.
#pragma once

#include <cstddef>
#include <cstdint>

namespace plc {

enum class StorageFile : uint8_t {
    kProgramA,
    kProgramB,
    kProgramRecord,
    kRetained,
    kNetwork,
    kAccount,
    kProject,
    kStation,
};

class Storage {
public:
    // Reads a whole file. Returns its size, or 0 if it is absent, empty, unreadable or
    // longer than the capacity.
    virtual size_t read(StorageFile file, uint8_t* data, size_t capacity) = 0;
    // False only when the file was surely never written: true for one that cannot be
    // read, and when the storage cannot tell.
    virtual bool exists(StorageFile file) = 0;
    // Replaces a file as a whole: after a power cut it holds the old content or the new
    // one. False on failure.
    virtual bool write(StorageFile file, const uint8_t* data, size_t size) = 0;

protected:
    virtual ~Storage() = default;
};

}  // namespace plc
