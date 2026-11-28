// The way back in for a user who cannot log in: a button held on the board.
#pragma once

#include <cstdint>

#include <plc/account.h>
#include <plc/controller.h>
#include <plc/storage.h>
#include <plc/system.h>

namespace plc {

inline constexpr uint32_t kResetHoldMs = 10000;
// Longest time between two looks at the button for it to count as held in between.
inline constexpr uint32_t kButtonGapMs = 1000;
// To stop the program and write, on top of four periods of the scan.
inline constexpr uint32_t kResetTimeoutMs = 2000;
inline constexpr uint32_t kResetRetryMs = 100;

// Tells when a button has been held long enough. A button must first be seen released:
// one that is stuck, or pressed at start-up, does nothing.
class HoldDetector {
public:
    // To be called several times per second. True once per hold of kResetHoldMs. nowMs is
    // a free running counter of milliseconds.
    bool update(bool pressed, uint32_t nowMs);

private:
    bool armed_ = false;  // seen released since the start or the latest report
    bool holding_ = false;
    uint32_t sinceMs_ = 0;
    uint32_t seenMs_ = 0;
};

// Factory network settings and no password. The program is kept. The network goes first:
// the password stays if it cannot be reset. False if a write failed. Writes to flash:
// never during a run.
bool factoryReset(Storage& storage, Account& account);

// The reset of a station: stops the program, then does factoryReset, trying again for
// some time. The program does not start again by itself. The storage and the
// account are those of the calling task, not the scan task.
bool resetFromRun(Controller& controller, Storage& storage, Account& account, Clock& clock,
                  Pause& pause, uint32_t periodMs = 10);

}  // namespace plc
