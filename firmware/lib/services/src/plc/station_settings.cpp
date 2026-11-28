#include <plc/station_settings.h>

#include <cstring>

#include <plc/bytes.h>
#include <plc/crc32.h>

namespace plc {
namespace {

// File: "STAT", version, 1 to start alone and 0 not to, 2 zeros, CRC-32 of those bytes.
constexpr uint8_t kMagic[4] = {'S', 'T', 'A', 'T'};
constexpr uint8_t kVersion = 1;
constexpr size_t kCheckedSize = 8;
constexpr size_t kFileSize = kCheckedSize + 4;

}  // namespace

SettingsSource loadStationSettings(Storage& storage, StationSettings& settings)
{
    settings = StationSettings{};
    // A longer file reads as nothing, and is then seen to exist.
    uint8_t file[kFileSize] = {};
    const size_t size = storage.read(StorageFile::kStation, file, sizeof(file));
    if (size == 0) {
        return storage.exists(StorageFile::kStation) ? SettingsSource::kDamaged
                                                     : SettingsSource::kFactory;
    }
    if (size != kFileSize || std::memcmp(file, kMagic, sizeof(kMagic)) != 0 ||
        file[4] != kVersion || file[5] > 1 || file[6] != 0 || file[7] != 0 ||
        readU32(file + kCheckedSize) != crc32(file, kCheckedSize)) {
        return SettingsSource::kDamaged;
    }
    settings.autoStart = file[5] == 1;
    return SettingsSource::kStored;
}

SettingsSave saveStationSettings(Storage& storage, const StationSettings& settings)
{
    uint8_t file[kFileSize] = {};
    std::memcpy(file, kMagic, sizeof(kMagic));
    file[4] = kVersion;
    file[5] = settings.autoStart ? 1 : 0;
    const uint32_t check = crc32(file, kCheckedSize);
    for (size_t i = 0; i < 4; ++i) {
        file[kCheckedSize + i] = static_cast<uint8_t>(check >> (8 * i));
    }
    return storage.write(StorageFile::kStation, file, sizeof(file)) ? SettingsSave::kSaved
                                                                    : SettingsSave::kWriteFailed;
}

bool startsAlone(const StationSettings& settings, AccountState account, bool demonstration)
{
    return (settings.autoStart || demonstration) && account == AccountState::kSet;
}

}  // namespace plc
