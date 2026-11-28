// Settings of the station itself, kept in one file.
#pragma once

#include <plc/account.h>
#include <plc/network_settings.h>
#include <plc/storage.h>

namespace plc {

// A new object holds the factory values.
struct StationSettings {
    bool autoStart = false;  // the program runs from the next start-up on
};

// settings always receives usable values: the factory ones unless the file is valid.
SettingsSource loadStationSettings(Storage& storage, StationSettings& settings);

// kSaved or kWriteFailed. Writes to flash: never during a run.
SettingsSave saveStationSettings(Storage& storage, const StationSettings& settings);

// True if the program starts by itself: asked by the settings, or by a demonstration
// build, and only on a board that has a password. Without one nobody could stop it.
bool startsAlone(const StationSettings& settings, AccountState account, bool demonstration);

}  // namespace plc
