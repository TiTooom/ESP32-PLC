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

void quietI2cLogs()
{
    // A failed transaction must not wait for the console: the driver would print it
    // from the scan cycle. The Arduino core is built without log (see platformio.ini).
    esp_log_level_set("i2c.master", ESP_LOG_NONE);
    esp_log_level_set("i2c.common", ESP_LOG_NONE);
}

bool Esp32I2cBus::begin(const BoardI2cBus& bus)
{
    quietI2cLogs();
    if (mutex_ == nullptr) mutex_ = xSemaphoreCreateMutexStatic(&mutexMemory_);
    ready_ = wire_.begin(static_cast<int>(bus.sda), static_cast<int>(bus.scl), bus.hz);
    if (ready_) wire_.setTimeOut(kI2cTimeoutMs);
    return ready_;
}

bool Esp32I2cBus::lock()
{
    return ready_ && xSemaphoreTake(mutex_, pdMS_TO_TICKS(kI2cTimeoutMs)) == pdTRUE;
}

bool Esp32I2cBus::writeRegister(uint8_t address, uint8_t reg, uint8_t value)
{
    if (!lock()) return false;
    wire_.beginTransmission(address);
    wire_.write(reg);
    wire_.write(value);
    const bool done = wire_.endTransmission() == 0;
    unlock();
    return done;
}

bool Esp32I2cBus::readRegister(uint8_t address, uint8_t reg, uint8_t& value)
{
    if (!lock()) return false;
    wire_.beginTransmission(address);
    wire_.write(reg);
    // No stop between the register number and the read.
    const bool done = wire_.endTransmission(false) == 0 &&
                      wire_.requestFrom(address, static_cast<size_t>(1)) == 1;
    if (done) value = static_cast<uint8_t>(wire_.read());
    unlock();
    return done;
}

bool Esp32I2cBus::write(uint8_t address, const uint8_t* data, size_t size)
{
    if (data == nullptr || size == 0 || size > kMaxI2cTransfer || !lock()) return false;
    wire_.beginTransmission(address);
    const bool queued = wire_.write(data, size) == size;
    // Ended in any case: the Arduino core holds the bus until then.
    const bool done = wire_.endTransmission() == 0 && queued;
    unlock();
    return done;
}

bool Esp32I2cBus::read(uint8_t address, uint8_t* data, size_t size)
{
    if (data == nullptr || size == 0 || size > kMaxI2cTransfer || !lock()) return false;
    const bool done = wire_.requestFrom(address, size) == size;
    if (done) {
        for (size_t i = 0; i < size; ++i) data[i] = static_cast<uint8_t>(wire_.read());
    }
    unlock();
    return done;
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
