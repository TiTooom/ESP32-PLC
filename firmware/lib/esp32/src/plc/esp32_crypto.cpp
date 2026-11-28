#include <plc/esp32_crypto.h>

#include <bootloader_random.h>
#include <esp_random.h>
#include <mbedtls/pkcs5.h>

#include <algorithm>

namespace plc {

bool Esp32Crypto::begin()
{
    if (ready_) return true;
    // The entropy source of the boot loader, which works without the radio.
    bootloader_random_enable();
    esp_fill_random(seed_, sizeof(seed_));
    bootloader_random_disable();
    mbedtls_ctr_drbg_init(&drbg_);
    ready_ = mbedtls_ctr_drbg_seed(&drbg_, &Esp32Crypto::entropy, this, nullptr, 0) == 0;
    return ready_;
}

int Esp32Crypto::entropy(void* self, unsigned char* out, size_t size)
{
    const Esp32Crypto& crypto = *static_cast<const Esp32Crypto*>(self);
    esp_fill_random(out, size);
    for (size_t i = 0; i < size; ++i) out[i] ^= crypto.seed_[i % kSeedSize];
    return 0;
}

bool Esp32Crypto::random(uint8_t* data, size_t size)
{
    if (!ready_ || data == nullptr) return false;
    while (size != 0) {
        const size_t part = std::min<size_t>(size, MBEDTLS_CTR_DRBG_MAX_REQUEST);
        if (mbedtls_ctr_drbg_random(&drbg_, data, part) != 0) return false;
        data += part;
        size -= part;
    }
    return true;
}

bool Esp32Crypto::derive(const uint8_t* password, size_t passwordSize, const uint8_t* salt,
                         size_t saltSize, uint32_t iterations, uint8_t* key, size_t keySize)
{
    return mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, password, passwordSize, salt,
                                         saltSize, iterations,
                                         static_cast<uint32_t>(keySize), key) == 0;
}

}  // namespace plc
