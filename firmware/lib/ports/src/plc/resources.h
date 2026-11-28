// The hardware a component may use (docs/components.md). Chip code implements it; tests
// use fakes. Every call returns within a bounded time. After creation, the resources are
// used from the service task of their component only.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/board.h>

namespace plc {

inline constexpr size_t kMaxI2cTransfer = 32;   // bytes in one transaction
inline constexpr size_t kMaxSpiTransfer = 64;
inline constexpr size_t kMaxPulseBytes = 192;  // 64 RGB LEDs

// A device of an I2C bus. False on failure, or if the size is 0 or above the limit.
class I2cDevice {
public:
    virtual bool write(const uint8_t* data, size_t size) = 0;
    virtual bool read(uint8_t* data, size_t size) = 0;

protected:
    virtual ~I2cDevice() = default;
};

// A device of a SPI bus (mode 0, most significant bit first), selected for the length of
// the transfer. "out" or "in" may be null.
class SpiDevice {
public:
    virtual bool transfer(const uint8_t* out, uint8_t* in, size_t size) = 0;

protected:
    virtual ~SpiDevice() = default;
};

// A serial port, 8 data bits, no parity, 1 stop bit. Neither call ever waits.
class SerialPort {
public:
    virtual size_t write(const uint8_t* data, size_t size) = 0;  // bytes accepted
    virtual size_t read(uint8_t* data, size_t capacity) = 0;     // bytes received

protected:
    virtual ~SerialPort() = default;
};

class InputPin {
public:
    virtual bool read() = 0;

protected:
    virtual ~InputPin() = default;
};

class OutputPin {
public:
    virtual bool write(bool level) = 0;

protected:
    virtual ~OutputPin() = default;
};

class PwmOutput {
public:
    virtual bool setDuty(uint16_t permille) = 0;  // above 1000 means 1000

protected:
    virtual ~PwmOutput() = default;
};

// A train of pulses with the timing of WS2812 LEDs.
class PulseOutput {
public:
    virtual bool send(const uint8_t* data, size_t size) = 0;

protected:
    virtual ~PulseOutput() = default;
};

class AnalogInput {
public:
    virtual bool read(uint32_t& millivolts) = 0;

protected:
    virtual ~AnalogInput() = default;
};

// Hardware count of the rising edges since the creation; wraps.
class PulseCounter {
public:
    virtual bool read(int32_t& count) = 0;

protected:
    virtual ~PulseCounter() = default;
};

// Rising edges caught by an interrupt, which a slower reader cannot miss.
class EdgeInput {
public:
    virtual uint32_t take() = 0;  // edges since the latest call

protected:
    virtual ~EdgeInput() = default;
};

// Called at start-up only, once for each resource of the board profile. The objects live
// for ever. nullptr if a resource cannot be had: its component must then fail to begin.
class ComponentResources {
public:
    virtual I2cDevice* i2c(uint8_t bus, uint8_t address) = 0;
    virtual SpiDevice* spi(uint8_t bus, uint8_t chipSelect, uint32_t hz) = 0;
    virtual SerialPort* serial(uint8_t port, uint8_t tx, uint8_t rx, uint32_t baud) = 0;
    virtual InputPin* inputPin(uint8_t pin, BoardPull pull) = 0;
    virtual OutputPin* outputPin(uint8_t pin, bool level) = 0;  // level from the start
    virtual PwmOutput* pwm(uint8_t pin, uint32_t hz) = 0;       // starts at duty 0
    virtual PulseOutput* pulses(uint8_t pin) = 0;
    virtual AnalogInput* analog(uint8_t pin) = 0;
    virtual PulseCounter* counter(uint8_t pin) = 0;
    virtual EdgeInput* edges(uint8_t pin, BoardPull pull) = 0;

protected:
    virtual ~ComponentResources() = default;
};

}  // namespace plc
