#include <plc/retain_keeper.h>

#include <cstddef>
#include <cstring>

#include <plc/crc32.h>

namespace plc {
namespace {

constexpr uint32_t kMagic = 0x4E544552;  // "RETN"

// CRC of what the values are: the program and the values, without the sequence.
uint32_t contentOf(const RetainedImage& image)
{
    uint32_t crc = crc32(&image.programCrc, offsetof(RetainedImage, bits) -
                                                offsetof(RetainedImage, programCrc));
    crc = crc32(image.bits, image.bitCount, crc);
    return crc32(image.cells, image.cellCount * sizeof(int32_t), crc);
}

uint32_t checkOf(const RetainedImage& image)
{
    return crc32(&image, offsetof(RetainedImage, programCrc), contentOf(image));
}

bool sound(const RetainedImage& image)
{
    // The counts bound the check: they come first.
    return image.magic == kMagic && image.bitCount <= kMaxBits &&
           image.cellCount <= kMaxDataCells && image.check == checkOf(image);
}

}  // namespace

void RetainKeeper::open()
{
    opened_ = true;
    persisted_ = false;
    latest_ = -1;
    for (int i = 0; i < 2; ++i) {
        const RetainedImage& copy = memory_.copies[i];
        if (!sound(copy)) continue;
        // Signed difference: right across the wrap of the sequence.
        if (latest_ < 0 || static_cast<int32_t>(copy.sequence -
                                                memory_.copies[latest_].sequence) > 0) {
            latest_ = i;
        }
    }
    if (latest_ >= 0) return;

    RetainedImage& first = memory_.copies[0];
    const size_t size = storage_.read(StorageFile::kRetained,
                                      reinterpret_cast<uint8_t*>(&first), sizeof(first));
    if (size == sizeof(first) && sound(first)) {
        latest_ = 0;
        persisted_ = true;
        persistedContent_ = contentOf(first);
    } else {
        first.magic = 0;
    }
}

void RetainKeeper::restore(const Program& program, Memory& memory)
{
    if (latest_ < 0) return;
    const RetainedImage& image = memory_.copies[latest_];
    if (!sound(image) || image.programCrc != program.crc() ||
        image.bitCount != program.retainedBitCount() ||
        image.cellCount != program.retainedDataCount()) {
        return;
    }
    std::memcpy(memory.memoryBits, image.bits, image.bitCount);
    std::memcpy(memory.data, image.cells, image.cellCount * sizeof(int32_t));
}

void RetainKeeper::capture(const Program& program, const Memory& memory)
{
    const uint16_t bits = program.retainedBitCount();
    const uint16_t cells = program.retainedDataCount();
    if (!opened_ || (bits == 0 && cells == 0) || bits > kMaxBits || cells > kMaxDataCells) {
        return;
    }
    const int target = latest_ == 0 ? 1 : 0;
    const uint32_t sequence = latest_ < 0 ? 1 : memory_.copies[latest_].sequence + 1;
    RetainedImage& image = memory_.copies[target];
    image.magic = kMagic;
    image.sequence = sequence;
    image.programCrc = program.crc();
    image.bitCount = bits;
    image.cellCount = cells;
    std::memcpy(image.bits, memory.memoryBits, bits);
    std::memcpy(image.cells, memory.data, cells * sizeof(int32_t));
    // Last: until then the copy is not sound.
    image.check = checkOf(image);
    latest_ = target;
}

PersistResult RetainKeeper::persist()
{
    if (latest_ < 0) return PersistResult::kUnchanged;
    const RetainedImage& image = memory_.copies[latest_];
    const uint32_t content = contentOf(image);
    if (persisted_ && content == persistedContent_) return PersistResult::kUnchanged;
    if (!storage_.write(StorageFile::kRetained, reinterpret_cast<const uint8_t*>(&image),
                        sizeof(image))) {
        return PersistResult::kFailed;
    }
    persisted_ = true;
    persistedContent_ = content;
    return PersistResult::kWritten;
}

}  // namespace plc
