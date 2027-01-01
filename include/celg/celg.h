#ifndef CELG_CELG_H
#define CELG_CELG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CELG_VERSION_MAJOR 0
#define CELG_VERSION_MINOR 1
#define CELG_VERSION_PATCH 0

#ifdef __cplusplus
extern "C" {
#endif

/* Temporary link probe until the Phase 1 API is implemented. */
int celg_version_packed(void);

#ifdef __cplusplus
}
#endif

#endif
