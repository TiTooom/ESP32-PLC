// A storage in memory, with failures on demand.
#pragma once

#include <plc/storage.h>

#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <vector>

class FakeStorage : public plc::Storage {
public:
    static constexpr uint32_t kNever = 0xFFFFFFFFu;

    std::map<plc::StorageFile, std::vector<uint8_t>> files;
    // Number of writes that still succeed: the following ones fail and change nothing,
    // as after a power cut.
    uint32_t writesLeft = kNever;
    uint32_t reads = 0;
    uint32_t writes = 0;  // attempts
    bool corruptWrites = false;  // writes succeed but keep other bytes
    std::function<void()> onWrite;  // called during each attempt

    size_t read(plc::StorageFile file, uint8_t* data, size_t capacity) override
    {
        ++reads;
        const auto found = files.find(file);
        if (found == files.end() || found->second.empty() || found->second.size() > capacity) {
            return 0;
        }
        std::memcpy(data, found->second.data(), found->second.size());
        return found->second.size();
    }

    bool exists(plc::StorageFile file) override { return files.count(file) != 0; }

    bool write(plc::StorageFile file, const uint8_t* data, size_t size) override
    {
        ++writes;
        if (onWrite) onWrite();
        if (writesLeft == 0) return false;
        if (writesLeft != kNever) --writesLeft;
        files[file].assign(data, data + size);
        if (corruptWrites && size != 0) files[file][size / 2] ^= 0x5A;
        return true;
    }
};
