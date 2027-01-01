#include <celg/celg.h>

int celg_version_packed(void)
{
    return (CELG_VERSION_MAJOR << 16) | (CELG_VERSION_MINOR << 8) | CELG_VERSION_PATCH;
}
