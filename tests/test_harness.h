#ifndef CELG_TEST_HARNESS_H
#define CELG_TEST_HARNESS_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/* Single-threaded tests set this for the duration of a generated scene, so
   failures in shared helpers also identify the input that triggered them. */
typedef struct test_case_context {
    const char *test;
    uint32_t seed;
    int scene;
    int operation;
} test_case_context;

static test_case_context current_case;

static void print_case(void)
{
    if (current_case.test != NULL) {
        fprintf(stderr, "%s seed=%lu scene=%d operation=%d\n", current_case.test,
                (unsigned long)current_case.seed, current_case.scene, current_case.operation);
    }
}

/* Keep checks active even in release builds with NDEBUG. */
#define CELG_CHECK(expr)                                                      \
    do {                                                                      \
        if (!(expr)) {                                                        \
            print_case();                                                     \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #expr); \
            exit(EXIT_FAILURE);                                               \
        }                                                                     \
    } while (0)

#define CELG_CHECK_EQ(actual, expected) CELG_CHECK((actual) == (expected))

/* For bounded integer fields in differential tests. Evaluate each side once. */
#define CELG_CHECK_INT(actual, expected)                                      \
    do {                                                                      \
        const long long got_value = (long long)(actual);                      \
        const long long want_value = (long long)(expected);                   \
        if (got_value != want_value) {                                        \
            print_case();                                                     \
            fprintf(stderr, "%s:%d: %s expected=%lld actual=%lld\n",         \
                    __FILE__, __LINE__, #actual, want_value, got_value);      \
            exit(EXIT_FAILURE);                                               \
        }                                                                     \
    } while (0)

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
