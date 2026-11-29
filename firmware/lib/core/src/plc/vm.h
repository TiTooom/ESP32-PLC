// Stack machine running one scan of a program.
#pragma once

#include <cstdint>

#include <plc/memory.h>
#include <plc/program.h>

namespace plc {

enum class ExecError : uint8_t {
    kNone,
    kDivisionByZero,
    kInvalidReal,
    kLoopLimit,  // a LOOP was to go back once more than it may
    kInternal,  // the program or the engine is inconsistent
};

struct ExecResult {
    ExecError error = ExecError::kNone;
    uint16_t instruction = 0;  // index of the faulting instruction
    bool ok() const { return error == ExecError::kNone; }
};

// Runs the program once, from instruction 0 to an END. The memory must have been
// reset for this program. A fault stops the scan at once. Every access is checked.
ExecResult run(const Program& program, Memory& memory, uint32_t nowMs);

}  // namespace plc
