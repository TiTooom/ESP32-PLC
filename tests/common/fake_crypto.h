// Repeatable random numbers and a stand-in for password hashing, with failures on demand.
// Not cryptography: it only depends on every one of its inputs.
#pragma once

#include <plc/crypto.h>

#include <cstddef>
#include <cstdint>

class FakeCrypto : public plc::Crypto {
public:
    bool failRandom = false;
    bool failDerive = false;
    uint32_t derives = 0;  // attempts
    uint32_t lastIterations = 0;

    bool random(uint8_t* data, size_t size) override
    {
        if (failRandom) return false;
        for (size_t i = 0; i < size; ++i) data[i] = static_cast<uint8_t>(mix(++drawn_) >> 24);
        return true;
    }

    bool derive(const uint8_t* password, size_t passwordSize, const uint8_t* salt,
                size_t saltSize, uint32_t iterations, uint8_t* key, size_t keySize) override
    {
        ++derives;
        lastIterations = iterations;
        if (failDerive) return false;
        uint64_t state = 1469598103934665603ull;
        const auto take = [&state](uint64_t value) { state = (state ^ value) * 1099511628211ull; };
        take(passwordSize);
        for (size_t i = 0; i < passwordSize; ++i) take(password[i]);
        take(saltSize);
        for (size_t i = 0; i < saltSize; ++i) take(salt[i]);
        take(iterations);
        for (size_t i = 0; i < keySize; ++i) key[i] = static_cast<uint8_t>(mix(state + i) >> 32);
        return true;
    }

private:
    static uint64_t mix(uint64_t value)
    {
        value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
        value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
        return value ^ (value >> 31);
    }

    uint64_t drawn_ = 0;
};
