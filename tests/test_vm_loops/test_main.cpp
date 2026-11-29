// Virtual machine: loops, which go back a bounded number of times in each scan.
#include <plc/memory.h>
#include <plc/program.h>
#include <plc/vm.h>
#include <unity.h>

#include <vector>

#include "../common/vm_fixture.h"

namespace op = pb::op;
using pb::ins;
using pb::load;
using pb::loop;
using pb::push;
using pb::store;
using vmt::rig;

void setUp() {}
void tearDown() {}

// D0 counts the turns, up to `turns`, then D1 is set.
static std::vector<pb::Instruction> counting(int32_t turns, uint16_t limit)
{
    return {load(pb::kD, 0), push(1),          ins(op::ADD),  store(pb::kD, 0),
            load(pb::kD, 0), push(turns),      ins(op::LT),   pb::jz(9),
            loop(0, limit, 0), push(7),        store(pb::kD, 1), pb::end()};
}

static void test_a_loop_goes_back_until_its_condition()
{
    rig().load(vmt::resources(counting(10, 100)), __LINE__);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(10, rig().memory.data[0]);
    TEST_ASSERT_EQUAL_INT32(7, rig().memory.data[1]);
}

// Ten turns are the first one and nine returns.
static void test_the_limit_is_the_number_of_returns()
{
    rig().load(vmt::resources(counting(10, 9)), __LINE__);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(10, rig().memory.data[0]);

    rig().load(vmt::resources(counting(10, 8)), __LINE__);
    const plc::ExecResult result = rig().run();
    TEST_ASSERT_TRUE(result.error == plc::ExecError::kLoopLimit);
    TEST_ASSERT_EQUAL_UINT16(8, result.instruction);
    TEST_ASSERT_EQUAL_INT32(9, rig().memory.data[0]);
    TEST_ASSERT_EQUAL_INT32(0, rig().memory.data[1]);  // nothing after the fault
}

static void test_a_limit_of_zero()
{
    rig().load(vmt::resources(counting(1, 0)), __LINE__);
    vmt::runOk(__LINE__);
    rig().load(vmt::resources(counting(2, 0)), __LINE__);
    TEST_ASSERT_TRUE(rig().run().error == plc::ExecError::kLoopLimit);
}

static void test_the_largest_limit()
{
    rig().load(vmt::resources(counting(65536, 65535)), __LINE__);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(65536, rig().memory.data[0]);
    rig().load(vmt::resources(counting(65537, 65535)), __LINE__);
    TEST_ASSERT_TRUE(rig().run().error == plc::ExecError::kLoopLimit);
}

// The counters start again at every scan.
static void test_every_scan_counts_anew()
{
    rig().load(vmt::resources(counting(10, 9)), __LINE__);
    for (int scan = 0; scan < 5; ++scan) {
        rig().memory.data[0] = 0;
        vmt::runOk(__LINE__);
    }
}

static void test_an_endless_loop_ends_in_a_fault()
{
    rig().load(vmt::resources({push(1), pb::jz(3), loop(63, 1000, 0), pb::end()}), __LINE__);
    const plc::ExecResult result = rig().run();
    TEST_ASSERT_TRUE(result.error == plc::ExecError::kLoopLimit);
    TEST_ASSERT_EQUAL_UINT16(2, result.instruction);
}

// An inner loop counts all its returns, whatever the turn of the outer one.
static void test_nested_loops_count_apart()
{
    const auto nested = [](uint16_t inner, uint16_t outer) {
        // for (D0 = 0; D0 < 3; D0++) do D2++; while (++D1 % 4 != 0);
        return std::vector<pb::Instruction>{
            load(pb::kD, 2),  push(1),         ins(op::ADD), store(pb::kD, 2),  // 0
            load(pb::kD, 1),  push(1),         ins(op::ADD), ins(op::DUP),      // 4
            store(pb::kD, 1), push(4),         ins(op::MOD), push(0),           // 8
            ins(op::NE),      pb::jz(15),      loop(1, inner, 0),               // 12
            load(pb::kD, 0),  push(1),         ins(op::ADD), store(pb::kD, 0),  // 15
            load(pb::kD, 0),  push(3),         ins(op::LT),  pb::jz(24),        // 19
            loop(0, outer, 0),                                                  // 23
            pb::end()};
    };
    rig().load(vmt::resources(nested(9, 2)), __LINE__);
    vmt::runOk(__LINE__);
    TEST_ASSERT_EQUAL_INT32(12, rig().memory.data[2]);
    rig().load(vmt::resources(nested(8, 2)), __LINE__);
    TEST_ASSERT_EQUAL_UINT16(14, rig().run().instruction);
    rig().load(vmt::resources(nested(9, 1)), __LINE__);
    TEST_ASSERT_EQUAL_UINT16(23, rig().run().instruction);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_a_loop_goes_back_until_its_condition);
    RUN_TEST(test_the_limit_is_the_number_of_returns);
    RUN_TEST(test_a_limit_of_zero);
    RUN_TEST(test_the_largest_limit);
    RUN_TEST(test_every_scan_counts_anew);
    RUN_TEST(test_an_endless_loop_ends_in_a_fault);
    RUN_TEST(test_nested_loops_count_apart);
    return UNITY_END();
}
