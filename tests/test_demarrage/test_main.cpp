// Vérifie que la chaîne de test sur PC fonctionne.
#include <unity.h>

void setUp() {}
void tearDown() {}

static void test_chaine_de_test()
{
    TEST_ASSERT_EQUAL_INT(4, 2 + 2);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_chaine_de_test);
    return UNITY_END();
}
