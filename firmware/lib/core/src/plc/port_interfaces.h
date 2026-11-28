// What the controller needs from the board. Board code includes <plc/ports.h>.
// Declared in the core so that the core depends on no other library.
#pragma once

#include <cstdint>

#include <plc/types.h>

namespace plc {

// Free running counters, which wrap.
class Clock {
public:
    virtual uint32_t nowMs() = 0;
    virtual uint32_t nowUs() = 0;

protected:
    virtual ~Clock() = default;
};

// Called by the scan: each call must return within a bounded time. False on failure.
class IoDriver {
public:
    // The image is zeroed before the call and used only if the call succeeds.
    virtual bool readInputs(InputImage& image) = 0;
    virtual bool writeOutputs(const OutputImage& image) = 0;

protected:
    virtual ~IoDriver() = default;
};

// Watchdog of the scan, fed once per cycle.
class Watchdog {
public:
    virtual void feed() = 0;

protected:
    virtual ~Watchdog() = default;
};

}  // namespace plc
