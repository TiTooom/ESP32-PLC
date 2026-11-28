// Why the processor started, and what the tasks of the chip run.
#pragma once

#include <cstdint>

namespace plc {

enum class ResetCause : uint8_t {
    kPowerOn,   // power applied or lost: the retained memory is not to be trusted
    kSoftware,  // asked by the firmware, or by the reset button
    kCrash,
    kWatchdog,
};

// Lets other tasks run for about a millisecond, for a task that waits.
class Pause {
public:
    virtual void pause() = 0;

protected:
    virtual ~Pause() = default;
};

// The loop of the scan task.
class ScanLoop {
public:
    // One scan and what must follow it. True if it was held up for longer than a cycle
    // by work that is not part of one: the period starts again from now.
    virtual bool cycle() = 0;
    // A sign of life: changes at each cycle, and once more after a flash write. Any task.
    virtual uint32_t beats() const = 0;
    // A cycle is held up by a flash write, which may last long. Any task.
    virtual bool writingFlash() const = 0;
    // The cycle no longer runs: called once, from another task, before a restart.
    virtual void stalled() = 0;

protected:
    virtual ~ScanLoop() = default;
};

}  // namespace plc
