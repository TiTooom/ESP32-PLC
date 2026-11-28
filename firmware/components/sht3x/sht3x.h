// Sensirion SHT30, SHT31 and SHT35 temperature and humidity sensors, on I2C.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/component.h>
#include <plc/resources.h>

namespace plc {

// CRC-8 of the sensor: polynomial 0x31, initial value 0xFF.
uint8_t sht3xCrc(const uint8_t* data, size_t size);

// Each update reads the measurement started by the previous call and starts the next.
class Sht3x final : public Component {
public:
    explicit Sht3x(I2cDevice* device) : device_(device) {}

    const ComponentDescriptor& descriptor() const override;
    bool begin() override;
    UpdateStatus update(const int32_t* inputs, int32_t* outputs, bool start) override;
    void safeState() override {}  // a sensor drives nothing

private:
    bool startMeasurement();

    I2cDevice* const device_;
};

}  // namespace plc
