#include <plc/esp32_hardware.h>

#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_log.h>
#include <esp_rom_gpio.h>

namespace plc {

// The ESP-IDF functions are used for the pins: the Arduino ones cannot set the level of
// a pin before it becomes an output.

bool Esp32Pins::configureInput(uint8_t pin, BoardPull pull)
{
    if (!GPIO_IS_VALID_GPIO(pin)) return false;
    esp_rom_gpio_pad_select_gpio(pin);
    gpio_config_t config = {};
    config.pin_bit_mask = 1ULL << pin;
    config.mode = GPIO_MODE_INPUT;
    config.pull_up_en = pull == BoardPull::kUp ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    config.pull_down_en =
        pull == BoardPull::kDown ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE;
    config.intr_type = GPIO_INTR_DISABLE;
    return gpio_config(&config) == ESP_OK;
}

bool Esp32Pins::configureOutput(uint8_t pin, bool level)
{
    if (!GPIO_IS_VALID_OUTPUT_GPIO(pin)) return false;
    const auto gpio = static_cast<gpio_num_t>(pin);
    // The level first, so that the pin never drives anything else.
    if (gpio_set_level(gpio, level) != ESP_OK) return false;
    esp_rom_gpio_pad_select_gpio(pin);
    gpio_config_t config = {};
    config.pin_bit_mask = 1ULL << pin;
    config.mode = GPIO_MODE_OUTPUT;
    config.pull_up_en = GPIO_PULLUP_DISABLE;
    config.pull_down_en = GPIO_PULLDOWN_DISABLE;
    config.intr_type = GPIO_INTR_DISABLE;
    return gpio_config(&config) == ESP_OK;
}

bool Esp32Pins::read(uint8_t pin)
{
    return gpio_get_level(static_cast<gpio_num_t>(pin)) != 0;
}

bool Esp32Pins::write(uint8_t pin, bool level)
{
    return gpio_set_level(static_cast<gpio_num_t>(pin), level) == ESP_OK;
}

bool Esp32I2cBus::begin(const BoardI2cBus& bus)
{
    // A failed transaction must not wait for the console: the driver would print it
    // from the scan cycle. The Arduino core is built without log (see platformio.ini).
    esp_log_level_set("i2c.master", ESP_LOG_NONE);
    esp_log_level_set("i2c.common", ESP_LOG_NONE);
    ready_ = wire_.begin(static_cast<int>(bus.sda), static_cast<int>(bus.scl), bus.hz);
    if (ready_) wire_.setTimeOut(kI2cTimeoutMs);
    return ready_;
}

bool Esp32I2cBus::writeRegister(uint8_t address, uint8_t reg, uint8_t value)
{
    if (!ready_) return false;
    wire_.beginTransmission(address);
    wire_.write(reg);
    wire_.write(value);
    return wire_.endTransmission() == 0;
}

bool Esp32I2cBus::readRegister(uint8_t address, uint8_t reg, uint8_t& value)
{
    if (!ready_) return false;
    wire_.beginTransmission(address);
    wire_.write(reg);
    // No stop between the register number and the read.
    if (wire_.endTransmission(false) != 0) return false;
    if (wire_.requestFrom(address, static_cast<size_t>(1)) != 1) return false;
    value = static_cast<uint8_t>(wire_.read());
    return true;
}

uint32_t Esp32Clock::nowMs()
{
    return millis();
}

uint32_t Esp32Clock::nowUs()
{
    return micros();
}

}  // namespace plc
