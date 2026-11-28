// Random numbers and password hashing of an ESP32 (hardware generator and mbedTLS).
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/crypto.h>

namespace plc {

class Esp32Crypto final : public Crypto {
public:
    // True random numbers only while the radio (Wi-Fi or Bluetooth) is on.
    bool random(uint8_t* data, size_t size) override;
    bool derive(const uint8_t* password, size_t passwordSize, const uint8_t* salt,
                size_t saltSize, uint32_t iterations, uint8_t* key, size_t keySize) override;
};

}  // namespace plc
