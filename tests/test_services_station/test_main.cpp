// Settings of the station: whether its program starts by itself.
#include <plc/station_settings.h>
#include <unity.h>

#include <cstdio>
#include <vector>

#include "../common/fake_storage.h"
#include "../common/program_builder.h"

using plc::AccountState;
using plc::SettingsSave;
using plc::SettingsSource;
using plc::StationSettings;
using plc::StorageFile;

void setUp() {}
void tearDown() {}

static void assertSource(SettingsSource expected, SettingsSource actual)
{
    TEST_ASSERT_EQUAL(static_cast<int>(expected), static_cast<int>(actual));
}

static void test_factory_value_is_no_automatic_start()
{
    FakeStorage storage;
    StationSettings settings;
    settings.autoStart = true;
    assertSource(SettingsSource::kFactory, plc::loadStationSettings(storage, settings));
    TEST_ASSERT_FALSE(settings.autoStart);
    TEST_ASSERT_EQUAL(0, storage.writes);
}

static void test_saved_value_is_read_back()
{
    for (const bool wanted : {true, false}) {
        FakeStorage storage;
        StationSettings settings;
        settings.autoStart = wanted;
        TEST_ASSERT_TRUE(plc::saveStationSettings(storage, settings) == SettingsSave::kSaved);
        StationSettings read;
        read.autoStart = !wanted;
        assertSource(SettingsSource::kStored, plc::loadStationSettings(storage, read));
        TEST_ASSERT_EQUAL(wanted, read.autoStart);
        TEST_ASSERT_EQUAL(1, storage.files.count(StorageFile::kStation));
    }
}

static void test_failed_write_keeps_the_file()
{
    FakeStorage storage;
    StationSettings settings;
    settings.autoStart = true;
    plc::saveStationSettings(storage, settings);
    storage.writesLeft = 0;
    TEST_ASSERT_TRUE(plc::saveStationSettings(storage, StationSettings{}) ==
                     SettingsSave::kWriteFailed);
    StationSettings read;
    plc::loadStationSettings(storage, read);
    TEST_ASSERT_TRUE(read.autoStart);
}

// A file that cannot be trusted never starts a machine.
static void assertDamaged(const std::vector<uint8_t>& file, const char* message)
{
    FakeStorage storage;
    storage.files[StorageFile::kStation] = file;
    StationSettings settings;
    settings.autoStart = true;
    TEST_ASSERT_TRUE_MESSAGE(
        plc::loadStationSettings(storage, settings) == SettingsSource::kDamaged, message);
    TEST_ASSERT_FALSE_MESSAGE(settings.autoStart, message);
}

static void test_damaged_files()
{
    FakeStorage storage;
    StationSettings settings;
    settings.autoStart = true;
    plc::saveStationSettings(storage, settings);
    const std::vector<uint8_t> file = storage.files[StorageFile::kStation];
    for (size_t i = 0; i < file.size(); ++i) {
        std::vector<uint8_t> damaged = file;
        damaged[i] ^= 0x01;
        char message[32];
        std::snprintf(message, sizeof(message), "byte %u", static_cast<unsigned>(i));
        assertDamaged(damaged, message);
    }
    for (size_t size = 0; size < file.size(); ++size) {
        assertDamaged({file.begin(), file.begin() + size}, "shorter");
    }
    std::vector<uint8_t> longer = file;
    longer.push_back(0);
    assertDamaged(longer, "longer");
    // A right check over a wrong content.
    for (const size_t at : {size_t{0}, size_t{4}, size_t{5}, size_t{6}}) {
        std::vector<uint8_t> bytes = file;
        bytes[at] = 7;
        const uint32_t check = pb::crc32(bytes.data(), bytes.size() - 4);
        for (size_t i = 0; i < 4; ++i) {
            bytes[bytes.size() - 4 + i] = static_cast<uint8_t>(check >> (8 * i));
        }
        assertDamaged(bytes, "content");
    }
}

static void test_a_program_starts_alone_only_with_a_password()
{
    StationSettings on;
    on.autoStart = true;
    const StationSettings off;
    TEST_ASSERT_TRUE(plc::startsAlone(on, AccountState::kSet, false));
    TEST_ASSERT_FALSE(plc::startsAlone(off, AccountState::kSet, false));
    TEST_ASSERT_TRUE(plc::startsAlone(off, AccountState::kSet, true));  // demonstration
    for (const AccountState account : {AccountState::kNone, AccountState::kDamaged}) {
        TEST_ASSERT_FALSE(plc::startsAlone(on, account, false));
        TEST_ASSERT_FALSE(plc::startsAlone(on, account, true));
    }
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_factory_value_is_no_automatic_start);
    RUN_TEST(test_saved_value_is_read_back);
    RUN_TEST(test_failed_write_keeps_the_file);
    RUN_TEST(test_damaged_files);
    RUN_TEST(test_a_program_starts_alone_only_with_a_password);
    return UNITY_END();
}
