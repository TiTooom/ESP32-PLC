#include <plc/program_store.h>

#include <cstring>

#include <plc/config.h>
#include <plc/crc32.h>

namespace plc {
namespace {

// Record: "PREC", version, active slot, previous slot, 0, CRC-32 of those 8 bytes.
constexpr size_t kRecordSize = 12;
constexpr size_t kCheckedSize = 8;
constexpr uint8_t kRecordVersion = 1;
constexpr uint8_t kMagic[4] = {'P', 'R', 'E', 'C'};

StorageFile fileOf(uint8_t slot)
{
    return slot == 0 ? StorageFile::kProgramA : StorageFile::kProgramB;
}

void writeCheck(uint8_t* record)
{
    const uint32_t check = crc32(record, kCheckedSize);
    for (size_t i = 0; i < 4; ++i) {
        record[kCheckedSize + i] = static_cast<uint8_t>(check >> (8 * i));
    }
}

}  // namespace

StoreState ProgramStore::open()
{
    active_ = kNone;
    previous_ = kNone;
    // Larger than a record, so that a longer file is seen as such.
    uint8_t record[kRecordSize + 4] = {};
    const size_t size = storage_.read(StorageFile::kProgramRecord, record, sizeof(record));
    if (size == 0) return StoreState::kEmpty;

    uint8_t expected[kRecordSize] = {};
    std::memcpy(expected, record, kCheckedSize);
    writeCheck(expected);
    const uint8_t active = record[5];
    const uint8_t previous = record[6];
    const auto known = [](uint8_t slot) { return slot <= 1 || slot == kNone; };
    if (size != kRecordSize || std::memcmp(record, expected, kRecordSize) != 0 ||
        std::memcmp(record, kMagic, sizeof(kMagic)) != 0 || record[4] != kRecordVersion ||
        !known(active) || !known(previous) || (active != kNone && active == previous)) {
        return StoreState::kCorrupt;
    }
    active_ = active;
    previous_ = previous;
    return StoreState::kReady;
}

size_t ProgramStore::read(Which which, uint8_t* data, size_t capacity)
{
    const uint8_t slot = which == Which::kActive ? active_ : previous_;
    return slot == kNone ? 0 : storage_.read(fileOf(slot), data, capacity);
}

bool ProgramStore::save(const uint8_t* data, size_t size, uint8_t* scratch, size_t capacity)
{
    if (data == nullptr || scratch == nullptr || size == 0 || size > kMaxProgramSize ||
        capacity < size) {
        return false;
    }
    const uint8_t spare = active_ == 0 ? 1 : 0;
    // The record must stop naming the slot before it is overwritten.
    if (previous_ == spare && !commit(active_, kNone)) return false;
    if (!storage_.write(fileOf(spare), data, size)) return false;
    if (storage_.read(fileOf(spare), scratch, capacity) != size ||
        std::memcmp(scratch, data, size) != 0) {
        return false;
    }
    return commit(spare, active_);
}

bool ProgramStore::revert()
{
    return hasPrevious() && commit(previous_, kNone);
}

bool ProgramStore::discard()
{
    return commit(kNone, kNone);
}

// The choice in memory changes only once it is in flash.
bool ProgramStore::commit(uint8_t active, uint8_t previous)
{
    uint8_t record[kRecordSize] = {};
    std::memcpy(record, kMagic, sizeof(kMagic));
    record[4] = kRecordVersion;
    record[5] = active;
    record[6] = previous;
    writeCheck(record);
    if (!storage_.write(StorageFile::kProgramRecord, record, sizeof(record))) return false;
    active_ = active;
    previous_ = previous;
    return true;
}

}  // namespace plc
