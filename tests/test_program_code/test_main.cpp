// Program::load: instructions, operands, jumps, END, reachability and stack depth.
#include <plc/program.h>
#include <plc/types.h>
#include <unity.h>

#include <cstdio>
#include <string>
#include <vector>

#include "../common/load_check.h"

namespace op = pb::op;
using pb::ins;

void setUp() {}
void tearDown() {}

// Instance 0 is a probe, instance 1 a component. Areas have different sizes.
static pb::ProgramBuilder program(std::vector<pb::Instruction> code)
{
    pb::ProgramBuilder builder = pb::programWith(std::move(code));
    builder.inputBits = 2;
    builder.outputBits = 3;
    builder.memoryBits = 4;
    builder.inputWords = 5;
    builder.outputWords = 6;
    builder.data.assign(7, 0);
    builder.strings.assign(2, {4, ""});
    builder.blocks = {fx::probeEntry(), fx::motorEntry()};
    return builder;
}

static pb::Binary built(std::vector<pb::Instruction> code) { return program(code).build(); }

// A valid instruction of the given kind, placed at index `at`.
static pb::Instruction sample(uint8_t opcode, int at)
{
    switch (opcode) {
        case op::PUSH: return pb::push(-1);
        case op::LOAD: return pb::load(pb::kD, 0);
        case op::STORE: return pb::store(pb::kD, 0);
        case op::JMP: return pb::jmp(at + 1);
        case op::JZ: return pb::jz(at + 1);
        case op::SETPIN: return pb::setPin(fx::kProbeValue, 0);
        case op::GETPIN: return pb::getPin(fx::kProbeSum, 0);
        case op::CALL: return pb::call(0);
        case op::SCOPY: return pb::scopy(0, 1);
        case op::SEQ: return pb::seq(0, 1);
        default: return ins(opcode);
    }
}

// `before` values pushed, the instruction, `after` values dropped, END.
static std::vector<pb::Instruction> around(const pb::OpInfo& info, int before, int after)
{
    // A LOOP goes back, and what follows it is reached another way.
    if (info.code == op::LOOP) {
        return {ins(op::NOP), pb::push(0), pb::jz(4), pb::loop(0, 1, 0), pb::end()};
    }
    std::vector<pb::Instruction> code(static_cast<size_t>(before), pb::push(0));
    if (info.code != op::END) {
        code.push_back(sample(info.code, before));
    }
    code.insert(code.end(), static_cast<size_t>(after), ins(op::DROP));
    code.push_back(pb::end());
    return code;
}

static const pb::OpInfo* findOp(int code)
{
    for (const pb::OpInfo& info : pb::kOps) {
        if (info.code == code) {
            return &info;
        }
    }
    return nullptr;
}

static void test_opcode_values()
{
    using O = plc::Opcode;
    const O values[] = {
        O::kNop,  O::kEnd,  O::kPush, O::kLoad,   O::kStore,   O::kDup,    O::kDrop,
        O::kSwap, O::kSel,  O::kAnd,  O::kOr,     O::kXor,     O::kNot,    O::kAdd,
        O::kSub,  O::kMul,  O::kDiv,  O::kMod,    O::kNeg,     O::kAbs,    O::kMin,
        O::kMax,  O::kEq,   O::kNe,   O::kLt,     O::kLe,      O::kGt,     O::kGe,
        O::kFAdd, O::kFSub, O::kFMul, O::kFDiv,   O::kFNeg,    O::kFAbs,   O::kFMin,
        O::kFMax, O::kFEq,  O::kFNe,  O::kFLt,    O::kFLe,     O::kFGt,    O::kFGe,
        O::kIToF, O::kFToI, O::kIToInt, O::kIToBool, O::kJmp,  O::kJz,     O::kLoop,
        O::kSetPin, O::kGetPin, O::kCall, O::kSCopy, O::kSEq};
    const size_t count = sizeof(values) / sizeof(values[0]);
    TEST_ASSERT_EQUAL_UINT32(sizeof(pb::kOps) / sizeof(pb::kOps[0]), count);
    for (size_t i = 0; i < count; ++i) {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(pb::kOps[i].code, static_cast<uint8_t>(values[i]),
                                       pb::kOps[i].name);
    }
}

static void test_every_instruction_has_a_valid_form()
{
    for (const pb::OpInfo& info : pb::kOps) {
        EXPECT_ACCEPTED(built(around(info, info.pops, info.pushes)), info.name);
    }
}

static void test_unknown_opcodes()
{
    for (int code = 0; code < 256; ++code) {
        if (findOp(code) != nullptr) {
            continue;
        }
        char what[32];
        std::snprintf(what, sizeof(what), "opcode 0x%02X", code);
        EXPECT_ERROR_AT(built({ins(op::NOP), ins(static_cast<uint8_t>(code)), pb::end()}),
                        kBadOpcode, 1, what);
    }
}

static void test_unused_operands_must_be_zero()
{
    for (const pb::OpInfo& info : pb::kOps) {
        const std::vector<pb::Instruction> code = around(info, info.pops, info.pushes);
        const size_t at = static_cast<size_t>(info.code == op::END ? 0 : info.pops);
        std::vector<pb::Instruction> bad;
        if (!info.usesA) {
            for (uint8_t a : {1, 0x80}) {
                bad.push_back(code[at]);
                bad.back().a = a;
            }
        }
        if (!info.usesB) {
            for (uint16_t b : {1, 0x0100, 0x8000}) {
                bad.push_back(code[at]);
                bad.back().b = b;
            }
        }
        if (!info.usesC) {
            for (int32_t c : {1, 0x100, 0x10000, 0x01000000, -1, static_cast<int>(INT32_MIN)}) {
                bad.push_back(code[at]);
                bad.back().c = c;
            }
        }
        for (const pb::Instruction& instruction : bad) {
            std::vector<pb::Instruction> changed = code;
            changed[at] = instruction;
            EXPECT_ERROR_AT(built(changed), kBadOperand, static_cast<uint32_t>(at), info.name);
        }
    }
}

// ---- areas

static void expectLoadAccepted(uint8_t area, uint16_t index, int line)
{
    check::expectAccepted(built({pb::load(area, index), ins(op::DROP), pb::end()}), "LOAD",
                          line);
}

static void expectLoadRefused(uint8_t area, uint16_t index, int line)
{
    check::expectErrorAt(built({pb::load(area, index), ins(op::DROP), pb::end()}),
                         plc::LoadError::kBadOperand, 0, "LOAD", line);
}

static void expectStore(uint8_t area, uint16_t index, bool accepted, int line)
{
    const pb::Binary binary = built({pb::push(0), pb::store(area, index), pb::end()});
    if (accepted) {
        check::expectAccepted(binary, "STORE", line);
    } else {
        check::expectErrorAt(binary, plc::LoadError::kBadOperand, 1, "STORE", line);
    }
}

static void test_load_index_range()
{
    for (uint8_t area = 0; area <= 5; ++area) {
        const uint16_t count = static_cast<uint16_t>(area + 2);
        expectLoadAccepted(area, 0, __LINE__);
        expectLoadAccepted(area, static_cast<uint16_t>(count - 1), __LINE__);
        expectLoadRefused(area, count, __LINE__);
        expectLoadRefused(area, 256, __LINE__);
        expectLoadRefused(area, 512, __LINE__);
        expectLoadRefused(area, 0xFFFF, __LINE__);
    }
}

static void test_load_unknown_area()
{
    for (uint8_t area : {6, 7, 128, 255}) {
        expectLoadRefused(area, 0, __LINE__);
    }
}

static void test_store_areas_and_index_range()
{
    for (uint8_t area : {pb::kQ, pb::kM, pb::kQW, pb::kD}) {
        const uint16_t count = static_cast<uint16_t>(area + 2);
        expectStore(area, static_cast<uint16_t>(count - 1), true, __LINE__);
        expectStore(area, count, false, __LINE__);
        expectStore(area, 0xFFFF, false, __LINE__);
    }
    for (uint8_t area : {pb::kI, pb::kIW, pb::kS, static_cast<uint8_t>(7),
                         static_cast<uint8_t>(255)}) {
        expectStore(area, 0, false, __LINE__);
    }
}

static void test_empty_areas()
{
    for (uint8_t area = 0; area <= 5; ++area) {
        EXPECT_ERROR(pb::programWith({pb::load(area, 0), ins(op::DROP), pb::end()}).build(),
                     kBadOperand, "LOAD from an empty area");
    }
    for (uint8_t area : {pb::kQ, pb::kM, pb::kQW, pb::kD}) {
        EXPECT_ERROR(pb::programWith({pb::push(0), pb::store(area, 0), pb::end()}).build(),
                     kBadOperand, "STORE to an empty area");
    }
}

static void test_largest_indexes()
{
    std::vector<pb::Instruction> code = {
        pb::load(pb::kI, 255),  ins(op::DROP),           pb::load(pb::kQ, 255),
        pb::store(pb::kM, 255), pb::load(pb::kIW, 63),   pb::store(pb::kQW, 63),
        pb::load(pb::kD, 511),  pb::store(pb::kD, 511),  pb::scopy(31, 31),
        pb::seq(31, 0),         ins(op::DROP),           pb::getPin(2, 63),
        pb::setPin(0, 63),      pb::call(63),            pb::end()};
    pb::ProgramBuilder builder = pb::programWith(code);
    builder.inputBits = builder.outputBits = builder.memoryBits = 256;
    builder.inputWords = builder.outputWords = 64;
    builder.data.assign(512, 0);
    builder.strings.assign(32, {1, ""});
    builder.blocks.assign(64, fx::probeEntry());
    EXPECT_ACCEPTED(builder.build(), "highest index of everything");
}

// ---- pins, calls, strings

static void expectBad(const pb::Instruction& instruction, int pops, int pushes, const char* what,
                      int line)
{
    std::vector<pb::Instruction> code(static_cast<size_t>(pops), pb::push(0));
    code.push_back(instruction);
    code.insert(code.end(), static_cast<size_t>(pushes), ins(op::DROP));
    code.push_back(pb::end());
    check::expectErrorAt(built(code), plc::LoadError::kBadOperand, static_cast<uint32_t>(pops),
                         what, line);
}

static void test_setpin_operands()
{
    EXPECT_ACCEPTED(built({pb::push(0), pb::setPin(1, 0), pb::end()}), "second input");
    EXPECT_ACCEPTED(built({pb::push(0), pb::setPin(0, 1), pb::end()}), "component input");
    expectBad(pb::setPin(fx::kProbeSum, 0), 1, 0, "SETPIN on an output", __LINE__);
    expectBad(pb::setPin(fx::kProbeNow, 0), 1, 0, "SETPIN on the last output", __LINE__);
    expectBad(pb::setPin(fx::kMotorActual, 1), 1, 0, "SETPIN on a component output", __LINE__);
    expectBad(pb::setPin(fx::kProbePinCount, 0), 1, 0, "pin == pin count", __LINE__);
    expectBad(pb::setPin(2, 1), 1, 0, "component pin out of range", __LINE__);
    expectBad(pb::setPin(8, 0), 1, 0, "pin 8", __LINE__);
    expectBad(pb::setPin(16, 0), 1, 0, "pin 16", __LINE__);
    expectBad(pb::setPin(255, 0), 1, 0, "pin 255", __LINE__);
    expectBad(pb::setPin(0, 2), 1, 0, "instance == count", __LINE__);
    expectBad(pb::setPin(0, 64), 1, 0, "instance 64", __LINE__);
    expectBad(pb::setPin(0, 0x0100), 1, 0, "instance 256", __LINE__);
    expectBad(pb::setPin(0, 0xFFFF), 1, 0, "instance 65535", __LINE__);
}

static void test_getpin_operands()
{
    EXPECT_ACCEPTED(built({pb::getPin(4, 0), ins(op::DROP), pb::end()}), "last output");
    EXPECT_ACCEPTED(built({pb::getPin(1, 1), ins(op::DROP), pb::end()}), "component output");
    expectBad(pb::getPin(fx::kProbeValue, 0), 0, 1, "GETPIN on an input", __LINE__);
    expectBad(pb::getPin(fx::kProbeEnable, 0), 0, 1, "GETPIN on the second input", __LINE__);
    expectBad(pb::getPin(fx::kMotorSpeed, 1), 0, 1, "GETPIN on a component input", __LINE__);
    expectBad(pb::getPin(fx::kProbePinCount, 0), 0, 1, "pin == pin count", __LINE__);
    expectBad(pb::getPin(255, 0), 0, 1, "pin 255", __LINE__);
    expectBad(pb::getPin(2, 2), 0, 1, "instance == count", __LINE__);
    expectBad(pb::getPin(2, 0xFFFF), 0, 1, "instance 65535", __LINE__);
}

static void test_call_operands()
{
    expectBad(pb::call(1), 0, 0, "CALL of a component", __LINE__);
    expectBad(pb::call(2), 0, 0, "instance == count", __LINE__);
    expectBad(pb::call(64), 0, 0, "instance 64", __LINE__);
    expectBad(pb::call(0x0100), 0, 0, "instance 256", __LINE__);
    expectBad(pb::call(0xFFFF), 0, 0, "instance 65535", __LINE__);
    EXPECT_ERROR(pb::programWith({pb::call(0), pb::end()}).build(), kBadOperand,
                 "CALL without any block");
}

static void test_string_operands()
{
    EXPECT_ACCEPTED(built({pb::scopy(1, 1), pb::end()}), "same string");
    for (int32_t bad : {2, 32, 0x10000, 0x10001, -1, static_cast<int>(INT32_MIN),
                        static_cast<int>(INT32_MAX)}) {
        expectBad(pb::scopy(0, bad), 0, 0, "SCOPY source", __LINE__);
        expectBad(pb::seq(0, bad), 0, 1, "SEQ right string", __LINE__);
    }
    for (uint16_t bad : {2, 32, 0x0100, 0xFFFF}) {
        expectBad(pb::scopy(bad, 0), 0, 0, "SCOPY destination", __LINE__);
        expectBad(pb::seq(bad, 0), 0, 1, "SEQ left string", __LINE__);
    }
    EXPECT_ERROR(pb::programWith({pb::scopy(0, 0), pb::end()}).build(), kBadOperand,
                 "SCOPY without any string");
}

// ---- jumps

static void test_forward_jumps()
{
    EXPECT_ACCEPTED(built({pb::jmp(1), pb::end()}), "JMP to the next instruction");
    EXPECT_ACCEPTED(built({pb::push(0), pb::jz(3), ins(op::NOP), pb::end()}), "JZ to END");
    EXPECT_ACCEPTED(built({pb::push(0), pb::jz(2), pb::end()}), "JZ to the next instruction");
}

static void test_bad_jump_targets()
{
    // The JZ is at index 2; both END instructions stay reachable without it.
    for (int32_t target : {2, 1, 0, -1, 4, 5, 4000, 0x10003, 0x01000003,
                           static_cast<int>(INT32_MIN), static_cast<int>(INT32_MAX)}) {
        char what[48];
        std::snprintf(what, sizeof(what), "JZ to %ld", static_cast<long>(target));
        EXPECT_ERROR_AT(built({ins(op::NOP), pb::push(0), pb::jz(target), pb::end()}), kBadJump,
                        2, what);
    }
    // The JMP is at index 2; index 3 is reached through the first JZ.
    for (int32_t target : {2, 1, 0, -1, 4, 0x10003, static_cast<int>(INT32_MIN),
                           static_cast<int>(INT32_MAX)}) {
        char what[48];
        std::snprintf(what, sizeof(what), "JMP to %ld", static_cast<long>(target));
        EXPECT_ERROR_AT(built({pb::push(0), pb::jz(3), pb::jmp(target), pb::end()}), kBadJump, 2,
                        what);
    }
}

// ---- loops

// NOP, PUSH, JZ to END, then the LOOP at index 3.
static pb::Binary looping(pb::Instruction loop)
{
    return built({ins(op::NOP), pb::push(0), pb::jz(4), loop, pb::end()});
}

static void test_loops_go_back()
{
    // Index 0 and index 1 are reached with an empty stack, as the LOOP is.
    EXPECT_ACCEPTED(looping(pb::loop(0, 1, 0)), "back to the start");
    EXPECT_ACCEPTED(looping(pb::loop(0, 1, 1)), "back to the second instruction");
    EXPECT_ACCEPTED(looping(pb::loop(63, 0xFFFF, 0)), "last counter, largest limit");
    EXPECT_ACCEPTED(looping(pb::loop(0, 0, 0)), "a loop that may never go back");
}

static void test_bad_loop_targets()
{
    for (int32_t target : {3, 4, 5, -1, 4000, 0x10000, static_cast<int>(INT32_MIN),
                           static_cast<int>(INT32_MAX)}) {
        char what[48];
        std::snprintf(what, sizeof(what), "LOOP to %ld", static_cast<long>(target));
        EXPECT_ERROR_AT(looping(pb::loop(0, 1, target)), kBadJump, 3, what);
    }
}

static void test_loop_counters()
{
    for (uint8_t counter : {64, 65, 128, 255}) {
        EXPECT_ERROR_AT(looping(pb::loop(counter, 1, 0)), kBadOperand, 3, "no such counter");
    }
    // Two loops cannot share one counter.
    EXPECT_ERROR_AT(built({pb::push(0), pb::jz(3), pb::loop(5, 1, 0), pb::push(0), pb::jz(6),
                           pb::loop(5, 1, 3), pb::end()}),
                    kBadOperand, 5, "counter used twice");
    EXPECT_ACCEPTED(built({pb::push(0), pb::jz(3), pb::loop(5, 1, 0), pb::push(0), pb::jz(6),
                           pb::loop(6, 1, 3), pb::end()}),
                    "two counters");
}

static void test_loop_stack_and_reach()
{
    // A value is on the stack at the LOOP, none where it goes back to.
    EXPECT_ERROR(built({pb::push(0), pb::jz(4), pb::push(1), pb::loop(0, 1, 0), pb::end()}),
                 kStackMismatch, "stack deeper at the LOOP than at its target");
    // Nothing falls through a LOOP.
    EXPECT_ERROR(built({ins(op::NOP), pb::loop(0, 1, 0), pb::end()}), kUnreachable,
                 "after a LOOP");
}

// ---- END and reachability

static void test_last_instruction_must_be_end()
{
    EXPECT_ERROR(built({ins(op::NOP)}), kMissingEnd, "single NOP");
    EXPECT_ERROR(built({pb::push(1), ins(op::DROP)}), kMissingEnd, "ends with DROP");
    EXPECT_ERROR(built({pb::push(0), pb::jz(3), pb::end(), ins(op::NOP)}), kMissingEnd,
                 "END before the last instruction");
}

static void test_end_in_the_middle()
{
    EXPECT_ACCEPTED(built({pb::push(0), pb::jz(3), pb::end(), pb::end()}), "two exits");
}

static void test_unreachable_instructions()
{
    EXPECT_ERROR(built({pb::end(), pb::end()}), kUnreachable, "after END");
    EXPECT_ERROR(built({pb::end(), ins(op::NOP), pb::end()}), kUnreachable, "NOP after END");
    EXPECT_ERROR(built({pb::jmp(2), ins(op::NOP), pb::end()}), kUnreachable, "jumped over");
    EXPECT_ERROR(built({pb::push(0), pb::jz(4), pb::jmp(5), ins(op::NOP), ins(op::NOP),
                        pb::end()}),
                 kUnreachable, "between a JMP and a jump target");
    EXPECT_ACCEPTED(built({pb::push(0), pb::jz(3), pb::jmp(4), ins(op::NOP), pb::end()}),
                    "all reached through jumps");
}

// ---- stack

static void test_stack_underflow()
{
    for (const pb::OpInfo& info : pb::kOps) {
        if (info.pops == 0) {
            continue;
        }
        for (int before = 0; before < info.pops; ++before) {
            EXPECT_ERROR(built(around(info, before, 0)), kStackUnderflow, info.name);
        }
    }
}

static void test_exact_stack_effect()
{
    for (const pb::OpInfo& info : pb::kOps) {
        if (info.code == op::END || info.code == op::LOOP) {
            continue;  // a LOOP takes nothing: see the loops
        }
        const int before = info.pops + 1;
        const int after = before - info.pops + info.pushes;
        EXPECT_ACCEPTED(built(around(info, before, after)), info.name);
        EXPECT_ERROR(built(around(info, before, after + 1)), kStackUnderflow, info.name);
        EXPECT_ERROR(built(around(info, before, after - 1)), kStackMismatch, info.name);
    }
}

// `depth` pushes, the instructions, then enough drops to empty the stack.
static pb::Binary atDepth(int depth, const std::vector<pb::Instruction>& middle, int result)
{
    std::vector<pb::Instruction> code(static_cast<size_t>(depth), pb::push(1));
    code.insert(code.end(), middle.begin(), middle.end());
    code.insert(code.end(), static_cast<size_t>(result), ins(op::DROP));
    code.push_back(pb::end());
    return built(code);
}

static void test_stack_depth_limit()
{
    EXPECT_ACCEPTED(atDepth(32, {}, 32), "32 values");
    EXPECT_ERROR(atDepth(33, {}, 33), kStackOverflow, "33 values");
    const pb::Instruction growing[] = {pb::push(0), pb::load(pb::kD, 0), ins(op::DUP),
                                       pb::getPin(2, 0), pb::seq(0, 1)};
    for (const pb::Instruction& instruction : growing) {
        EXPECT_ACCEPTED(atDepth(31, {instruction}, 32), "32nd value");
        EXPECT_ERROR(atDepth(32, {instruction}, 33), kStackOverflow, "33rd value");
    }
    EXPECT_ACCEPTED(atDepth(32, {ins(op::SWAP), ins(op::NOT)}, 32), "full stack, no growth");
}

static void test_stack_must_be_empty_at_end()
{
    EXPECT_ERROR(built({pb::push(1), pb::end()}), kStackMismatch, "one value left");
    // Only the exit taken through the jump keeps a value.
    EXPECT_ERROR(built({pb::push(1), pb::push(0), pb::jz(5), ins(op::DROP), pb::end(),
                        pb::end()}),
                 kStackMismatch, "second END not empty");
    // Only the first exit keeps a value.
    EXPECT_ERROR(built({pb::push(1), pb::push(0), pb::jz(4), pb::end(), ins(op::DROP),
                        pb::end()}),
                 kStackMismatch, "first END not empty");
}

static void test_stack_depth_carried_across_jumps()
{
    EXPECT_ACCEPTED(
        built({pb::push(7), pb::push(0), pb::jz(4), ins(op::NOP), ins(op::DROP), pb::end()}),
        "one value carried");
    // if / else leaving one value on both sides
    EXPECT_ACCEPTED(built({pb::push(1), pb::jz(4), pb::push(2), pb::jmp(5), pb::push(3),
                           ins(op::DROP), pb::end()}),
                    "same depth on both paths");
}

static void test_stack_depth_mismatch()
{
    EXPECT_ERROR(built({pb::push(0), pb::jz(3), pb::push(5), ins(op::NOP), pb::end()}),
                 kStackMismatch, "fall-through deeper than the jump");
    EXPECT_ERROR(built({pb::push(1), pb::jz(5), pb::push(2), pb::push(2), pb::jmp(6),
                        pb::push(3), ins(op::DROP), pb::end()}),
                 kStackMismatch, "if and else of different depth");
    // Two jumps with different depths reach the same instruction.
    EXPECT_ERROR(built({pb::push(0), pb::jz(5), pb::push(1), pb::push(0), pb::jz(5),
                        pb::end()}),
                 kStackMismatch, "two jumps, two depths");
}

static void test_underflow_on_a_jump_path()
{
    EXPECT_ERROR(built({pb::push(0), pb::jz(3), pb::end(), ins(op::DROP), pb::end()}),
                 kStackUnderflow, "target reached with an empty stack");
}

// For code errors the position is an instruction index.
static void test_flow_errors_give_an_instruction_index()
{
    EXPECT_ERROR_AT(built({ins(op::NOP), pb::push(0), ins(op::ADD), pb::end()}), kStackUnderflow,
                    2, "ADD with one value");
    std::vector<pb::Instruction> code(33, pb::push(0));
    code.insert(code.end(), 33, ins(op::DROP));
    code.push_back(pb::end());
    EXPECT_ERROR_AT(built(code), kStackOverflow, 32, "33rd push");
    EXPECT_ERROR_AT(built({ins(op::NOP), pb::end(), ins(op::NOP), pb::end()}), kUnreachable, 2,
                    "first unreachable instruction");
    EXPECT_ERROR_AT(built({ins(op::NOP), pb::push(1), pb::end()}), kStackMismatch, 2,
                    "END with a value");
}

static void test_long_programs()
{
    std::vector<pb::Instruction> code;
    for (int i = 0; i < 1999; ++i) {
        code.push_back(pb::push(0));
        code.push_back(pb::jz(2 * i + 2));
    }
    code.push_back(ins(op::NOP));
    code.push_back(pb::end());
    TEST_ASSERT_EQUAL_UINT32(4000, code.size());
    EXPECT_ACCEPTED(built(code), "1999 conditional jumps");
    code.assign(3999, ins(op::NOP));
    code[0] = pb::jmp(3999);
    code.push_back(pb::end());
    EXPECT_ERROR(built(code), kUnreachable, "jump over almost everything");
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_opcode_values);
    RUN_TEST(test_every_instruction_has_a_valid_form);
    RUN_TEST(test_unknown_opcodes);
    RUN_TEST(test_unused_operands_must_be_zero);
    RUN_TEST(test_load_index_range);
    RUN_TEST(test_load_unknown_area);
    RUN_TEST(test_store_areas_and_index_range);
    RUN_TEST(test_empty_areas);
    RUN_TEST(test_largest_indexes);
    RUN_TEST(test_setpin_operands);
    RUN_TEST(test_getpin_operands);
    RUN_TEST(test_call_operands);
    RUN_TEST(test_string_operands);
    RUN_TEST(test_forward_jumps);
    RUN_TEST(test_bad_jump_targets);
    RUN_TEST(test_loops_go_back);
    RUN_TEST(test_bad_loop_targets);
    RUN_TEST(test_loop_counters);
    RUN_TEST(test_loop_stack_and_reach);
    RUN_TEST(test_last_instruction_must_be_end);
    RUN_TEST(test_end_in_the_middle);
    RUN_TEST(test_unreachable_instructions);
    RUN_TEST(test_stack_underflow);
    RUN_TEST(test_exact_stack_effect);
    RUN_TEST(test_stack_depth_limit);
    RUN_TEST(test_stack_must_be_empty_at_end);
    RUN_TEST(test_stack_depth_carried_across_jumps);
    RUN_TEST(test_stack_depth_mismatch);
    RUN_TEST(test_underflow_on_a_jump_path);
    RUN_TEST(test_flow_errors_give_an_instruction_index);
    RUN_TEST(test_long_programs);
    return UNITY_END();
}
