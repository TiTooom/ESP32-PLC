// The administrator password of a board: only a salted hash of it is kept.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include <plc/crypto.h>
#include <plc/storage.h>

namespace plc {

inline constexpr size_t kMinAdminPassword = 8;  // bytes
inline constexpr size_t kMaxAdminPassword = 64;
// Cost of one hash for a new password. Not measured on a chip.
inline constexpr uint32_t kHashIterations = 10000;
inline constexpr uint32_t kMaxHashIterations = 100000;  // a stored cost above is refused
inline constexpr size_t kSaltSize = 16;
inline constexpr size_t kHashSize = 32;

enum class AccountState : uint8_t {
    kNone,     // no password: the first visitor creates one
    kSet,
    kDamaged,  // the file cannot be trusted: nobody gets in until it is erased
};

enum class AuthResult : uint8_t {
    kDone,
    kWrongPassword,
    kBadPassword,  // the new password is not acceptable
    kRefused,      // the state of the account does not allow it
    kWait,         // too many wrong passwords
    kNotLoggedIn,
    kWriteFailed,
    kFailed,       // no random numbers, or hashing failed
};

// 8 to 64 bytes without control characters.
bool acceptablePassword(std::string_view password);

// Used by one task. Hashing takes long; create, replace and erase write to flash: never
// during a run.
class Account {
public:
    // The storage and the crypto must outlive the account.
    Account(Storage& storage, Crypto& crypto, uint32_t iterations = kHashIterations);

    // To be called once, before any other function.
    AccountState load();
    AccountState state() const { return state_; }
    // Changes whenever the password may have: what was granted before is void.
    uint32_t generation() const { return generation_; }

    AuthResult create(std::string_view password);  // only without a password
    AuthResult verify(std::string_view password);
    // Only with a password. The caller checks the former one.
    AuthResult replace(std::string_view password);
    AuthResult erase();  // whatever the state

private:
    AuthResult store(std::string_view password);
    bool write(AccountState state, uint32_t iterations, const uint8_t* salt,
               const uint8_t* hash);

    Storage& storage_;
    Crypto& crypto_;
    const uint32_t newIterations_;
    AccountState state_ = AccountState::kDamaged;  // until loaded
    uint32_t generation_ = 0;
    uint32_t iterations_ = 0;
    uint8_t salt_[kSaltSize] = {};
    uint8_t hash_[kHashSize] = {};
};

// Compares in a time that does not depend on where the bytes differ.
bool sameSecret(const void* a, const void* b, size_t size);
// Zeroes bytes that must not linger in memory; the compiler cannot leave it out.
void wipe(void* data, size_t size);

}  // namespace plc
