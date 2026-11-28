#include <plc/account.h>

#include <algorithm>
#include <cstring>

#include <plc/bytes.h>
#include <plc/crc32.h>

namespace plc {
namespace {

// File: "ACCT", version, 1 with a password and 0 without, 2 zeros, cost, salt, hash,
// CRC-32 of what precedes.
constexpr uint8_t kMagic[4] = {'A', 'C', 'C', 'T'};
constexpr uint8_t kVersion = 1;
constexpr size_t kSaltAt = 12;
constexpr size_t kHashAt = kSaltAt + kSaltSize;
constexpr size_t kCheckedSize = kHashAt + kHashSize;
constexpr size_t kFileSize = kCheckedSize + 4;

void writeU32(uint8_t* at, uint32_t value)
{
    for (size_t i = 0; i < 4; ++i) at[i] = static_cast<uint8_t>(value >> (8 * i));
}

const uint8_t* bytesOf(std::string_view text)
{
    return reinterpret_cast<const uint8_t*>(text.data());
}

}  // namespace

bool acceptablePassword(std::string_view password)
{
    if (password.size() < kMinAdminPassword || password.size() > kMaxAdminPassword) return false;
    return std::none_of(password.begin(), password.end(), [](char c) {
        const uint8_t byte = static_cast<uint8_t>(c);
        return byte < 0x20 || byte == 0x7F;
    });
}

bool sameSecret(const void* a, const void* b, size_t size)
{
    const volatile uint8_t* left = static_cast<const uint8_t*>(a);
    const volatile uint8_t* right = static_cast<const uint8_t*>(b);
    uint8_t difference = 0;
    for (size_t i = 0; i < size; ++i) difference |= left[i] ^ right[i];
    return difference == 0;
}

void wipe(void* data, size_t size)
{
    volatile uint8_t* bytes = static_cast<volatile uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) bytes[i] = 0;
}

Account::Account(Storage& storage, Crypto& crypto, uint32_t iterations)
    : storage_(storage),
      crypto_(crypto),
      newIterations_(std::clamp<uint32_t>(iterations, 1, kMaxHashIterations))
{
}

AccountState Account::load()
{
    ++generation_;
    // A longer file reads as nothing, and is then seen to exist.
    uint8_t file[kFileSize] = {};
    const size_t size = storage_.read(StorageFile::kAccount, file, sizeof(file));
    if (size == 0) {
        state_ = storage_.exists(StorageFile::kAccount) ? AccountState::kDamaged
                                                        : AccountState::kNone;
        return state_;
    }
    state_ = AccountState::kDamaged;
    if (size != kFileSize || std::memcmp(file, kMagic, sizeof(kMagic)) != 0 ||
        file[4] != kVersion || file[5] > 1 || file[6] != 0 || file[7] != 0 ||
        readU32(file + kCheckedSize) != crc32(file, kCheckedSize)) {
        return state_;
    }
    if (file[5] == 0) {
        state_ = AccountState::kNone;
        return state_;
    }
    const uint32_t iterations = readU32(file + 8);
    if (iterations == 0 || iterations > kMaxHashIterations) return state_;
    iterations_ = iterations;
    std::memcpy(salt_, file + kSaltAt, kSaltSize);
    std::memcpy(hash_, file + kHashAt, kHashSize);
    state_ = AccountState::kSet;
    return state_;
}

AuthResult Account::create(std::string_view password)
{
    return state_ == AccountState::kNone ? store(password) : AuthResult::kRefused;
}

AuthResult Account::replace(std::string_view password)
{
    return state_ == AccountState::kSet ? store(password) : AuthResult::kRefused;
}

AuthResult Account::verify(std::string_view password)
{
    if (state_ != AccountState::kSet) return AuthResult::kRefused;
    // No password of another form was ever accepted: nothing to hash.
    if (!acceptablePassword(password)) return AuthResult::kWrongPassword;
    uint8_t hash[kHashSize] = {};
    if (!crypto_.derive(bytesOf(password), password.size(), salt_, kSaltSize, iterations_, hash,
                        kHashSize)) {
        return AuthResult::kFailed;
    }
    const bool same = sameSecret(hash, hash_, kHashSize);
    wipe(hash, sizeof(hash));
    return same ? AuthResult::kDone : AuthResult::kWrongPassword;
}

AuthResult Account::erase()
{
    const uint8_t salt[kSaltSize] = {};
    const uint8_t hash[kHashSize] = {};
    return write(AccountState::kNone, 0, salt, hash) ? AuthResult::kDone
                                                     : AuthResult::kWriteFailed;
}

AuthResult Account::store(std::string_view password)
{
    if (!acceptablePassword(password)) return AuthResult::kBadPassword;
    uint8_t salt[kSaltSize] = {};
    uint8_t hash[kHashSize] = {};
    if (!crypto_.random(salt, kSaltSize) ||
        !crypto_.derive(bytesOf(password), password.size(), salt, kSaltSize, newIterations_, hash,
                        kHashSize)) {
        return AuthResult::kFailed;
    }
    return write(AccountState::kSet, newIterations_, salt, hash) ? AuthResult::kDone
                                                                 : AuthResult::kWriteFailed;
}

// The account in memory changes only once the file is written.
bool Account::write(AccountState state, uint32_t iterations, const uint8_t* salt,
                    const uint8_t* hash)
{
    uint8_t file[kFileSize] = {};
    std::memcpy(file, kMagic, sizeof(kMagic));
    file[4] = kVersion;
    file[5] = state == AccountState::kSet ? 1 : 0;
    writeU32(file + 8, iterations);
    std::memcpy(file + kSaltAt, salt, kSaltSize);
    std::memcpy(file + kHashAt, hash, kHashSize);
    writeU32(file + kCheckedSize, crc32(file, kCheckedSize));
    if (!storage_.write(StorageFile::kAccount, file, sizeof(file))) return false;
    state_ = state;
    iterations_ = iterations;
    std::memcpy(salt_, salt, kSaltSize);
    std::memcpy(hash_, hash, kHashSize);
    ++generation_;
    return true;
}

}  // namespace plc
