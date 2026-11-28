// Digital inputs on chip pins, with inversion and filter.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/board.h>
#include <plc/config.h>
#include <plc/hardware.h>

namespace plc {

class DigitalInputs {
public:
    // "inputs" and "pins" must outlive this object. False if the list is unusable or a
    // pin cannot be set up: every read then fails.
    bool begin(const BoardInput* inputs, size_t count, DigitalPins& pins);

    // Writes bits[0 .. count - 1] with 0 or 1. A filtered input changes once its new
    // level has been seen for filterMs; the first read takes the levels as they are.
    // nowMs is a free running counter of milliseconds.
    bool read(uint8_t* bits, uint32_t nowMs);

private:
    struct Point {
        uint32_t sinceMs;  // first sight of the level that is not accepted yet
        bool accepted;
        bool pending;
    };

    const BoardInput* inputs_ = nullptr;
    DigitalPins* pins_ = nullptr;
    size_t count_ = 0;
    bool ready_ = false;
    bool primed_ = false;  // a first read has been made
    Point points_[kMaxBits] = {};
};

}  // namespace plc
