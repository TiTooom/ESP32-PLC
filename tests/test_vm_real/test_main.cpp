// Virtual machine: REAL arithmetic, comparisons and conversions.
#include <plc/memory.h>
#include <plc/vm.h>
#include <unity.h>

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

#include "../common/vm_fixture.h"

namespace op = pb::op;
using pb::ins;
using pb::pushReal;
using pb::realBits;

static const float kInf = std::numeric_limits<float>::infinity();
static const float kNan = std::numeric_limits<float>::quiet_NaN();

void setUp() {}
void tearDown() {}

static void unary(uint8_t opcode, float x, float expected, int line)
{
    char what[80];
    std::snprintf(what, sizeof(what), "opcode 0x%02X on %g", opcode, static_cast<double>(x));
    vmt::expectValue(realBits(expected), {pushReal(x), ins(opcode)}, what, line);
}

static void binary(uint8_t opcode, float x, float y, float expected, int line)
{
    char what[96];
    std::snprintf(what, sizeof(what), "opcode 0x%02X on x=%g y=%g", opcode,
                  static_cast<double>(x), static_cast<double>(y));
    vmt::expectValue(realBits(expected), {pushReal(x), pushReal(y), ins(opcode)}, what, line);
}

static void invalid(std::vector<pb::Instruction> code, const char* what, int line)
{
    vmt::expectFault(std::move(code), plc::ExecError::kInvalidReal, plc::ExecError::kInvalidReal,
                     what, line);
}

static void invalidBinary(uint8_t opcode, float x, float y, int line)
{
    char what[96];
    std::snprintf(what, sizeof(what), "opcode 0x%02X on x=%g y=%g", opcode,
                  static_cast<double>(x), static_cast<double>(y));
    invalid({pushReal(x), pushReal(y), ins(opcode)}, what, line);
}

#define REAL_UNARY(opcode, x, expected) unary(op::opcode, (x), (expected), __LINE__)
#define REAL_BINARY(opcode, x, y, expected) binary(op::opcode, (x), (y), (expected), __LINE__)
#define REAL_FAULT(opcode, x, y) invalidBinary(op::opcode, (x), (y), __LINE__)

static void test_arithmetic()
{
    REAL_BINARY(FADD, 1.5f, 2.25f, 3.75f);
    REAL_BINARY(FSUB, 1.5f, 2.25f, -0.75f);
    REAL_BINARY(FMUL, 1.5f, -2.0f, -3.0f);
    REAL_BINARY(FDIV, 7.0f, 2.0f, 3.5f);
    REAL_BINARY(FDIV, 1.0f, 3.0f, 1.0f / 3.0f);
    REAL_BINARY(FDIV, 0.0f, 4.0f, 0.0f);
}

static void test_large_and_small_finite_results()
{
    REAL_BINARY(FADD, FLT_MAX, 0.0f, FLT_MAX);
    REAL_BINARY(FSUB, FLT_MAX, FLT_MAX, 0.0f);
    REAL_BINARY(FMUL, FLT_MIN, FLT_MIN, 0.0f);
    REAL_BINARY(FDIV, FLT_MAX, FLT_MAX, 1.0f);
}

static void test_divide_by_zero()
{
    const float numerators[] = {1.0f, -1.0f, 0.0f, -0.0f, FLT_MAX};
    const float zeros[] = {0.0f, -0.0f};
    for (float x : numerators) {
        for (float zero : zeros) {
            vmt::expectFault({pushReal(x), pushReal(zero), ins(op::FDIV)},
                             plc::ExecError::kDivisionByZero, plc::ExecError::kDivisionByZero,
                             "FDIV by zero", __LINE__);
        }
    }
    // Non-finite numerator over zero: both rules apply.
    for (float x : {kInf, -kInf, kNan}) {
        vmt::expectFault({pushReal(x), pushReal(0.0f), ins(op::FDIV)},
                         plc::ExecError::kDivisionByZero, plc::ExecError::kInvalidReal,
                         "non-finite over zero", __LINE__);
    }
}

static void test_overflow_is_a_fault()
{
    REAL_FAULT(FADD, FLT_MAX, FLT_MAX);
    REAL_FAULT(FADD, -FLT_MAX, -FLT_MAX);
    REAL_FAULT(FSUB, FLT_MAX, -FLT_MAX);
    REAL_FAULT(FMUL, FLT_MAX, 2.0f);
    REAL_FAULT(FMUL, -1e30f, 1e30f);
    REAL_FAULT(FDIV, FLT_MAX, 0.5f);
    REAL_FAULT(FDIV, 1.0f, std::numeric_limits<float>::denorm_min());
}

static void test_non_finite_results_are_faults()
{
    REAL_FAULT(FADD, kInf, 1.0f);
    REAL_FAULT(FADD, kInf, -kInf);
    REAL_FAULT(FADD, kNan, 1.0f);
    REAL_FAULT(FADD, 1.0f, kNan);
    REAL_FAULT(FSUB, kInf, kInf);
    REAL_FAULT(FSUB, 1.0f, kInf);
    REAL_FAULT(FMUL, kInf, 0.0f);
    REAL_FAULT(FMUL, kNan, 0.0f);
    REAL_FAULT(FDIV, kInf, 2.0f);
    REAL_FAULT(FDIV, kInf, kInf);
    REAL_FAULT(FDIV, kNan, 2.0f);
    REAL_FAULT(FDIV, 2.0f, kNan);
}

static void test_fneg_and_fabs()
{
    REAL_UNARY(FNEG, 2.5f, -2.5f);
    REAL_UNARY(FNEG, -2.5f, 2.5f);
    REAL_UNARY(FNEG, 0.0f, -0.0f);
    REAL_UNARY(FNEG, FLT_MAX, -FLT_MAX);
    REAL_UNARY(FABS, -2.5f, 2.5f);
    REAL_UNARY(FABS, 2.5f, 2.5f);
    REAL_UNARY(FABS, -0.0f, 0.0f);
    REAL_UNARY(FABS, -FLT_MAX, FLT_MAX);
    for (float value : {kInf, -kInf, kNan}) {
        invalid({pushReal(value), ins(op::FNEG)}, "FNEG", __LINE__);
        invalid({pushReal(value), ins(op::FABS)}, "FABS", __LINE__);
    }
}

static void test_fmin_and_fmax()
{
    REAL_BINARY(FMIN, -2.0f, -3.0f, -3.0f);
    REAL_BINARY(FMIN, -3.0f, -2.0f, -3.0f);
    REAL_BINARY(FMIN, 1.0f, -1.0f, -1.0f);
    REAL_BINARY(FMAX, -2.0f, -3.0f, -2.0f);
    REAL_BINARY(FMAX, -3.0f, -2.0f, -2.0f);
    REAL_BINARY(FMAX, FLT_MAX, -FLT_MAX, FLT_MAX);
}

static void test_fmin_and_fmax_refuse_non_finite_operands()
{
    // In several of these the other operand would be the result.
    for (float value : {kInf, -kInf, kNan}) {
        REAL_FAULT(FMIN, value, 1.0f);
        REAL_FAULT(FMIN, 1.0f, value);
        REAL_FAULT(FMAX, value, 1.0f);
        REAL_FAULT(FMAX, 1.0f, value);
    }
}

static void checkComparisons(float x, float y, int line)
{
    const struct {
        uint8_t opcode;
        bool expected;
    } cases[] = {{op::FEQ, x == y}, {op::FNE, x != y}, {op::FLT, x < y},
                 {op::FLE, x <= y}, {op::FGT, x > y},  {op::FGE, x >= y}};
    for (const auto& item : cases) {
        char what[96];
        std::snprintf(what, sizeof(what), "opcode 0x%02X on x=%g y=%g", item.opcode,
                      static_cast<double>(x), static_cast<double>(y));
        vmt::expectValue(item.expected ? 1 : 0,
                         {pushReal(x), pushReal(y), ins(item.opcode)}, what, line);
    }
}

static void test_comparisons()
{
    const float values[] = {-FLT_MAX, -2.0f, -1.0f, -0.0f, 0.0f, FLT_MIN, 1.0f, 1.5f, FLT_MAX};
    for (float x : values) {
        for (float y : values) {
            checkComparisons(x, y, __LINE__);
        }
    }
}

// IEEE 754 comparison: no fault, NaN is unequal to everything.
static void test_comparisons_with_non_finite_values()
{
    for (float x : {kInf, -kInf, kNan, 1.0f}) {
        for (float y : {kInf, -kInf, kNan}) {
            checkComparisons(x, y, __LINE__);
            checkComparisons(y, x, __LINE__);
        }
    }
}

static void itof(int32_t value, float expected, int line)
{
    vmt::expectValue(realBits(expected), {pb::push(value), ins(op::ITOF)}, "ITOF", line);
}

static void test_itof()
{
    itof(0, 0.0f, __LINE__);
    itof(1, 1.0f, __LINE__);
    itof(-1, -1.0f, __LINE__);
    itof(123456, 123456.0f, __LINE__);
    itof(16777217, 16777216.0f, __LINE__);
    itof(INT32_MAX, 2147483648.0f, __LINE__);
    itof(INT32_MIN, -2147483648.0f, __LINE__);
}

static void test_ftoi_rounds_halves_away_from_zero()
{
    const struct {
        float input;
        int32_t expected;
    } cases[] = {
        {0.0f, 0},           {-0.0f, 0},          {0.25f, 0},
        {-0.25f, 0},         {0.5f, 1},           {-0.5f, -1},
        {1.4f, 1},           {1.5f, 2},           {1.6f, 2},
        {2.5f, 3},           {-1.4f, -1},         {-1.5f, -2},
        {-2.5f, -3},         {0.49999997f, 0},    {-0.49999997f, 0},
        {4194304.5f, 4194305}, {-4194304.5f, -4194305}, {8388609.0f, 8388609},
        {-8388609.0f, -8388609}, {16777216.0f, 16777216},
        {2147483520.0f, 2147483520}, {-2147483520.0f, -2147483520},
        {-2147483648.0f, INT32_MIN}};
    for (const auto& item : cases) {
        char what[48];
        std::snprintf(what, sizeof(what), "FTOI %.9g", static_cast<double>(item.input));
        vmt::expectValue(item.expected, {pushReal(item.input), ins(op::FTOI)}, what, __LINE__);
    }
}

static void test_ftoi_faults()
{
    for (float value : {2147483648.0f, -2147483904.0f, 4294967296.0f, 1e30f, -1e30f, FLT_MAX,
                        -FLT_MAX, kInf, -kInf, kNan}) {
        char what[48];
        std::snprintf(what, sizeof(what), "FTOI %.9g", static_cast<double>(value));
        invalid({pushReal(value), ins(op::FTOI)}, what, __LINE__);
    }
}

// Moves and stores copy the bit pattern, whatever the value.
static void test_moves_do_not_check_reals()
{
    const int32_t pattern = 0x7FC01234;  // a NaN with a payload
    vmt::expectValue(pattern,
                     {pb::push(0), pb::push(pattern), pb::push(1), ins(op::SEL), ins(op::DUP),
                      ins(op::SWAP), ins(op::DROP)},
                     "NaN moved", __LINE__);
}

static void test_chained_expression()
{
    // (3 + 0.5) * 2 / 4 rounded
    vmt::expectValue(2,
                     {pb::push(3), ins(op::ITOF), pushReal(0.5f), ins(op::FADD), pushReal(2.0f),
                      ins(op::FMUL), pushReal(4.0f), ins(op::FDIV), ins(op::FTOI)},
                     "expression", __LINE__);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_arithmetic);
    RUN_TEST(test_large_and_small_finite_results);
    RUN_TEST(test_divide_by_zero);
    RUN_TEST(test_overflow_is_a_fault);
    RUN_TEST(test_non_finite_results_are_faults);
    RUN_TEST(test_fneg_and_fabs);
    RUN_TEST(test_fmin_and_fmax);
    RUN_TEST(test_fmin_and_fmax_refuse_non_finite_operands);
    RUN_TEST(test_comparisons);
    RUN_TEST(test_comparisons_with_non_finite_values);
    RUN_TEST(test_itof);
    RUN_TEST(test_ftoi_rounds_halves_away_from_zero);
    RUN_TEST(test_ftoi_faults);
    RUN_TEST(test_moves_do_not_check_reals);
    RUN_TEST(test_chained_expression);
    return UNITY_END();
}
