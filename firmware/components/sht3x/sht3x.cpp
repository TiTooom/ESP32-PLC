#include <sht3x.h>

#include <cstring>

namespace plc {
namespace {

const PinInfo kPins[] = {
    {"TEMPERATURE", ValueType::kReal, PinDirection::kOutput},  // degrees Celsius
    {"HUMIDITY", ValueType::kReal, PinDirection::kOutput},     // % of relative humidity
};

// The period leaves more than the 15 ms that a measurement takes.
const ComponentDescriptor kDescriptor = {
    "sht3x", 1, kPins, 2, 500, 20, 0, false, false, true,
};

// Single shot, high repeatability, no clock stretching.
constexpr uint8_t kMeasure[2] = {0x24, 0x00};
constexpr size_t kAnswerSize = 6;  // temperature, CRC, humidity, CRC

int32_t realCell(float value)
{
    int32_t cell = 0;
    std::memcpy(&cell, &value, sizeof(cell));
    return cell;
}

float fraction(const uint8_t* word)
{
    return static_cast<float>((word[0] << 8) | word[1]) / 65535.0f;
}

}  // namespace

uint8_t sht3xCrc(const uint8_t* data, size_t size)
{
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = static_cast<uint8_t>((crc & 0x80) != 0 ? (crc << 1) ^ 0x31 : crc << 1);
        }
    }
    return crc;
}

const ComponentDescriptor& Sht3x::descriptor() const
{
    return kDescriptor;
}

bool Sht3x::begin()
{
    return startMeasurement();
}

UpdateStatus Sht3x::update(const int32_t*, int32_t* outputs, bool)
{
    uint8_t answer[kAnswerSize] = {};
    if (device_ == nullptr || !device_->read(answer, sizeof(answer)) ||
        sht3xCrc(answer, 2) != answer[2] || sht3xCrc(answer + 3, 2) != answer[5] ||
        !startMeasurement()) {
        return UpdateStatus::kError;
    }
    outputs[0] = realCell(-45.0f + 175.0f * fraction(answer));
    outputs[1] = realCell(100.0f * fraction(answer + 3));
    return UpdateStatus::kOk;
}

bool Sht3x::startMeasurement()
{
    return device_ != nullptr && device_->write(kMeasure, sizeof(kMeasure));
}

}  // namespace plc
