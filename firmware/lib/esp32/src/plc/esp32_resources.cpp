#include <plc/esp32_resources.h>

#include <Arduino.h>
#include <HardwareSerial.h>
#include <driver/gpio.h>
#include <driver/pulse_cnt.h>
#include <esp32-hal-periman.h>

#include <atomic>
#include <cstring>
#include <new>

namespace plc {
namespace {

constexpr uint32_t kSpiWaitMs = 10;
constexpr uint32_t kAdcWaitMs = 10;
constexpr uint8_t kPwmBits = 10;
constexpr uint32_t kPwmMax = (1u << kPwmBits) - 1;
constexpr int kCounterHigh = 30000;  // the driver adds up the overflows
constexpr uint32_t kGlitchNs = 1000;

// WS2812: ticks of 0.1 us.
constexpr uint32_t kPulseHz = 10000000;
constexpr uint16_t kShortTicks = 4;
constexpr uint16_t kLongTicks = 8;
constexpr uint32_t kPulseTimeoutMs = 10;  // the longest train lasts about 2 ms

class I2cOnBus final : public I2cDevice {
public:
    I2cOnBus(Esp32I2cBus& bus, uint8_t address) : bus_(bus), address_(address) {}
    bool write(const uint8_t* data, size_t size) override
    {
        return bus_.write(address_, data, size);
    }
    bool read(uint8_t* data, size_t size) override { return bus_.read(address_, data, size); }

private:
    Esp32I2cBus& bus_;
    const uint8_t address_;
};

class SpiOnBus final : public SpiDevice {
public:
    SpiOnBus(SPIClass& bus, SemaphoreHandle_t mutex, OutputPin& select, uint32_t hz)
        : bus_(bus), mutex_(mutex), select_(select), hz_(hz)
    {
    }
    bool transfer(const uint8_t* out, uint8_t* in, size_t size) override
    {
        if (size == 0 || size > kMaxSpiTransfer ||
            xSemaphoreTake(mutex_, pdMS_TO_TICKS(kSpiWaitMs)) != pdTRUE) {
            return false;
        }
        // The Arduino core moves whole words: it needs aligned buffers, and may read
        // past the size.
        alignas(4) uint8_t sent[kMaxSpiTransfer] = {};
        alignas(4) uint8_t received[kMaxSpiTransfer] = {};
        if (out != nullptr) std::memcpy(sent, out, size);
        bus_.beginTransaction(SPISettings(hz_, MSBFIRST, SPI_MODE0));
        const bool selected = select_.write(false);
        if (selected) {
            bus_.transferBytes(out != nullptr ? sent : nullptr,
                               in != nullptr ? received : nullptr, size);
        }
        select_.write(true);
        if (selected && in != nullptr) std::memcpy(in, received, size);
        bus_.endTransaction();
        xSemaphoreGive(mutex_);
        return selected;
    }

private:
    SPIClass& bus_;
    const SemaphoreHandle_t mutex_;
    OutputPin& select_;
    const uint32_t hz_;
};

class Uart final : public SerialPort {
public:
    explicit Uart(HardwareSerial& port) : port_(port) {}
    size_t write(const uint8_t* data, size_t size) override
    {
        const int room = port_.availableForWrite();
        if (data == nullptr || room <= 0) return 0;
        return port_.write(data, min(size, static_cast<size_t>(room)));
    }
    size_t read(uint8_t* data, size_t capacity) override
    {
        const int waiting = port_.available();
        if (data == nullptr || waiting <= 0) return 0;
        return port_.read(data, min(capacity, static_cast<size_t>(waiting)));
    }

private:
    HardwareSerial& port_;
};

class PinIn final : public InputPin {
public:
    PinIn(Esp32Pins& pins, uint8_t pin) : pins_(pins), pin_(pin) {}
    bool read() override { return pins_.read(pin_); }

private:
    Esp32Pins& pins_;
    const uint8_t pin_;
};

class PinOut final : public OutputPin {
public:
    PinOut(Esp32Pins& pins, uint8_t pin) : pins_(pins), pin_(pin) {}
    bool write(bool level) override { return pins_.write(pin_, level); }

private:
    Esp32Pins& pins_;
    const uint8_t pin_;
};

class Ledc final : public PwmOutput {
public:
    explicit Ledc(uint8_t pin) : pin_(pin) {}
    bool setDuty(uint16_t permille) override
    {
        const uint32_t part = min<uint32_t>(permille, 1000);
        return ledcWrite(pin_, part * kPwmMax / 1000);
    }

private:
    const uint8_t pin_;
};

class Rmt final : public PulseOutput {
public:
    explicit Rmt(uint8_t pin) : pin_(pin) {}
    bool send(const uint8_t* data, size_t size) override
    {
        if (data == nullptr || size == 0 || size > kMaxPulseBytes) return false;
        // A train still being sent reads the symbols.
        if (!rmtTransmitCompleted(pin_)) return false;
        size_t count = 0;
        for (size_t i = 0; i < size; ++i) {
            for (int bit = 7; bit >= 0; --bit) {
                const bool one = ((data[i] >> bit) & 1) != 0;
                rmt_data_t& symbol = symbols_[count++];
                symbol.level0 = 1;
                symbol.duration0 = one ? kLongTicks : kShortTicks;
                symbol.level1 = 0;
                symbol.duration1 = one ? kShortTicks : kLongTicks;
            }
        }
        return rmtWrite(pin_, symbols_, count, kPulseTimeoutMs);
    }

private:
    const uint8_t pin_;
    rmt_data_t symbols_[kMaxPulseBytes * 8] = {};
};

// One converter serves every analog pin, and two reads at once give a false zero: they
// take turns.
class Adc final : public AnalogInput {
public:
    Adc(uint8_t pin, SemaphoreHandle_t mutex) : pin_(pin), mutex_(mutex) {}
    bool read(uint32_t& millivolts) override
    {
        if (xSemaphoreTake(mutex_, pdMS_TO_TICKS(kAdcWaitMs)) != pdTRUE) return false;
        millivolts = analogReadMilliVolts(pin_);
        xSemaphoreGive(mutex_);
        return true;
    }

private:
    const uint8_t pin_;
    const SemaphoreHandle_t mutex_;
};

class Pcnt final : public PulseCounter {
public:
    explicit Pcnt(pcnt_unit_handle_t unit) : unit_(unit) {}
    bool read(int32_t& count) override
    {
        int value = 0;
        if (pcnt_unit_get_count(unit_, &value) != ESP_OK) return false;
        count = value;
        return true;
    }

private:
    const pcnt_unit_handle_t unit_;
};

class Interrupt final : public EdgeInput {
public:
    uint32_t take() override { return edges_.exchange(0, std::memory_order_relaxed); }

    static void IRAM_ATTR onEdge(void* self)
    {
        static_cast<Interrupt*>(self)->edges_.fetch_add(1, std::memory_order_relaxed);
    }

private:
    std::atomic<uint32_t> edges_{0};
};

// A unit that counts the rising edges of the pin, or nullptr. Units that fail half way
// stay taken: this happens at start-up only.
pcnt_unit_handle_t countRisingEdges(uint8_t pin)
{
    pcnt_unit_config_t setting = {};
    setting.low_limit = -1;
    setting.high_limit = kCounterHigh;
    setting.flags.accum_count = 1;
    pcnt_unit_handle_t unit = nullptr;
    if (pcnt_new_unit(&setting, &unit) != ESP_OK) return nullptr;

    pcnt_chan_config_t input = {};
    input.edge_gpio_num = pin;
    input.level_gpio_num = -1;
    pcnt_channel_handle_t channel = nullptr;
    pcnt_glitch_filter_config_t filter = {};
    filter.max_glitch_ns = kGlitchNs;
    const bool ready =
        pcnt_new_channel(unit, &input, &channel) == ESP_OK &&
        pcnt_channel_set_edge_action(channel, PCNT_CHANNEL_EDGE_ACTION_INCREASE,
                                     PCNT_CHANNEL_EDGE_ACTION_HOLD) == ESP_OK &&
        pcnt_unit_set_glitch_filter(unit, &filter) == ESP_OK &&
        // The overflows are added up only at a watched limit.
        pcnt_unit_add_watch_point(unit, kCounterHigh) == ESP_OK &&
        pcnt_unit_enable(unit) == ESP_OK && pcnt_unit_clear_count(unit) == ESP_OK &&
        pcnt_unit_start(unit) == ESP_OK;
    return ready ? unit : nullptr;
}

}  // namespace

I2cDevice* Esp32Resources::i2c(uint8_t bus, uint8_t address)
{
    if (bus >= busCount_ || bus >= board_.i2cBusCount) return nullptr;
    return new (std::nothrow) I2cOnBus(*buses_[bus], address);
}

bool Esp32Resources::startSpi(uint8_t bus)
{
    // One bus for components: the other SPI controller of the chip serves Ethernet.
    if (bus != 0 || board_.spiBusCount == 0) return false;
    if (spi_ != nullptr) return true;
    if (spiFailed_) return false;
    spiFailed_ = true;  // until it has started
    spiMutex_ = xSemaphoreCreateMutex();
    // FSPI and HSPI are the controllers 2 and 3 of the ESP32-S3.
    SPIClass* created =
        new (std::nothrow) SPIClass(componentSpiHost(board_) == 2 ? FSPI : HSPI);
    const BoardSpiBus& pins = board_.spiBuses[0];
    if (spiMutex_ == nullptr || created == nullptr ||
        !created->begin(pins.sck, pins.miso, pins.mosi, -1)) {
        return false;
    }
    spi_ = created;
    spiFailed_ = false;
    return true;
}

SpiDevice* Esp32Resources::spi(uint8_t bus, uint8_t chipSelect, uint32_t hz)
{
    if (!startSpi(bus)) return nullptr;
    OutputPin* select = outputPin(chipSelect, true);
    if (select == nullptr) return nullptr;
    return new (std::nothrow) SpiOnBus(*spi_, spiMutex_, *select, hz);
}

SerialPort* Esp32Resources::serial(uint8_t port, uint8_t tx, uint8_t rx, uint32_t baud)
{
    // Port 0 is the console.
    if (port == 0 || port >= SOC_UART_HP_NUM) return nullptr;
    HardwareSerial* created = new (std::nothrow) HardwareSerial(port);
    if (created == nullptr) return nullptr;
    created->begin(baud, SERIAL_8N1, rx, tx);
    if (!*created) return nullptr;
    return new (std::nothrow) Uart(*created);
}

InputPin* Esp32Resources::inputPin(uint8_t pin, BoardPull pull)
{
    if (!pins_.configureInput(pin, pull)) return nullptr;
    return new (std::nothrow) PinIn(pins_, pin);
}

OutputPin* Esp32Resources::outputPin(uint8_t pin, bool level)
{
    if (!pins_.configureOutput(pin, level)) return nullptr;
    return new (std::nothrow) PinOut(pins_, pin);
}

PwmOutput* Esp32Resources::pwm(uint8_t pin, uint32_t hz)
{
    if (!ledcAttach(pin, hz, kPwmBits) || !ledcWrite(pin, 0)) return nullptr;
    return new (std::nothrow) Ledc(pin);
}

PulseOutput* Esp32Resources::pulses(uint8_t pin)
{
    if (!rmtInit(pin, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, kPulseHz)) return nullptr;
    return new (std::nothrow) Rmt(pin);
}

AnalogInput* Esp32Resources::analog(uint8_t pin)
{
    if (adcMutex_ == nullptr) adcMutex_ = xSemaphoreCreateMutex();
    if (adcMutex_ == nullptr) return nullptr;
    // The first read sets the converter up; the pin is then given to it.
    analogReadMilliVolts(pin);
    if (perimanGetPinBusType(pin) != ESP32_BUS_TYPE_ADC_ONESHOT) return nullptr;
    return new (std::nothrow) Adc(pin, adcMutex_);
}

PulseCounter* Esp32Resources::counter(uint8_t pin)
{
    if (!pins_.configureInput(pin, BoardPull::kNone)) return nullptr;
    pcnt_unit_handle_t unit = countRisingEdges(pin);
    if (unit == nullptr) return nullptr;
    return new (std::nothrow) Pcnt(unit);
}

EdgeInput* Esp32Resources::edges(uint8_t pin, BoardPull pull)
{
    if (!pins_.configureInput(pin, pull)) return nullptr;
    // The ESP-IDF functions: they tell when the interrupt cannot be installed.
    const esp_err_t service = gpio_install_isr_service(0);
    if (service != ESP_OK && service != ESP_ERR_INVALID_STATE) return nullptr;
    Interrupt* created = new (std::nothrow) Interrupt;
    if (created == nullptr) return nullptr;
    const auto gpio = static_cast<gpio_num_t>(pin);
    if (gpio_set_intr_type(gpio, GPIO_INTR_POSEDGE) != ESP_OK ||
        gpio_isr_handler_add(gpio, &Interrupt::onEdge, created) != ESP_OK ||
        gpio_intr_enable(gpio) != ESP_OK) {
        delete created;
        return nullptr;
    }
    return created;
}

}  // namespace plc
