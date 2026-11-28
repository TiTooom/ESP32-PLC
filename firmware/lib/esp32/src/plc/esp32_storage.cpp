#include <plc/esp32_storage.h>

#include <LittleFS.h>
#include <sys/stat.h>

#include <cerrno>
#include <cstdio>

namespace plc {
namespace {

const char* pathOf(StorageFile file)
{
    switch (file) {
        case StorageFile::kProgramA: return "/program_a.bin";
        case StorageFile::kProgramB: return "/program_b.bin";
        case StorageFile::kProgramRecord: return "/program.rec";
        case StorageFile::kRetained: return "/retained.bin";
        case StorageFile::kNetwork: return "/network.cfg";
        case StorageFile::kAccount: return "/account.bin";
        case StorageFile::kProject: return "/project.dat";
        case StorageFile::kStation: return "/station.cfg";
    }
    return nullptr;
}

// Where the next content of a file is written. Each file has its own.
const char* newPathOf(StorageFile file)
{
    switch (file) {
        case StorageFile::kProgramA: return "/program_a.new";
        case StorageFile::kProgramB: return "/program_b.new";
        case StorageFile::kProgramRecord: return "/program_rec.new";
        case StorageFile::kRetained: return "/retained.new";
        case StorageFile::kNetwork: return "/network.new";
        case StorageFile::kAccount: return "/account.new";
        case StorageFile::kProject: return "/project.new";
        case StorageFile::kStation: return "/station.new";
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

// LittleFS.exists opens the file, and says no to one it cannot open: the system call
// tells why.
bool Esp32Storage::exists(StorageFile file)
{
    const char* path = pathOf(file);
    if (!mounted_ || path == nullptr) return true;  // nothing can be said
    char full[48] = {};
    std::snprintf(full, sizeof(full), "/littlefs%s", path);  // where begin mounts it
    struct stat info = {};
    return stat(full, &info) == 0 || errno != ENOENT;
}

bool Esp32Storage::write(StorageFile file, const uint8_t* data, size_t size)
{
    const char* path = pathOf(file);
    const char* fresh = newPathOf(file);
    if (!mounted_ || path == nullptr || fresh == nullptr) return false;
    File opened = LittleFS.open(fresh, "w", true);
    if (!opened) return false;
    const size_t written = opened.write(data, size);
    opened.close();
    // close tells nothing: the size is read back.
    File check = LittleFS.open(fresh, "r");
    const bool whole = written == size && check && check.size() == size;
    check.close();
    if (!whole || !LittleFS.rename(fresh, path)) {
        LittleFS.remove(fresh);
        return false;
    }
    return true;
}

}  // namespace plc
