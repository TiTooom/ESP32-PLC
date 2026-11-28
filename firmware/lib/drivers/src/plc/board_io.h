// All the inputs and outputs of a board, as the scan controller sees them.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/board.h>
#include <plc/digital_inputs.h>
#include <plc/hardware.h>
#include <plc/ports.h>
#include <plc/tca9554.h>

namespace plc {

inline constexpr size_t kMaxExpanders = 8;  // on a board

struct BoardIoStats {  // totals over the expanders
    uint32_t expanderFailures;
    uint32_t expanderRestarts;
};

class BoardIo final : public IoDriver {
public:
    // buses[i] drives the bus i of the board, and must be ready before begin. Everything
    // given here must outlive this object.
    BoardIo(const BoardProfile& board, DigitalPins& pins, I2cBus* const* buses,
            size_t busCount, Clock& clock);

    // Puts every output and the buzzer at rest, then prepares the inputs. To be called
    // first at start-up. False if anything failed: what failed then also fails reads or
    // writes. An unusable description drives nothing.
    bool begin();

    bool readInputs(InputImage& image) override;
    // Tries every output pin. After a failed transaction, the other expanders of that bus
    // wait for the next call. At most one expander per call does its long work.
    bool writeOutputs(const OutputImage& image) override;

    BoardIoStats stats() const;

private:
    bool usable() const;
    // The expander whose long work is done in this call, or kMaxExpanders.
    size_t takeTurn(uint32_t nowMs);

    const BoardProfile& board_;
    DigitalPins& pins_;
    I2cBus* const* buses_;
    size_t busCount_;
    Clock& clock_;

    DigitalInputs inputs_;
    Tca9554 expanders_[kMaxExpanders];
    bool driven_[kMaxExpanders] = {};  // expanders that have outputs
    size_t nextTurn_ = 0;              // first expander looked at for a turn
    bool begun_ = false;
    bool pinsReady_ = false;  // every output pin is set up
};

}  // namespace plc
