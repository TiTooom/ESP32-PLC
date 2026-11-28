// Login, sessions and the limit of wrong passwords.
#include <plc/auth.h>
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <set>
#include <string>

#include "../common/fake_crypto.h"
#include "../common/fake_storage.h"
#include "../common/random.h"

using plc::Account;
using plc::Auth;
using plc::AuthReply;
using plc::AuthResult;
using plc::Origin;
using plc::Peer;

static uint32_t seed = 0;

static const char* const kPassword = "correct horse";
static const char* const kWrong = "wrong password";

void setUp() {}
void tearDown() {}

static void assertResult(AuthResult expected, AuthResult actual)
{
    TEST_ASSERT_EQUAL(static_cast<int>(expected), static_cast<int>(actual));
}

struct Board {
    FakeStorage storage;
    FakeCrypto crypto;
    Account account{storage, crypto, 3};
    Auth auth{account, crypto};
    uint32_t now = 1000;

    Board() { account.load(); }

    // A board with its password; returns the token of its first session.
    std::string create()
    {
        const AuthReply reply = auth.createPassword(kPassword, now);
        assertResult(AuthResult::kDone, reply.result);
        return reply.token;
    }
    // address: of the machine the request comes from.
    AuthReply login(const char* password = kPassword, Origin origin = Origin::kHotspot,
                    uint32_t address = 1)
    {
        return auth.login(password, Peer{origin, address}, now);
    }
    bool check(const std::string& token) { return auth.check(token, now); }
    void fail(int times, Origin origin = Origin::kHotspot, uint32_t address = 1)
    {
        for (int i = 0; i < times; ++i) {
            assertResult(AuthResult::kWrongPassword, login(kWrong, origin, address).result);
        }
    }
};

static void assertNoToken(const AuthReply& reply)
{
    TEST_ASSERT_EQUAL_STRING("", reply.token);
}

static void test_first_password_opens_a_session()
{
    Board board;
    const std::string token = board.create();
    TEST_ASSERT_EQUAL(plc::kTokenLength, token.size());
    TEST_ASSERT_EQUAL(plc::kTokenLength, std::strspn(token.c_str(), "0123456789abcdef"));
    TEST_ASSERT_TRUE(board.check(token));
}

static void test_first_password_only_once()
{
    Board board;
    board.create();
    const AuthReply reply = board.auth.createPassword("another password", board.now);
    assertResult(AuthResult::kRefused, reply.result);
    assertNoToken(reply);
    assertResult(AuthResult::kDone, board.login().result);
}

static void test_unacceptable_first_password()
{
    Board board;
    const AuthReply reply = board.auth.createPassword("short", board.now);
    assertResult(AuthResult::kBadPassword, reply.result);
    assertNoToken(reply);
}

static void test_login_without_an_account()
{
    Board board;
    const AuthReply reply = board.login();
    assertResult(AuthResult::kRefused, reply.result);
    assertNoToken(reply);
}

static void test_login()
{
    Board board;
    board.create();
    const AuthReply wrong = board.login(kWrong);
    assertResult(AuthResult::kWrongPassword, wrong.result);
    assertNoToken(wrong);
    const AuthReply right = board.login();
    assertResult(AuthResult::kDone, right.result);
    TEST_ASSERT_TRUE(board.check(right.token));
}

static void test_other_tokens_are_refused()
{
    Board board;
    const std::string token = board.create();
    TEST_ASSERT_FALSE(board.check(""));
    TEST_ASSERT_FALSE(board.check(std::string(plc::kTokenLength, '0')));
    TEST_ASSERT_FALSE(board.check(token.substr(1)));
    TEST_ASSERT_FALSE(board.check(token + "0"));
    TEST_ASSERT_FALSE(board.check(std::string(token.size(), '\0')));
    for (size_t i = 0; i < token.size(); ++i) {
        std::string other = token;
        other[i] = other[i] == '0' ? '1' : '0';
        TEST_ASSERT_FALSE(board.check(other));
    }
    Rng rng(seed);
    for (int round = 0; round < 2000; ++round) {
        std::string noise(rng.below(70), ' ');
        for (char& c : noise) c = static_cast<char>(rng.byte());
        TEST_ASSERT_FALSE(board.check(noise));
    }
    TEST_ASSERT_TRUE(board.check(token));
}

static void test_logout()
{
    Board board;
    const std::string first = board.create();
    const std::string second = board.login().token;
    board.auth.logout("nothing");
    board.auth.logout(first);
    TEST_ASSERT_FALSE(board.check(first));
    TEST_ASSERT_TRUE(board.check(second));
}

static void test_idle_session_ends()
{
    Board board;
    const std::string token = board.create();
    for (int i = 0; i < 10; ++i) {
        board.now += plc::kSessionIdleMs - 1;
        TEST_ASSERT_TRUE(board.check(token));
    }
    board.now += plc::kSessionIdleMs;
    TEST_ASSERT_FALSE(board.check(token));
}

static void test_session_ends_even_when_used()
{
    Board board;
    const std::string token = board.create();
    const uint32_t opened = board.now;
    while (board.now - opened + 60000 < plc::kSessionLifeMs) {
        board.now += 60000;
        TEST_ASSERT_TRUE(board.check(token));
    }
    board.now = opened + plc::kSessionLifeMs;
    TEST_ASSERT_FALSE(board.check(token));
}

static void test_expired_session_does_not_come_back()
{
    Board board;
    const std::string token = board.create();
    board.now += plc::kSessionIdleMs;
    board.auth.expire(board.now);
    board.now -= plc::kSessionIdleMs;  // as after a whole turn of the counter
    TEST_ASSERT_FALSE(board.check(token));
}

static void test_sessions_across_the_wrap_of_the_clock()
{
    Board board;
    board.now = 0xFFFFFFFFu - 1000u;
    const std::string token = board.create();
    board.now += 5000;
    TEST_ASSERT_TRUE(board.check(token));
    board.now += plc::kSessionIdleMs;
    TEST_ASSERT_FALSE(board.check(token));
}

static void test_the_least_used_session_makes_room()
{
    Board board;
    std::string tokens[plc::kMaxSessions];
    tokens[0] = board.create();
    for (size_t i = 1; i < plc::kMaxSessions; ++i) {
        board.now += 10;
        tokens[i] = board.login().token;
    }
    for (size_t i = 0; i < plc::kMaxSessions; ++i) {
        if (i == 2) continue;
        board.now += 10;
        TEST_ASSERT_TRUE(board.check(tokens[i]));
    }
    board.now += 10;
    const std::string last = board.login().token;
    TEST_ASSERT_TRUE(board.check(last));
    for (size_t i = 0; i < plc::kMaxSessions; ++i) {
        TEST_ASSERT_EQUAL(i != 2, board.check(tokens[i]));
    }
}

static void test_tokens_differ()
{
    Board board;
    std::set<std::string> seen{board.create()};
    for (int i = 0; i < 200; ++i) seen.insert(board.login().token);
    TEST_ASSERT_EQUAL(201, seen.size());
}

static void test_no_session_without_random_numbers()
{
    Board board;
    board.create();
    board.crypto.failRandom = true;
    const AuthReply reply = board.login();
    assertResult(AuthResult::kFailed, reply.result);
    assertNoToken(reply);
}

static void test_wrong_passwords_are_slowed_down()
{
    Board board;
    board.create();
    board.fail(plc::kFreeAttempts);
    const uint32_t hashed = board.crypto.derives;
    for (const char* password : {kWrong, kPassword}) {
        const AuthReply reply = board.login(password);
        assertResult(AuthResult::kWait, reply.result);
        TEST_ASSERT_EQUAL(plc::kAttemptWaitMs, reply.waitMs);
        assertNoToken(reply);
    }
    TEST_ASSERT_EQUAL(hashed, board.crypto.derives);
    board.now += plc::kAttemptWaitMs - 1;
    const AuthReply early = board.login();
    assertResult(AuthResult::kWait, early.result);
    TEST_ASSERT_EQUAL(1, early.waitMs);
    board.now += 1;  // the refused attempts did not push the end back
    board.fail(1);
    assertResult(AuthResult::kWait, board.login().result);
    board.now += plc::kAttemptWaitMs;
    assertResult(AuthResult::kDone, board.login().result);
    board.fail(plc::kFreeAttempts);  // the right password cleared the count
}

static void test_a_right_password_clears_the_count()
{
    Board board;
    board.create();
    for (int i = 0; i < 10; ++i) {
        board.fail(plc::kFreeAttempts - 1);
        assertResult(AuthResult::kDone, board.login().result);
    }
}

static void test_each_network_has_its_own_count()
{
    Board board;
    board.create();
    board.fail(plc::kFreeAttempts, Origin::kPlant);
    assertResult(AuthResult::kWait, board.login(kPassword, Origin::kPlant).result);
    assertResult(AuthResult::kDone, board.login(kPassword, Origin::kHotspot).result);
    assertResult(AuthResult::kWait, board.login(kPassword, Origin::kPlant).result);
}

static void test_another_machine_is_not_slowed_down()
{
    Board board;
    board.create();
    board.fail(plc::kFreeAttempts, Origin::kPlant, 10);
    assertResult(AuthResult::kDone, board.login(kPassword, Origin::kPlant, 11).result);
    assertResult(AuthResult::kWait, board.login(kPassword, Origin::kPlant, 10).result);
}

static void test_one_machine_cannot_keep_the_others_out()
{
    Board board;
    board.create();
    for (int tick = 1; tick <= 36000; ++tick) {  // an hour, ten attempts a second
        board.now += 100;
        board.login(kWrong, Origin::kPlant, 10);
        if (tick % 600 == 0) {
            assertResult(AuthResult::kDone, board.login(kPassword, Origin::kPlant, 11).result);
        }
    }
}

// Many addresses: the guesses of a whole network stay bounded.
static void test_a_network_has_a_budget()
{
    Board board;
    board.create();
    const uint32_t before = board.crypto.derives;
    for (int tick = 1; tick <= 36000; ++tick) {
        board.now += 100;
        board.login(kWrong, Origin::kPlant, 100 + tick % 200);
    }
    const uint32_t guesses = board.crypto.derives - before;
    TEST_ASSERT_TRUE(guesses >= 3600000u / plc::kNetworkRefillMs);
    TEST_ASSERT_TRUE(guesses <= plc::kNetworkAttempts + 3600000u / plc::kNetworkRefillMs);
}

static void test_a_spent_budget_refills()
{
    Board board;
    board.create();
    for (uint32_t i = 0; i < plc::kNetworkAttempts; ++i) board.fail(1, Origin::kPlant, 100 + i);
    const AuthReply refused = board.login(kPassword, Origin::kPlant, 11);
    assertResult(AuthResult::kWait, refused.result);
    TEST_ASSERT_EQUAL(plc::kNetworkRefillMs, refused.waitMs);
    assertResult(AuthResult::kDone, board.login(kPassword, Origin::kHotspot, 11).result);
    board.now += plc::kNetworkRefillMs - 1;
    assertResult(AuthResult::kWait, board.login(kPassword, Origin::kPlant, 11).result);
    board.now += 1;
    board.fail(1, Origin::kPlant, 12);
    assertResult(AuthResult::kWait, board.login(kPassword, Origin::kPlant, 11).result);
    board.now += plc::kNetworkAttempts * plc::kNetworkRefillMs;
    for (uint32_t i = 0; i < plc::kNetworkAttempts; ++i) board.fail(1, Origin::kPlant, 200 + i);
}

static void test_a_right_password_gives_back_its_share()
{
    Board board;
    board.create();
    for (int i = 0; i < 100; ++i) {  // an owner who often mistypes, without any pause
        board.fail(plc::kFreeAttempts - 1);
        assertResult(AuthResult::kDone, board.login().result);
    }
}

static void test_a_quiet_machine_is_forgotten()
{
    Board board;
    board.create();
    board.fail(plc::kFreeAttempts);
    board.now += plc::kForgetMs;
    board.fail(plc::kFreeAttempts);
    assertResult(AuthResult::kWait, board.login().result);
}

static void test_an_old_wait_does_not_come_back()
{
    Board board;
    board.create();
    board.fail(plc::kFreeAttempts);
    for (uint32_t i = 0; i < plc::kNetworkAttempts - plc::kFreeAttempts; ++i) {
        board.fail(1, Origin::kHotspot, 100 + i);
    }
    board.now += plc::kForgetMs;
    board.auth.expire(board.now);
    board.now -= plc::kForgetMs;  // as after a whole turn of the counter
    assertResult(AuthResult::kDone, board.login().result);
}

// More machines than are remembered: the one silent for the longest is dropped.
static void test_the_oldest_machine_makes_room()
{
    Board board;
    board.create();
    for (uint32_t machine = 0; machine <= plc::kMaxSources; ++machine) {
        board.now += 60000;  // the budget keeps up
        if (machine == 0 || machine == 1) {
            board.fail(plc::kFreeAttempts, Origin::kPlant, machine);
        } else {
            board.fail(1, Origin::kPlant, machine);
        }
    }
    board.now += 1;
    // The second oldest is still remembered, with its wrong passwords.
    board.fail(1, Origin::kPlant, 1);
    assertResult(AuthResult::kWait, board.login(kPassword, Origin::kPlant, 1).result);
    board.fail(2, Origin::kPlant, 0);  // the oldest starts afresh
}

static void test_hashing_failure_is_not_a_wrong_password()
{
    Board board;
    board.create();
    board.crypto.failDerive = true;
    for (int i = 0; i < 20; ++i) assertResult(AuthResult::kFailed, board.login().result);
    board.crypto.failDerive = false;
    assertResult(AuthResult::kDone, board.login().result);
}

static void test_change_of_password()
{
    Board board;
    const std::string first = board.create();
    const std::string second = board.login().token;
    const AuthReply reply = board.auth.changePassword(
        first, kPassword, "another password", Peer{Origin::kHotspot, 1}, board.now);
    assertResult(AuthResult::kDone, reply.result);
    TEST_ASSERT_FALSE(board.check(first));
    TEST_ASSERT_FALSE(board.check(second));
    assertResult(AuthResult::kWrongPassword, board.login().result);
    assertResult(AuthResult::kDone, board.login("another password").result);
}

static void test_change_of_password_needs_everything()
{
    Board board;
    const std::string token = board.create();
    const auto change = [&](const std::string& session, const char* current, const char* next) {
        return board.auth
            .changePassword(session, current, next, Peer{Origin::kHotspot, 1}, board.now)
            .result;
    };
    assertResult(AuthResult::kNotLoggedIn, change("nothing", kPassword, "another password"));
    assertResult(AuthResult::kBadPassword, change(token, kPassword, "short"));
    assertResult(AuthResult::kWrongPassword, change(token, kWrong, "another password"));
    board.storage.writesLeft = 0;
    assertResult(AuthResult::kWriteFailed, change(token, kPassword, "another password"));
    TEST_ASSERT_TRUE(board.check(token));
    assertResult(AuthResult::kDone, board.login().result);
}

static void test_change_of_password_cannot_be_used_to_guess()
{
    Board board;
    const std::string token = board.create();
    for (int i = 0; i < plc::kFreeAttempts; ++i) {
        board.auth.changePassword(token, kWrong, "another password", Peer{Origin::kPlant, 1},
                                  board.now);
    }
    const AuthReply reply = board.auth.changePassword(
        token, kPassword, "another password", Peer{Origin::kPlant, 1}, board.now);
    assertResult(AuthResult::kWait, reply.result);
    TEST_ASSERT_EQUAL(plc::kAttemptWaitMs, reply.waitMs);
    assertResult(AuthResult::kWait, board.login(kPassword, Origin::kPlant).result);
}

static void test_erased_account_ends_every_session()
{
    Board board;
    const std::string token = board.create();
    board.account.erase();
    TEST_ASSERT_FALSE(board.check(token));
    board.create();
    TEST_ASSERT_FALSE(board.check(token));
}

static void test_sessions_end_at_once_even_unchecked()
{
    Board board;
    const std::string token = board.create();
    board.account.erase();
    board.account.create(kPassword);  // not seen by the sessions in between
    TEST_ASSERT_FALSE(board.check(token));
}

int main()
{
    seed = testSeed(0x00A07711u);
    UNITY_BEGIN();
    RUN_TEST(test_first_password_opens_a_session);
    RUN_TEST(test_first_password_only_once);
    RUN_TEST(test_unacceptable_first_password);
    RUN_TEST(test_login_without_an_account);
    RUN_TEST(test_login);
    RUN_TEST(test_other_tokens_are_refused);
    RUN_TEST(test_logout);
    RUN_TEST(test_idle_session_ends);
    RUN_TEST(test_session_ends_even_when_used);
    RUN_TEST(test_expired_session_does_not_come_back);
    RUN_TEST(test_sessions_across_the_wrap_of_the_clock);
    RUN_TEST(test_the_least_used_session_makes_room);
    RUN_TEST(test_tokens_differ);
    RUN_TEST(test_no_session_without_random_numbers);
    RUN_TEST(test_wrong_passwords_are_slowed_down);
    RUN_TEST(test_a_right_password_clears_the_count);
    RUN_TEST(test_each_network_has_its_own_count);
    RUN_TEST(test_another_machine_is_not_slowed_down);
    RUN_TEST(test_one_machine_cannot_keep_the_others_out);
    RUN_TEST(test_a_network_has_a_budget);
    RUN_TEST(test_a_spent_budget_refills);
    RUN_TEST(test_a_right_password_gives_back_its_share);
    RUN_TEST(test_a_quiet_machine_is_forgotten);
    RUN_TEST(test_an_old_wait_does_not_come_back);
    RUN_TEST(test_the_oldest_machine_makes_room);
    RUN_TEST(test_hashing_failure_is_not_a_wrong_password);
    RUN_TEST(test_change_of_password);
    RUN_TEST(test_change_of_password_needs_everything);
    RUN_TEST(test_change_of_password_cannot_be_used_to_guess);
    RUN_TEST(test_erased_account_ends_every_session);
    RUN_TEST(test_sessions_end_at_once_even_unchecked);
    return UNITY_END();
}
