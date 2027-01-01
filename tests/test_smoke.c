#include <celg/celg.h>
#include "test_harness.h"

int main(void)
{
    CELG_CHECK_EQ(celg_version_packed(), 0x000100);
    return EXIT_SUCCESS;
}
