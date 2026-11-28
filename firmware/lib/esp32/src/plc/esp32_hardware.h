// The pins, I2C buses and clock of an ESP32.
#pragma once

#include <Wire.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <cstddef>
#include <cstdint>

#include <plc/board.h>
#include <plc/hardware.h>
#include <plc/ports.h>
#include <plc/resources.h>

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

// Silences the logs of the I2C driver. Mounting a partition that must be formatted brings
// every log back: call this again afterwards.
void quietI2cLogs();

// One bus, which several tasks may use: each transaction waits for the bus no longer
// than its own time limit. Nothing may use the Wire object behind its back, since the
// Arduino core waits without limit.
class Esp32I2cBus final : public I2cBus {
public:
    explicit Esp32I2cBus(TwoWire& wire) : wire_(wire) {}

    // To be called once before any transaction. False on failure.
    bool begin(const BoardI2cBus& bus);

    bool writeRegister(uint8_t address, uint8_t reg, uint8_t value) override;
    bool readRegister(uint8_t address, uint8_t reg, uint8_t& value) override;

    // One transaction of 1 to kMaxI2cTransfer bytes, for the components.
    bool write(uint8_t address, const uint8_t* data, size_t size);
    bool read(uint8_t address, uint8_t* data, size_t size);

private:
    bool lock();
    void unlock() { xSemaphoreGive(mutex_); }

    TwoWire& wire_;
    StaticSemaphore_t mutexMemory_ = {};
    SemaphoreHandle_t mutex_ = nullptr;
    bool ready_ = false;
};

class Esp32Clock final : public Clock {
public:
    uint32_t nowMs() override;
    uint32_t nowUs() override;
};

}  // namespace plc
