// Last resort before a restart of a board whose scan no longer runs.
#pragma once

#include <cstddef>

#include <plc/board.h>
#include <plc/hardware.h>

namespace plc {

// Writes the rest value of every output that is already set up, without any state shared
// with BoardIo, so that it can be called from another task. One transaction per expander,
// and none more on a bus after a failed one. What cannot be used is skipped.
void restOutputs(const BoardProfile& board, DigitalPins& pins, I2cBus* const* buses,
                 size_t busCount);

}  // namespace plc
