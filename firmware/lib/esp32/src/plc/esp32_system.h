// Restart causes and the task watchdog of an ESP32.
#pragma once

#include <cstdint>

#include <plc/port_interfaces.h>
#include <plc/system.h>

namespace plc {

ResetCause resetCause();

// The task watchdog restarts the board when a watched task stops feeding it.
class Esp32Watchdog final : public Watchdog {
public:
    // Time a watched task may stay silent. False on failure.
    bool configure(uint32_t timeoutMs);
    // Watches the calling task from now on. False on failure.
    bool watchCurrentTask();
    // Feeds for the calling task; does nothing if it is not watched.
    void feed() override;
};

}  // namespace plc
