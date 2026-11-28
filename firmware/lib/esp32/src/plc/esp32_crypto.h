// Random numbers and password hashing of an ESP32 (hardware generator and mbedTLS).
#pragma once

#include <cstddef>
#include <cstdint>

#include <mbedtls/ctr_drbg.h>

#include <plc/crypto.h>

namespace plc {

// Random numbers come from a deterministic generator (CTR_DRBG) seeded with true random
// numbers: the hardware generator alone gives them only while the radio is on, and a
// board on Ethernet has it off. Used by one task at a time.
class Esp32Crypto final : public Crypto {
public:
    // Draws the seed. To be called once, at the very start: it uses the analog converter
    // and the radio must be off. False on failure: random then fails.
    bool begin();

    bool random(uint8_t* data, size_t size) override;
    bool derive(const uint8_t* password, size_t passwordSize, const uint8_t* salt,
                size_t saltSize, uint32_t iterations, uint8_t* key, size_t keySize) override;

private:
    static constexpr size_t kSeedSize = 32;

    // The source of the generator: the seed mixed with what the hardware gives now.
    static int entropy(void* self, unsigned char* out, size_t size);

    uint8_t seed_[kSeedSize] = {};
    mbedtls_ctr_drbg_context drbg_;
    bool ready_ = false;
};

}  // namespace plc
