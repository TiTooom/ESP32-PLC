// The pins, I2C buses and clock of an ESP32.
#pragma once

#include <Wire.h>

#include <cstdint>

#include <plc/board.h>
#include <plc/hardware.h>
#include <plc/ports.h>

namespace plc {

// Time limit of an I2C transaction: a failed one must leave room in a 10 ms scan.
inline constexpr uint16_t kI2cTimeoutMs = 4;

class Esp32Pins final : public DigitalPins {
public:
    bool configureInput(uint8_t pin, BoardPull pull) override;
    bool configureOutput(uint8_t pin, bool level) override;
    bool read(uint8_t pin) override;
    bool write(uint8_t pin, bool level) override;
};

// One bus, used by one task only: the Arduino core waits without limit for a bus that
// another task holds.
class Esp32I2cBus final : public I2cBus {
public:
    explicit Esp32I2cBus(TwoWire& wire) : wire_(wire) {}

    // To be called once before any transaction. False on failure.
    bool begin(const BoardI2cBus& bus);

    bool writeRegister(uint8_t address, uint8_t reg, uint8_t value) override;
    bool readRegister(uint8_t address, uint8_t reg, uint8_t& value) override;

private:
    TwoWire& wire_;
    bool ready_ = false;
};

class Esp32Clock final : public Clock {
public:
    uint32_t nowMs() override;
    uint32_t nowUs() override;
};

}  // namespace plc
