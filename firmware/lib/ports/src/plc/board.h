// Description of a board, filled at build time from its profile (docs/board-profile.md).
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/types.h>

namespace plc {

inline constexpr int8_t kNoPin = -1;

enum class BoardPull : uint8_t { kNone, kUp, kDown };

// A digital input or a button.
struct BoardInput {
    const char* name;
    uint8_t gpio;
    bool activeLow;
    BoardPull pull;
    uint16_t filterMs;
};

enum class BoardOutputKind : uint8_t { kGpio, kExpander };

struct BoardOutput {
    const char* name;
    BoardOutputKind kind;
    int8_t gpio;       // kNoPin on an expander
    uint8_t expander;  // index in expanders, 0 for a chip pin
    uint8_t channel;   // on the expander, 0 for a chip pin
    bool activeLow;    // the driver applies it, once, to every value it writes
    bool safe;         // value of %Q at rest, in stop and in fault, before activeLow
};

struct BoardI2cBus {
    uint8_t sda;
    uint8_t scl;
    uint32_t hz;
};

enum class BoardExpanderType : uint8_t { kTca9554 };

struct BoardExpander {
    BoardExpanderType type;
    uint8_t bus;  // index in i2cBuses
    uint8_t address;
};

// A SPI bus for components.
struct BoardSpiBus {
    uint8_t sck;
    uint8_t mosi;
    uint8_t miso;
};

// W5500 on SPI.
struct BoardEthernet {
    uint8_t sck;
    uint8_t mosi;
    uint8_t miso;
    uint8_t cs;
    int8_t interrupt;  // kNoPin when not wired: the chip is then polled
    int8_t reset;      // kNoPin when not wired
    uint8_t phyAddress;
    uint8_t spiHost;  // SPI controller of the chip: 2 or 3
};

// An empty list is a null pointer with a count of 0.
struct BoardProfile {
    const char* id;
    const char* name;
    bool verifiedOnBoard;
    const BoardInput* inputs;  // in the order of %I
    size_t inputCount;
    const BoardOutput* outputs;  // in the order of %Q
    size_t outputCount;
    const BoardI2cBus* i2cBuses;
    size_t i2cBusCount;
    const BoardExpander* expanders;
    size_t expanderCount;
    const BoardEthernet* ethernet;  // null without Ethernet
    bool wifi;
    int8_t statusLedGpio = kNoPin;
    int8_t buzzerGpio = kNoPin;
    bool buzzerActiveLow;  // the buzzer sounds when its pin is low
    const BoardInput* buttons;
    size_t buttonCount;
    const BoardSpiBus* spiBuses;
    size_t spiBusCount;
};

// The SPI controller of the component bus: the one that Ethernet leaves free.
inline uint8_t componentSpiHost(const BoardProfile& board)
{
    return board.ethernet != nullptr && board.ethernet->spiHost == 3 ? 2 : 3;
}

// The outputs at rest, as expected by ControllerConfig::safeOutputs: values of %Q, not
// electrical levels.
inline OutputImage safeOutputImage(const BoardProfile& board)
{
    OutputImage image{};
    for (size_t i = 0; i < board.outputCount && i < kMaxBits; ++i) {
        image.bits[i] = board.outputs[i].safe ? 1 : 0;
    }
    return image;
}

}  // namespace plc
