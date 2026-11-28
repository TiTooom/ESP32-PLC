#include <plc/esp32_crypto.h>

#include <esp_random.h>
#include <mbedtls/pkcs5.h>

namespace plc {

bool Esp32Crypto::random(uint8_t* data, size_t size)
{
    if (data == nullptr) return false;
    esp_fill_random(data, size);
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
