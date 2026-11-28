// Counts the crashes in a row, in a memory that a restart of the processor keeps.
#pragma once

#include <cstdint>

#include <plc/controller.h>
#include <plc/system.h>

namespace plc {

inline constexpr uint8_t kCrashLimit = 3;

// To be placed in a memory that is not cleared at start-up. No initial value on purpose.
struct CrashRecord {
    uint32_t magic;
    uint32_t crashes;
    uint32_t check;  // of the two fields above
    // A restart was asked because the scan had stopped. Apart from the rest: another
    // task writes it.
    uint32_t stall;
};

struct BootVerdict {
    FaultCode fault;  // cause of the restart to report, kNone if it was no failure
    uint8_t crashes;  // in a row, this one included
    bool tooMany;     // the limit is reached: the program should not be used again
};

class CrashGuard {
public:
    // The record must outlive the guard.
    explicit CrashGuard(CrashRecord& record) : record_(record) {}

    // To be called once at each start-up. Reaching the limit restarts the count.
    BootVerdict start(ResetCause cause);
    // The firmware has run long enough: the count restarts.
    void stable();
    // Before a restart because the scan no longer runs.
    void announceStall();

private:
    bool sound() const;
    void write(uint32_t crashes);

    CrashRecord& record_;
};

}  // namespace plc
