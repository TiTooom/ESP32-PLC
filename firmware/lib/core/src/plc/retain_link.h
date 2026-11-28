// Retained variables as the controller sees them. Which ones are retained is declared by
// the program: the first memory bits and the first data cells.
#pragma once

#include <plc/memory.h>
#include <plc/program.h>

namespace plc {

// Called by the scan task: no call may block or write to flash.
class RetainLink {
public:
    // After a load and at each start of a run: puts the kept values of this program into
    // its memory.
    virtual void restore(const Program& program, Memory& memory) = 0;
    // After each complete run of the program.
    virtual void capture(const Program& program, const Memory& memory) = 0;

protected:
    ~RetainLink() = default;
};

}  // namespace plc
