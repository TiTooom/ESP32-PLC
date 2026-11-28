// The storage as the web task sees it: writes are made by the scan task.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/scan_mailbox.h>
#include <plc/storage.h>

namespace plc {

// Reads go straight to the storage. A write is handed to the scan task, which refuses it
// during a run, so that one task writes to flash and never while a program runs. Used by
// the one task that calls the mailbox, never by the scan task: it would wait for itself.
class RelayStorage final : public Storage {
public:
    // Both must outlive the object.
    RelayStorage(Storage& storage, ScanMailbox& mailbox) : storage_(storage), mailbox_(mailbox)
    {
    }

    size_t read(StorageFile file, uint8_t* data, size_t capacity) override
    {
        return storage_.read(file, data, capacity);
    }
    bool exists(StorageFile file) override { return storage_.exists(file); }
    bool write(StorageFile file, const uint8_t* data, size_t size) override;

    // True if the latest write was refused because a program runs.
    bool refusedByRun() const { return refused_; }
    // True if the scan did not take the latest write.
    bool unanswered() const { return unanswered_; }

private:
    Storage& storage_;
    ScanMailbox& mailbox_;
    bool refused_ = false;
    bool unanswered_ = false;
};

}  // namespace plc
