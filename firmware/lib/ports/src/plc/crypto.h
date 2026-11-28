// Random numbers and password hashing. Chip code implements it; tests use a fake.
#pragma once

#include <cstddef>
#include <cstdint>

namespace plc {

class Crypto {
public:
    // Fills with random bytes. False on failure: the bytes are then not to be used.
    virtual bool random(uint8_t* data, size_t size) = 0;
    // PBKDF2 with HMAC-SHA-256. Slow on purpose. False on failure.
    virtual bool derive(const uint8_t* password, size_t passwordSize, const uint8_t* salt,
                        size_t saltSize, uint32_t iterations, uint8_t* key, size_t keySize) = 0;

protected:
    virtual ~Crypto() = default;
};

}  // namespace plc
