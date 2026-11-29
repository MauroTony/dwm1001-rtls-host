// Roda todos os TEST_CASE e imprime o resumo do Unity
// ("N Tests M Failures K Ignored"), lido por tools/console.py.

// O unity.h puxa headers do IDF com extensões GNU (#include_next).
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "unity.h"
#pragma GCC diagnostic pop

extern "C" void app_main(void)
{
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
