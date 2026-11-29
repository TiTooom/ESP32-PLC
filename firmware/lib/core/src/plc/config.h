// Engine limits (see docs/program-format.md).
#pragma once

#include <cstddef>
#include <cstdint>

namespace plc {

inline constexpr size_t kMaxProgramSize = 32768;
inline constexpr size_t kMaxInstructions = 4000;
inline constexpr size_t kMaxBits = 256;  // per area: I, Q, M
inline constexpr size_t kMaxWords = 64;  // per area: IW, QW
inline constexpr size_t kMaxDataCells = 512;
inline constexpr size_t kMaxStrings = 32;
inline constexpr size_t kMaxStringCapacity = 80;
inline constexpr size_t kMaxBlocks = 64;  // instances in a program
inline constexpr size_t kMaxPins = 16;
inline constexpr size_t kBlockStateSize = 32;
inline constexpr size_t kMaxSymbols = 256;
inline constexpr size_t kMaxNameLength = 47;
inline constexpr size_t kMaxStackDepth = 32;
inline constexpr size_t kMaxLoops = 64;  // LOOP instructions in a program
inline constexpr size_t kMaxBlockTypes = 32;  // types in a registry
inline constexpr size_t kMaxComponents = 16;  // on a board
inline constexpr size_t kMaxTextPins = 2;     // STRING pins of a component, per direction
inline constexpr size_t kMaxNetworkServices = 8;  // besides the web
inline constexpr uint32_t kBeginRetryMs = 1000;  // pause after a failed component
inline constexpr uint32_t kDefaultMaxCallMs = 100;  // for a component that declares none
// A component whose calls may last longer than this is slow: it gets its own task.
inline constexpr uint32_t kSlowCallMs = 20;
// Margin before the cycle declares the service of a component silent.
inline constexpr uint32_t kServiceSilenceMs = 1000;

// Worst-case processor cycles of the instructions. Provisional: estimates, not measured.
inline constexpr uint32_t kCyclesSimple = 140;  // NOP, END, PUSH, stack moves, jumps
inline constexpr uint32_t kCyclesBasic = 210;   // memory access, logic, integers, pins
inline constexpr uint32_t kCyclesReal = 340;
inline constexpr uint32_t kCyclesRealDivision = 420;
inline constexpr uint32_t kCyclesStringCopy = 200;
inline constexpr uint32_t kCyclesPerCopiedByte = 12;  // destination capacity
inline constexpr uint32_t kCyclesStringCompare = 200;
inline constexpr uint32_t kCyclesPerComparedByte = 14;  // smallest capacity
inline constexpr uint16_t kCyclesDefaultCall = 400;     // block that declares no cost
inline constexpr uint16_t kCyclesStandardBlock = 330;
// Copy of the retained values after a run, with its check.
inline constexpr uint32_t kCyclesRetainBase = 500;
inline constexpr uint32_t kCyclesPerRetainedByte = 24;

}  // namespace plc
