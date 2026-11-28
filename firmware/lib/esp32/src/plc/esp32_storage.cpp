#include <plc/esp32_storage.h>

#include <LittleFS.h>

namespace plc {
namespace {

constexpr const char* kNewFile = "/new.tmp";

const char* pathOf(StorageFile file)
{
    switch (file) {
        case StorageFile::kProgramA: return "/program_a.bin";
        case StorageFile::kProgramB: return "/program_b.bin";
        case StorageFile::kProgramRecord: return "/program.rec";
        case StorageFile::kRetained: return "/retained.bin";
    }
    return nullptr;
}

}  // namespace

bool Esp32Storage::begin()
{
    mounted_ = LittleFS.begin(false);
    if (!mounted_) {
        mounted_ = LittleFS.begin(true);
        formatted_ = mounted_;
    }
    return mounted_;
}

size_t Esp32Storage::read(StorageFile file, uint8_t* data, size_t capacity)
{
    const char* path = pathOf(file);
    if (!mounted_ || path == nullptr || !LittleFS.exists(path)) return 0;
    File opened = LittleFS.open(path, "r");
    if (!opened) return 0;
    const size_t size = opened.size();
    const bool whole = size != 0 && size <= capacity && opened.read(data, size) == size;
    opened.close();
    return whole ? size : 0;
}

bool Esp32Storage::write(StorageFile file, const uint8_t* data, size_t size)
{
    const char* path = pathOf(file);
    if (!mounted_ || path == nullptr) return false;
    File opened = LittleFS.open(kNewFile, "w", true);
    if (!opened) return false;
    const size_t written = opened.write(data, size);
    opened.close();
    // close tells nothing: the size is read back.
    File check = LittleFS.open(kNewFile, "r");
    const bool whole = written == size && check && check.size() == size;
    check.close();
    if (!whole || !LittleFS.rename(kNewFile, path)) {
        LittleFS.remove(kNewFile);
        return false;
    }
    return true;
}

}  // namespace plc
