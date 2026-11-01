// Roda todos os TEST_CASE e imprime o resumo do Unity
// ("N Tests M Failures K Ignored"), lido por tools/console.py.

#include "unity.h"

extern "C" void app_main(void)
{
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
