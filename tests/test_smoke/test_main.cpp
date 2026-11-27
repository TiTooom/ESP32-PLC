// Checks that the host test toolchain works.
#include <unity.h>

void setUp() {}
void tearDown() {}

static void test_toolchain()
{
    TEST_ASSERT_EQUAL_INT(4, 2 + 2);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_toolchain);
    return UNITY_END();
}
