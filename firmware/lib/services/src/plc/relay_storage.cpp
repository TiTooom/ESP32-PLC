#include <plc/relay_storage.h>

namespace plc {
namespace {

struct WriteJob final : ScanJob {
    Storage* storage;
    StorageFile file;
    const uint8_t* data;
    size_t size;
    bool written = false;
    bool refused = false;

    bool run(bool running) override
    {
        refused = running;
        if (running) return false;
        written = storage->write(file, data, size);
        return true;
    }
};

}  // namespace

bool RelayStorage::write(StorageFile file, const uint8_t* data, size_t size)
{
    WriteJob job;
    job.storage = &storage_;
    job.file = file;
    job.data = data;
    job.size = size;
    const bool answered = mailbox_.call(job);
    unanswered_ = !answered;
    refused_ = answered && job.refused;
    return answered && job.written;
}

}  // namespace plc
