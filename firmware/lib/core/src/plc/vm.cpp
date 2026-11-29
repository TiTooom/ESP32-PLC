#include <plc/vm.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include <plc/opcode_info.h>

namespace plc {

namespace {

static_assert(sizeof(float) == sizeof(int32_t), "REAL values use one stack cell");

struct Stack {
    int32_t cells[kMaxStackDepth];
    size_t depth = 0;

    // The caller has checked the stack effect of the instruction.
    void push(int32_t value) { cells[depth++] = value; }
    int32_t pop() { return cells[--depth]; }
};

constexpr int32_t wrap(uint32_t value) { return static_cast<int32_t>(value); }
constexpr uint32_t bitsOf(int32_t value) { return static_cast<uint32_t>(value); }

int16_t clampToInt(int32_t value)
{
    return static_cast<int16_t>(std::clamp<int32_t>(value, INT16_MIN, INT16_MAX));
}

// Value crossing a pin: BOOL is 0 or 1, INT is clamped, other types keep 32 bits.
int32_t pinValue(ValueType type, int32_t value)
{
    if (type == ValueType::kBool) return value != 0 ? 1 : 0;
    if (type == ValueType::kInt) return clampToInt(value);
    return value;
}

// The builtin stays inline even where memcpy is not treated as a builtin.
float toReal(int32_t cell)
{
    float value;
    __builtin_memcpy(&value, &cell, sizeof(value));
    return value;
}

int32_t fromReal(float value)
{
    int32_t cell;
    __builtin_memcpy(&cell, &value, sizeof(cell));
    return cell;
}

// Tests the exponent bits: independent of floating point compiler options.
bool isFiniteCell(int32_t cell)
{
    constexpr uint32_t kExponent = 0x7F800000u;
    return (bitsOf(cell) & kExponent) != kExponent;
}

ExecError load(const Program& program, const Memory& memory, const Instruction& ins,
               Stack& stack)
{
    const Area area = static_cast<Area>(ins.a);
    if (ins.b >= program.areaSize(area)) return ExecError::kInternal;
    switch (area) {
        case Area::kI: stack.push(memory.input.bits[ins.b] != 0 ? 1 : 0); break;
        case Area::kQ: stack.push(memory.output.bits[ins.b] != 0 ? 1 : 0); break;
        case Area::kM: stack.push(memory.memoryBits[ins.b] != 0 ? 1 : 0); break;
        case Area::kIW: stack.push(memory.input.words[ins.b]); break;
        case Area::kQW: stack.push(memory.output.words[ins.b]); break;
        case Area::kD: stack.push(memory.data[ins.b]); break;
        default: return ExecError::kInternal;  // strings are not cells
    }
    return ExecError::kNone;
}

ExecError store(const Program& program, Memory& memory, const Instruction& ins, Stack& stack)
{
    const Area area = static_cast<Area>(ins.a);
    if (ins.b >= program.areaSize(area)) return ExecError::kInternal;
    const int32_t value = stack.pop();
    switch (area) {
        case Area::kQ: memory.output.bits[ins.b] = value != 0 ? 1 : 0; break;
        case Area::kM: memory.memoryBits[ins.b] = value != 0 ? 1 : 0; break;
        case Area::kQW: memory.output.words[ins.b] = clampToInt(value); break;
        case Area::kD: memory.data[ins.b] = value; break;
        default: return ExecError::kInternal;  // read-only or not a cell area
    }
    return ExecError::kNone;
}

// Logic, integer arithmetic and integer comparisons on two operands.
ExecError integerBinary(Opcode opcode, Stack& stack)
{
    const int32_t y = stack.pop();
    const int32_t x = stack.pop();
    int32_t result = 0;
    switch (opcode) {
        case Opcode::kAnd: result = (x != 0 && y != 0) ? 1 : 0; break;
        case Opcode::kOr: result = (x != 0 || y != 0) ? 1 : 0; break;
        case Opcode::kXor: result = ((x != 0) != (y != 0)) ? 1 : 0; break;
        case Opcode::kAdd: result = wrap(bitsOf(x) + bitsOf(y)); break;
        case Opcode::kSub: result = wrap(bitsOf(x) - bitsOf(y)); break;
        case Opcode::kMul: result = wrap(bitsOf(x) * bitsOf(y)); break;
        case Opcode::kDiv:
            if (y == 0) return ExecError::kDivisionByZero;
            // x / -1 is computed as a negation: INT32_MIN / -1 overflows.
            result = y == -1 ? wrap(0u - bitsOf(x)) : x / y;
            break;
        case Opcode::kMod:
            if (y == 0) return ExecError::kDivisionByZero;
            result = y == -1 ? 0 : x % y;
            break;
        case Opcode::kMin: result = std::min(x, y); break;
        case Opcode::kMax: result = std::max(x, y); break;
        case Opcode::kEq: result = x == y ? 1 : 0; break;
        case Opcode::kNe: result = x != y ? 1 : 0; break;
        case Opcode::kLt: result = x < y ? 1 : 0; break;
        case Opcode::kLe: result = x <= y ? 1 : 0; break;
        case Opcode::kGt: result = x > y ? 1 : 0; break;
        case Opcode::kGe: result = x >= y ? 1 : 0; break;
        default: return ExecError::kInternal;
    }
    stack.push(result);
    return ExecError::kNone;
}

ExecError realArithmetic(Opcode opcode, Stack& stack)
{
    const int32_t yCell = stack.pop();
    const int32_t xCell = stack.pop();
    const float y = toReal(yCell);
    const float x = toReal(xCell);
    float result = 0.0f;
    switch (opcode) {
        case Opcode::kFAdd: result = x + y; break;
        case Opcode::kFSub: result = x - y; break;
        case Opcode::kFMul: result = x * y; break;
        case Opcode::kFDiv:
            if (y == 0.0f) return ExecError::kDivisionByZero;
            result = x / y;
            break;
        case Opcode::kFMin:
        case Opcode::kFMax:
            if (!isFiniteCell(xCell) || !isFiniteCell(yCell)) return ExecError::kInvalidReal;
            result = opcode == Opcode::kFMin ? std::min(x, y) : std::max(x, y);
            break;
        default: return ExecError::kInternal;
    }
    const int32_t cell = fromReal(result);
    if (!isFiniteCell(cell)) return ExecError::kInvalidReal;
    stack.push(cell);
    return ExecError::kNone;
}

ExecError realComparison(Opcode opcode, Stack& stack)
{
    const float y = toReal(stack.pop());
    const float x = toReal(stack.pop());
    bool result = false;
    switch (opcode) {
        case Opcode::kFEq: result = x == y; break;
        case Opcode::kFNe: result = x != y; break;
        case Opcode::kFLt: result = x < y; break;
        case Opcode::kFLe: result = x <= y; break;
        case Opcode::kFGt: result = x > y; break;
        case Opcode::kFGe: result = x >= y; break;
        default: return ExecError::kInternal;
    }
    stack.push(result ? 1 : 0);
    return ExecError::kNone;
}

// Nearest integer, halves away from zero.
ExecError realToInteger(int32_t cell, int32_t& result)
{
    if (!isFiniteCell(cell)) return ExecError::kInvalidReal;
    const float value = toReal(cell);
    float rounded = std::trunc(value);
    const float fraction = value - rounded;  // exact
    if (fraction >= 0.5f) {
        rounded += 1.0f;
    } else if (fraction <= -0.5f) {
        rounded -= 1.0f;
    }
    // -2^31 and 2^31 are exact as REAL.
    if (rounded < -2147483648.0f || rounded >= 2147483648.0f) return ExecError::kInvalidReal;
    result = static_cast<int32_t>(rounded);
    return ExecError::kNone;
}

ExecError unary(Opcode opcode, Stack& stack)
{
    constexpr uint32_t kSign = 0x80000000u;
    const int32_t x = stack.pop();
    int32_t result = 0;
    switch (opcode) {
        case Opcode::kNot: result = x == 0 ? 1 : 0; break;
        case Opcode::kNeg: result = wrap(0u - bitsOf(x)); break;
        case Opcode::kAbs: result = x < 0 ? wrap(0u - bitsOf(x)) : x; break;
        case Opcode::kFNeg:
        case Opcode::kFAbs:
            if (!isFiniteCell(x)) return ExecError::kInvalidReal;
            result = wrap(opcode == Opcode::kFNeg ? bitsOf(x) ^ kSign : bitsOf(x) & ~kSign);
            break;
        case Opcode::kIToF: result = fromReal(static_cast<float>(x)); break;
        case Opcode::kFToI: {
            const ExecError error = realToInteger(x, result);
            if (error != ExecError::kNone) return error;
            break;
        }
        case Opcode::kIToInt: result = clampToInt(x); break;
        case Opcode::kIToBool: result = x != 0 ? 1 : 0; break;
        default: return ExecError::kInternal;
    }
    stack.push(result);
    return ExecError::kNone;
}

// SETPIN, GETPIN and CALL.
ExecError blockAccess(const Program& program, Memory& memory, const Instruction& ins,
                      uint32_t nowMs, Stack& stack)
{
    const BlockType* type = program.blockType(ins.b);
    if (type == nullptr || ins.b >= kMaxBlocks) return ExecError::kInternal;

    if (ins.opcode == Opcode::kCall) {
        if (program.isComponent(ins.b) || type->step == nullptr) return ExecError::kInternal;
        type->step(memory.blockState(ins.b), memory.pins[ins.b], nowMs);
        return ExecError::kNone;
    }

    const PinDirection direction =
        ins.opcode == Opcode::kSetPin ? PinDirection::kInput : PinDirection::kOutput;
    if (ins.a >= type->pinCount || ins.a >= kMaxPins ||
        type->pins[ins.a].direction != direction ||
        type->pins[ins.a].type == ValueType::kString) {
        return ExecError::kInternal;
    }
    const ValueType pinType = type->pins[ins.a].type;
    int32_t& pin = memory.pins[ins.b][ins.a];
    if (ins.opcode == Opcode::kGetPin) {
        stack.push(pinValue(pinType, pin));
    } else {
        pin = pinValue(pinType, stack.pop());
    }
    return ExecError::kNone;
}

// SCOPY and SEQ.
ExecError stringAccess(const Program& program, Memory& memory, const Instruction& ins,
                       Stack& stack)
{
    // A negative c becomes a huge index and is refused.
    const uint32_t other = bitsOf(ins.c);
    if (ins.b >= program.stringCount() || other >= program.stringCount()) {
        return ExecError::kInternal;
    }
    StringSlot& first = memory.strings[ins.b];
    const StringSlot& second = memory.strings[other];
    const size_t secondLength = std::min<size_t>(second.length, kMaxStringCapacity);

    if (ins.opcode == Opcode::kSCopy) {
        const size_t length =
            std::min({secondLength, static_cast<size_t>(first.capacity), kMaxStringCapacity});
        // The text of a slot copied onto itself is already in place.
        if (ins.b != other) std::memcpy(first.text, second.text, length);
        first.text[length] = '\0';
        first.length = static_cast<uint8_t>(length);
        return ExecError::kNone;
    }
    const bool equal = first.length == secondLength &&
                       std::memcmp(first.text, second.text, secondLength) == 0;
    stack.push(equal ? 1 : 0);
    return ExecError::kNone;
}

// Every instruction except END, the jumps and LOOP.
ExecError execute(const Program& program, Memory& memory, const Instruction& ins,
                  uint32_t nowMs, Stack& stack)
{
    switch (ins.opcode) {
        case Opcode::kNop:
            return ExecError::kNone;
        case Opcode::kPush:
            stack.push(ins.c);
            return ExecError::kNone;
        case Opcode::kLoad:
            return load(program, memory, ins, stack);
        case Opcode::kStore:
            return store(program, memory, ins, stack);
        case Opcode::kDup: {
            const int32_t top = stack.pop();
            stack.push(top);
            stack.push(top);
            return ExecError::kNone;
        }
        case Opcode::kDrop:
            stack.pop();
            return ExecError::kNone;
        case Opcode::kSwap: {
            const int32_t y = stack.pop();
            const int32_t x = stack.pop();
            stack.push(y);
            stack.push(x);
            return ExecError::kNone;
        }
        case Opcode::kSel: {
            const int32_t condition = stack.pop();
            const int32_t whenTrue = stack.pop();
            const int32_t whenFalse = stack.pop();
            stack.push(condition != 0 ? whenTrue : whenFalse);
            return ExecError::kNone;
        }
        case Opcode::kAnd:
        case Opcode::kOr:
        case Opcode::kXor:
        case Opcode::kAdd:
        case Opcode::kSub:
        case Opcode::kMul:
        case Opcode::kDiv:
        case Opcode::kMod:
        case Opcode::kMin:
        case Opcode::kMax:
        case Opcode::kEq:
        case Opcode::kNe:
        case Opcode::kLt:
        case Opcode::kLe:
        case Opcode::kGt:
        case Opcode::kGe:
            return integerBinary(ins.opcode, stack);
        case Opcode::kFAdd:
        case Opcode::kFSub:
        case Opcode::kFMul:
        case Opcode::kFDiv:
        case Opcode::kFMin:
        case Opcode::kFMax:
            return realArithmetic(ins.opcode, stack);
        case Opcode::kFEq:
        case Opcode::kFNe:
        case Opcode::kFLt:
        case Opcode::kFLe:
        case Opcode::kFGt:
        case Opcode::kFGe:
            return realComparison(ins.opcode, stack);
        case Opcode::kNot:
        case Opcode::kNeg:
        case Opcode::kAbs:
        case Opcode::kFNeg:
        case Opcode::kFAbs:
        case Opcode::kIToF:
        case Opcode::kFToI:
        case Opcode::kIToInt:
        case Opcode::kIToBool:
            return unary(ins.opcode, stack);
        case Opcode::kSetPin:
        case Opcode::kGetPin:
        case Opcode::kCall:
            return blockAccess(program, memory, ins, nowMs, stack);
        case Opcode::kSCopy:
        case Opcode::kSEq:
            return stringAccess(program, memory, ins, stack);
        case Opcode::kEnd:
        case Opcode::kJmp:
        case Opcode::kJz:
        case Opcode::kLoop:
            break;  // control flow is handled by run
    }
    return ExecError::kInternal;
}

}  // namespace

ExecResult run(const Program& program, Memory& memory, uint32_t nowMs)
{
    if (!program.valid()) return {ExecError::kInternal, 0};

    Stack stack;
    uint16_t returns[kMaxLoops] = {};  // of each LOOP in this scan
    const size_t count = program.instructionCount();
    size_t next = 0;
    // `next` increases, except through a LOOP, which goes back a bounded number of times:
    // the loop ends.
    for (size_t pc = 0; pc < count; pc = next) {
        const auto fault = [pc](ExecError error) {
            return ExecResult{error, static_cast<uint16_t>(pc)};
        };
        const Instruction ins = program.instruction(pc);
        const OpcodeInfo info = opcodeInfo(ins.opcode);
        if (!info.known || stack.depth < info.pops ||
            stack.depth - info.pops + info.pushes > kMaxStackDepth) {
            return fault(ExecError::kInternal);
        }
        next = pc + 1;
        if (ins.opcode == Opcode::kEnd) {
            return stack.depth == 0 ? ExecResult{} : fault(ExecError::kInternal);
        }
        if (ins.opcode == Opcode::kJmp || ins.opcode == Opcode::kJz) {
            if (ins.c <= static_cast<int32_t>(pc) || ins.c >= static_cast<int32_t>(count)) {
                return fault(ExecError::kInternal);
            }
            if (ins.opcode == Opcode::kJmp || stack.pop() == 0) {
                next = static_cast<size_t>(ins.c);
            }
            continue;
        }
        if (ins.opcode == Opcode::kLoop) {
            if (ins.a >= kMaxLoops || ins.c < 0 || ins.c >= static_cast<int32_t>(pc)) {
                return fault(ExecError::kInternal);
            }
            if (returns[ins.a] >= ins.b) return fault(ExecError::kLoopLimit);
            ++returns[ins.a];
            next = static_cast<size_t>(ins.c);
            continue;
        }
        const ExecError error = execute(program, memory, ins, nowMs, stack);
        if (error != ExecError::kNone) return fault(error);
    }
    // The code was left without reaching an END.
    return {ExecError::kInternal, static_cast<uint16_t>(count - 1)};
}

}  // namespace plc
