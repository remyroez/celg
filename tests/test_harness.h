#ifndef CELG_TEST_HARNESS_H
#define CELG_TEST_HARNESS_H

#include <stddef.h>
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

/* MSVC C11 <stddef.h> omits max_align_t; cover its fundamental alignments. */
#ifdef _MSC_VER
typedef union celg_test_max_align {
    long long ll;
    double d;
    long double ld;
    void *p;
} celg_test_max_align_t;
#else
typedef max_align_t celg_test_max_align_t;
#endif

#endif
