// The way back in for a user who cannot log in: a button held on the board.
#pragma once

#include <cstdint>

#include <plc/account.h>
#include <plc/storage.h>

namespace plc {

inline constexpr uint32_t kResetHoldMs = 10000;
// Longest time between two looks at the button for it to count as held in between.
inline constexpr uint32_t kButtonGapMs = 1000;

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

}  // namespace plc
