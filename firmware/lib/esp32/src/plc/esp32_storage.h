// The firmware files on the LittleFS partition of the flash.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/storage.h>

namespace plc {

// Written by one task at a time; LittleFS serialises the reads of another one.
class Esp32Storage final : public Storage {
public:
    // Mounts the partition, and formats it if it cannot be mounted: a new board, or lost
    // content. False if it cannot be used; reads and writes then fail.
    bool begin();
    bool formatted() const { return formatted_; }

    size_t read(StorageFile file, uint8_t* data, size_t capacity) override;
    bool exists(StorageFile file) override;
    // Written beside the file, then renamed over it.
    bool write(StorageFile file, const uint8_t* data, size_t size) override;

private:
    bool mounted_ = false;
    bool formatted_ = false;
};

}  // namespace plc
