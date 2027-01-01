#ifndef CELG_TEST_ALLOCATOR_H
#define CELG_TEST_ALLOCATOR_H

#include <celg/celg.h>
#include <string.h>
#include "test_harness.h"

/* --- Accounting allocator -------------------------------------------------- */

enum { TRACK_CAPACITY = 256 };

typedef struct tracker {
    void *ptrs[TRACK_CAPACITY];
    size_t sizes[TRACK_CAPACITY];
    size_t live;
    size_t bytes;
    size_t calls;
    size_t reallocs;
    size_t last_size;
    size_t fail_at; /* 1-based allocation call to fail; 0 never fails. */
} tracker;

static size_t tracker_find(const tracker *t, const void *ptr)
{
    size_t i = 0;
    while (i < TRACK_CAPACITY && t->ptrs[i] != ptr) {
        ++i;
    }
    CELG_CHECK(i < TRACK_CAPACITY); /* Unknown pointer, or the tracker is full. */
    return i;
}

static void *track_alloc(size_t size, void *ctx)
{
    tracker *t = ctx;
    CELG_CHECK(size > 0);
    t->last_size = size;
    if (size > SIZE_MAX / 2u) {
        return NULL; /* Allow impossible requests without calling malloc. */
    }
    if (++t->calls == t->fail_at) {
        return NULL;
    }
    const size_t slot = tracker_find(t, NULL);
    void *ptr = malloc(size);
    CELG_CHECK(ptr != NULL);
    t->ptrs[slot] = ptr;
    t->sizes[slot] = size;
    ++t->live;
    t->bytes += size;
    return ptr;
}

static void *track_realloc(void *ptr, size_t old_size, size_t new_size, void *ctx)
{
    tracker *t = ctx;
    CELG_CHECK(ptr != NULL);
    const size_t slot = tracker_find(t, ptr);
    CELG_CHECK_EQ(t->sizes[slot], old_size);
    ++t->reallocs;
    if (++t->calls == t->fail_at) {
        return NULL;
    }
    /* Always move, so that stale internal pointers are caught by ASan. */
    void *moved = malloc(new_size);
    CELG_CHECK(moved != NULL);
    memcpy(moved, ptr, old_size < new_size ? old_size : new_size);
    free(ptr);
    t->ptrs[slot] = moved;
    t->sizes[slot] = new_size;
    t->bytes = t->bytes - old_size + new_size;
    return moved;
}

static void track_free(void *ptr, size_t size, void *ctx)
{
    tracker *t = ctx;
    CELG_CHECK(ptr != NULL);
    const size_t slot = tracker_find(t, ptr);
    CELG_CHECK_EQ(t->sizes[slot], size);
    t->ptrs[slot] = NULL;
    t->sizes[slot] = 0;
    --t->live;
    CELG_CHECK(t->bytes >= size);
    t->bytes -= size;
    free(ptr);
}

static celg_grid_config tracked_config(tracker *t)
{
    celg_grid_config config = celg_grid_config_default();
    config.allocator = (celg_allocator){track_alloc, track_realloc, track_free, t};
    return config;
}

#endif
