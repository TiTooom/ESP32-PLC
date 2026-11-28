// The administrator password: rules, file, and the reset by a held button.
#include <plc/account.h>
#include <plc/factory_reset.h>
#include <plc/network_settings.h>
#include <unity.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "../common/fake_crypto.h"
#include "../common/fake_storage.h"
#include "../common/program_builder.h"

using plc::Account;
using plc::AccountState;
using plc::AuthResult;
using plc::HoldDetector;
using plc::StorageFile;

static const char* const kPassword = "correct horse";

void setUp() {}
void tearDown() {}

static void assertResult(AuthResult expected, AuthResult actual)
{
    TEST_ASSERT_EQUAL(static_cast<int>(expected), static_cast<int>(actual));
}

static void assertState(AccountState expected, AccountState actual)
{
    TEST_ASSERT_EQUAL(static_cast<int>(expected), static_cast<int>(actual));
}

struct Board {
    FakeStorage storage;
    FakeCrypto crypto;
    Account account{storage, crypto, 7};

    Board() { account.load(); }
    void create() { assertResult(AuthResult::kDone, account.create(kPassword)); }
};

static void test_new_board_has_no_account()
{
    Board board;
    assertState(AccountState::kNone, board.account.state());
    assertResult(AuthResult::kRefused, board.account.verify(kPassword));
    assertResult(AuthResult::kRefused, board.account.replace(kPassword));
    TEST_ASSERT_EQUAL(0, board.storage.writes);
}

static void test_password_rules()
{
    TEST_ASSERT_FALSE(plc::acceptablePassword(""));
    TEST_ASSERT_FALSE(plc::acceptablePassword("1234567"));
    TEST_ASSERT_TRUE(plc::acceptablePassword("12345678"));
    TEST_ASSERT_TRUE(plc::acceptablePassword(std::string(64, 'p')));
    TEST_ASSERT_FALSE(plc::acceptablePassword(std::string(65, 'p')));
    TEST_ASSERT_TRUE(plc::acceptablePassword("mot de passe \xC3\xA9"));
    TEST_ASSERT_FALSE(plc::acceptablePassword("1234567\n"));
    TEST_ASSERT_FALSE(plc::acceptablePassword("1234567\x7F"));
    TEST_ASSERT_FALSE(plc::acceptablePassword(std::string("1234\0" "5678", 9)));
}

static void test_created_password_is_the_only_one_accepted()
{
    Board board;
    board.create();
    assertState(AccountState::kSet, board.account.state());
    assertResult(AuthResult::kDone, board.account.verify(kPassword));
    for (const char* wrong : {"correct hors", "correct horse ", "Correct horse", "wrong password"}) {
        assertResult(AuthResult::kWrongPassword, board.account.verify(wrong));
    }
}

static void test_unacceptable_attempt_is_not_hashed()
{
    Board board;
    board.create();
    const uint32_t before = board.crypto.derives;
    assertResult(AuthResult::kWrongPassword, board.account.verify(""));
    assertResult(AuthResult::kWrongPassword, board.account.verify(std::string(100000, 'x')));
    TEST_ASSERT_EQUAL(before, board.crypto.derives);
}

static void test_password_is_not_written()
{
    Board board;
    board.create();
    const std::vector<uint8_t>& file = board.storage.files[StorageFile::kAccount];
    const std::string password = kPassword;
    TEST_ASSERT_TRUE(std::search(file.begin(), file.end(), password.begin(), password.end()) ==
                     file.end());
}

static void test_same_password_gives_another_file()
{
    Board board;
    board.create();
    const std::vector<uint8_t> first = board.storage.files[StorageFile::kAccount];
    assertResult(AuthResult::kDone, board.account.replace(kPassword));
    TEST_ASSERT_TRUE(first != board.storage.files[StorageFile::kAccount]);
}

static void test_account_survives_a_restart()
{
    Board board;
    board.create();
    Account other(board.storage, board.crypto);  // another default cost
    assertState(AccountState::kSet, other.load());
    assertResult(AuthResult::kDone, other.verify(kPassword));
    TEST_ASSERT_EQUAL(7, board.crypto.lastIterations);  // the stored one
}

static void test_cost_is_bounded()
{
    FakeStorage storage;
    FakeCrypto crypto;
    for (uint32_t asked : {0u, 0xFFFFFFFFu}) {
        Account account(storage, crypto, asked);
        account.erase();
        assertResult(AuthResult::kDone, account.create(kPassword));
        TEST_ASSERT_TRUE(crypto.lastIterations >= 1);
        TEST_ASSERT_TRUE(crypto.lastIterations <= plc::kMaxHashIterations);
    }
}

static void test_create_needs_no_account()
{
    Board board;
    board.create();
    assertResult(AuthResult::kRefused, board.account.create("another password"));
    assertResult(AuthResult::kDone, board.account.verify(kPassword));
}

static void test_unacceptable_password_is_not_written()
{
    Board board;
    assertResult(AuthResult::kBadPassword, board.account.create("short"));
    TEST_ASSERT_EQUAL(0, board.storage.writes);
    board.create();
    assertResult(AuthResult::kBadPassword, board.account.replace("short"));
    TEST_ASSERT_EQUAL(1, board.storage.writes);
}

static void test_crypto_failures_write_nothing()
{
    Board board;
    board.crypto.failRandom = true;
    assertResult(AuthResult::kFailed, board.account.create(kPassword));
    board.crypto.failRandom = false;
    board.crypto.failDerive = true;
    assertResult(AuthResult::kFailed, board.account.create(kPassword));
    TEST_ASSERT_EQUAL(0, board.storage.writes);
    assertState(AccountState::kNone, board.account.state());
    board.crypto.failDerive = false;
    board.create();
    board.crypto.failDerive = true;
    assertResult(AuthResult::kFailed, board.account.verify(kPassword));
}

static void test_failed_write_changes_nothing()
{
    Board board;
    board.storage.writesLeft = 0;
    const uint32_t generation = board.account.generation();
    assertResult(AuthResult::kWriteFailed, board.account.create(kPassword));
    assertState(AccountState::kNone, board.account.state());
    TEST_ASSERT_EQUAL(generation, board.account.generation());

    board.storage.writesLeft = FakeStorage::kNever;
    board.create();
    board.storage.writesLeft = 0;
    assertResult(AuthResult::kWriteFailed, board.account.replace("another password"));
    assertResult(AuthResult::kWriteFailed, board.account.erase());
    assertState(AccountState::kSet, board.account.state());
    assertResult(AuthResult::kDone, board.account.verify(kPassword));
}

static void test_replace_and_erase()
{
    Board board;
    board.create();
    assertResult(AuthResult::kDone, board.account.replace("another password"));
    assertResult(AuthResult::kWrongPassword, board.account.verify(kPassword));
    assertResult(AuthResult::kDone, board.account.verify("another password"));
    assertResult(AuthResult::kDone, board.account.erase());
    assertState(AccountState::kNone, board.account.state());
    assertState(AccountState::kNone, board.account.load());
    board.create();
}

static void test_generation_follows_the_password()
{
    Board board;
    std::vector<uint32_t> seen{board.account.generation()};
    board.create();
    seen.push_back(board.account.generation());
    board.account.replace("another password");
    seen.push_back(board.account.generation());
    board.account.erase();
    seen.push_back(board.account.generation());
    board.account.load();
    seen.push_back(board.account.generation());
    for (size_t i = 1; i < seen.size(); ++i) TEST_ASSERT_TRUE(seen[i] != seen[i - 1]);
}

// A file that cannot be trusted: nobody gets in, nobody takes the board.
static void assertLocked(const std::vector<uint8_t>& file, const char* message)
{
    FakeStorage storage;
    FakeCrypto crypto;
    storage.files[StorageFile::kAccount] = file;
    Account account(storage, crypto);
    TEST_ASSERT_TRUE_MESSAGE(account.load() == AccountState::kDamaged, message);
    TEST_ASSERT_TRUE_MESSAGE(account.create(kPassword) == AuthResult::kRefused, message);
    TEST_ASSERT_TRUE_MESSAGE(account.verify(kPassword) == AuthResult::kRefused, message);
    TEST_ASSERT_TRUE_MESSAGE(account.replace(kPassword) == AuthResult::kRefused, message);
    TEST_ASSERT_EQUAL_MESSAGE(0, storage.writes, message);
    TEST_ASSERT_TRUE_MESSAGE(account.erase() == AuthResult::kDone, message);
    TEST_ASSERT_TRUE_MESSAGE(account.create(kPassword) == AuthResult::kDone, message);
}

static std::vector<uint8_t> savedFile()
{
    Board board;
    board.create();
    return board.storage.files[StorageFile::kAccount];
}

static void test_every_changed_byte_locks_the_account()
{
    const std::vector<uint8_t> file = savedFile();
    for (size_t i = 0; i < file.size(); ++i) {
        std::vector<uint8_t> damaged = file;
        damaged[i] ^= 0x01;
        char message[32];
        std::snprintf(message, sizeof(message), "byte %u", static_cast<unsigned>(i));
        assertLocked(damaged, message);
    }
}

static void test_wrong_size_locks_the_account()
{
    const std::vector<uint8_t> file = savedFile();
    for (size_t size = 0; size < file.size(); ++size) {
        assertLocked({file.begin(), file.begin() + size}, "shorter");
    }
    std::vector<uint8_t> longer = file;
    longer.push_back(0);
    assertLocked(longer, "longer");
}

// A file whose check is right but whose content is not.
static void test_wrong_content_locks_the_account()
{
    const std::vector<uint8_t> file = savedFile();
    const auto sealed = [](std::vector<uint8_t> bytes) {
        const size_t checked = bytes.size() - 4;
        const uint32_t check = pb::crc32(bytes.data(), checked);
        for (size_t i = 0; i < 4; ++i) {
            bytes[checked + i] = static_cast<uint8_t>(check >> (8 * i));
        }
        return bytes;
    };
    TEST_ASSERT_TRUE(sealed(file) == file);  // the layout the cases below rely on
    const auto changed = [&](size_t at, uint8_t value, const char* message) {
        std::vector<uint8_t> bytes = file;
        bytes[at] = value;
        assertLocked(sealed(bytes), message);
    };
    changed(0, 'X', "magic");
    changed(4, 2, "version");
    changed(5, 2, "unknown state");
    changed(6, 1, "unused byte");
    changed(8, 0, "no cost");
    changed(11, 0xFF, "cost too high");
}

static void test_factory_reset()
{
    Board board;
    board.create();
    plc::NetworkSettings settings;
    settings.configured = true;
    TEST_ASSERT_TRUE(plc::saveNetworkSettings(board.storage, settings) ==
                     plc::SettingsSave::kSaved);
    board.storage.files[StorageFile::kProgramA] = {1, 2, 3};

    TEST_ASSERT_TRUE(plc::factoryReset(board.storage, board.account));
    assertState(AccountState::kNone, board.account.state());
    plc::NetworkSettings read;
    TEST_ASSERT_TRUE(plc::loadNetworkSettings(board.storage, read) ==
                     plc::SettingsSource::kStored);
    TEST_ASSERT_FALSE(read.configured);
    TEST_ASSERT_TRUE((board.storage.files[StorageFile::kProgramA] ==
                      std::vector<uint8_t>{1, 2, 3}));
}

// The password never goes before the network is back to factory: a board must not be
// open to the first visitor of the plant network.
static void test_factory_reset_keeps_the_password_if_the_network_stays()
{
    Board board;
    board.create();
    board.storage.writesLeft = 0;
    TEST_ASSERT_FALSE(plc::factoryReset(board.storage, board.account));
    assertState(AccountState::kSet, board.account.state());

    board.storage.writesLeft = 1;  // the network only
    TEST_ASSERT_FALSE(plc::factoryReset(board.storage, board.account));
    assertState(AccountState::kSet, board.account.state());
    TEST_ASSERT_EQUAL(1, board.storage.files.count(StorageFile::kNetwork));
}

// One look every 100 ms; true if the detector fired.
static bool hold(HoldDetector& detector, bool pressed, uint32_t ms, uint32_t& now)
{
    int fired = 0;
    while (ms > 0) {
        const uint32_t step = ms < 100 ? ms : 100;
        now += step;
        ms -= step;
        if (detector.update(pressed, now)) ++fired;
    }
    TEST_ASSERT_TRUE(fired <= 1);
    return fired == 1;
}

static void test_held_button_fires_once()
{
    HoldDetector detector;
    uint32_t now = 500;
    TEST_ASSERT_FALSE(hold(detector, false, 100, now));
    TEST_ASSERT_FALSE(detector.update(true, now));  // the press starts here
    TEST_ASSERT_FALSE(hold(detector, true, plc::kResetHoldMs - 1, now));
    TEST_ASSERT_TRUE(hold(detector, true, 1, now));
    TEST_ASSERT_FALSE(hold(detector, true, 120000, now));
    TEST_ASSERT_FALSE(hold(detector, false, 100, now));
    TEST_ASSERT_TRUE(hold(detector, true, plc::kResetHoldMs + 100, now));
}

static void test_release_starts_the_delay_again()
{
    HoldDetector detector;
    uint32_t now = 0;
    detector.update(false, now);
    for (int i = 0; i < 10; ++i) {
        TEST_ASSERT_FALSE(hold(detector, true, 9000, now));
        TEST_ASSERT_FALSE(hold(detector, false, 100, now));
    }
}

static void test_button_pressed_from_the_start_never_fires()
{
    HoldDetector detector;  // a stuck button would erase at every start
    uint32_t now = 0;
    TEST_ASSERT_FALSE(hold(detector, true, 3600000, now));
}

static void test_unwatched_time_does_not_count()
{
    HoldDetector detector;
    uint32_t now = 0;
    detector.update(false, now);
    TEST_ASSERT_FALSE(hold(detector, true, 5000, now));
    now += plc::kButtonGapMs + 1;  // nobody looked
    TEST_ASSERT_FALSE(detector.update(true, now));
    TEST_ASSERT_FALSE(hold(detector, true, plc::kResetHoldMs - 100, now));
    TEST_ASSERT_TRUE(hold(detector, true, 200, now));
}

static void test_hold_across_the_wrap_of_the_clock()
{
    HoldDetector detector;
    uint32_t now = 0xFFFFFFFFu - 4000u;
    detector.update(false, now);
    detector.update(true, now);
    TEST_ASSERT_FALSE(hold(detector, true, plc::kResetHoldMs - 1, now));
    TEST_ASSERT_TRUE(hold(detector, true, 1, now));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_new_board_has_no_account);
    RUN_TEST(test_password_rules);
    RUN_TEST(test_created_password_is_the_only_one_accepted);
    RUN_TEST(test_unacceptable_attempt_is_not_hashed);
    RUN_TEST(test_password_is_not_written);
    RUN_TEST(test_same_password_gives_another_file);
    RUN_TEST(test_account_survives_a_restart);
    RUN_TEST(test_cost_is_bounded);
    RUN_TEST(test_create_needs_no_account);
    RUN_TEST(test_unacceptable_password_is_not_written);
    RUN_TEST(test_crypto_failures_write_nothing);
    RUN_TEST(test_failed_write_changes_nothing);
    RUN_TEST(test_replace_and_erase);
    RUN_TEST(test_generation_follows_the_password);
    RUN_TEST(test_every_changed_byte_locks_the_account);
    RUN_TEST(test_wrong_size_locks_the_account);
    RUN_TEST(test_wrong_content_locks_the_account);
    RUN_TEST(test_factory_reset);
    RUN_TEST(test_factory_reset_keeps_the_password_if_the_network_stays);
    RUN_TEST(test_held_button_fires_once);
    RUN_TEST(test_release_starts_the_delay_again);
    RUN_TEST(test_button_pressed_from_the_start_never_fires);
    RUN_TEST(test_unwatched_time_does_not_count);
    RUN_TEST(test_hold_across_the_wrap_of_the_clock);
    return UNITY_END();
}
