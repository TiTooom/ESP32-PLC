// The resources of the components on an ESP32.
#pragma once

#include <SPI.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <cstddef>
#include <cstdint>

#include <plc/board.h>
#include <plc/esp32_hardware.h>
#include <plc/resources.h>

namespace plc {

// Creates the resources at start-up, from one task. Each is allocated once and lives for
// ever. A pin or a unit that cannot be set up gives nullptr.
class Esp32Resources final : public ComponentResources {
public:
    // buses[i] drives the I2C bus i of the board. Everything must live for ever.
    Esp32Resources(const BoardProfile& board, Esp32Pins& pins, Esp32I2cBus* const* buses,
                   size_t busCount)
        : board_(board), pins_(pins), buses_(buses), busCount_(busCount)
    {
    }

    I2cDevice* i2c(uint8_t bus, uint8_t address) override;
    SpiDevice* spi(uint8_t bus, uint8_t chipSelect, uint32_t hz) override;
    SerialPort* serial(uint8_t port, uint8_t tx, uint8_t rx, uint32_t baud) override;
    InputPin* inputPin(uint8_t pin, BoardPull pull) override;
    OutputPin* outputPin(uint8_t pin, bool level) override;
    PwmOutput* pwm(uint8_t pin, uint32_t hz) override;
    PulseOutput* pulses(uint8_t pin) override;
    AnalogInput* analog(uint8_t pin) override;
    PulseCounter* counter(uint8_t pin) override;
    // The interrupt is not served while the flash is written: edges may be missed then.
    EdgeInput* edges(uint8_t pin, BoardPull pull) override;

private:
    // Starts the SPI bus of the board on first use. False if it cannot.
    bool startSpi(uint8_t bus);

    const BoardProfile& board_;
    Esp32Pins& pins_;
    Esp32I2cBus* const* buses_;
    size_t busCount_;
    SPIClass* spi_ = nullptr;
    SemaphoreHandle_t spiMutex_ = nullptr;
    SemaphoreHandle_t adcMutex_ = nullptr;
    bool spiFailed_ = false;
};

}  // namespace plc
