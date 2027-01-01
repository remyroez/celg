#ifndef CELG_TEST_HARNESS_H
#define CELG_TEST_HARNESS_H

#include <stdio.h>
#include <stdlib.h>

/* Keep checks active even in release builds with NDEBUG. */
#define CELG_CHECK(expr)                                                      \
    do {                                                                      \
        if (!(expr)) {                                                        \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #expr); \
            exit(EXIT_FAILURE);                                               \
        }                                                                     \
    } while (0)

#define CELG_CHECK_EQ(actual, expected) CELG_CHECK((actual) == (expected))

#endif
