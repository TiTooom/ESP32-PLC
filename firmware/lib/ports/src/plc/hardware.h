// What the board drivers need from the chip. Chip code implements it; tests use fakes.
// The scan cycle calls it: every call must return within a bounded time.
#pragma once

#include <cstdint>

#include <plc/board.h>

namespace plc {

class DigitalPins {
public:
    // False when the pin cannot be set up.
    virtual bool configureInput(uint8_t pin, BoardPull pull) = 0;
    // The pin drives "level" from the moment it becomes an output.
    virtual bool configureOutput(uint8_t pin, bool level) = 0;
    // Level of a pin configured as an input.
    virtual bool read(uint8_t pin) = 0;
    // Drives a pin configured as an output. False on failure.
    virtual bool write(uint8_t pin, bool level) = 0;

protected:
    virtual ~DigitalPins() = default;
};

// 8-bit registers of the devices of one I2C bus. One call is one transaction, ended by
// the time limit of the bus. False on failure.
class I2cBus {
public:
    virtual bool writeRegister(uint8_t address, uint8_t reg, uint8_t value) = 0;
    // "value" is changed only on success.
    virtual bool readRegister(uint8_t address, uint8_t reg, uint8_t& value) = 0;

protected:
    virtual ~I2cBus() = default;
};

}  // namespace plc
