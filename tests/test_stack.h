#ifndef CELG_TEST_STACK_H
#define CELG_TEST_STACK_H

#include <string.h>

#include "celg_internal.h"
#include "test_harness.h"

static bool same_stack_entry(const celg_stack_entry *a, const celg_stack_entry *b)
{
    const celg_span *s = &a->span, *t = &b->span;
    return a->kind == b->kind && celg_group_id_eq(a->group, b->group) &&
           celg_chunk_id_eq(a->chunk, b->chunk) && a->span_index == b->span_index &&
           s->cell_rect.x == t->cell_rect.x && s->cell_rect.y == t->cell_rect.y &&
           s->cell_rect.w == t->cell_rect.w && s->cell_rect.h == t->cell_rect.h &&
           s->pixel_rect.x == t->pixel_rect.x && s->pixel_rect.y == t->pixel_rect.y &&
           s->pixel_rect.w == t->pixel_rect.w && s->pixel_rect.h == t->pixel_rect.h &&
           s->elem_offset == t->elem_offset && s->elem_length == t->elem_length;
}

static celg_hit_key stack_entry_key(const celg_grid *grid, const celg_stack_entry *entry)
{
    if (entry->kind == CELG_HIT_GROUP_BACKGROUND) {
        CELG_CHECK(celg_chunk_id_is_none(entry->chunk) && entry->span_index == 0);
        return celg_internal_group_key(grid, entry->group.index);
    }
    CELG_CHECK_EQ(entry->kind, CELG_HIT_CHUNK);
    celg_hit_key key = celg_internal_chunk_key(grid, entry->chunk.index);
    key.span_index = entry->span_index;
    return key;
}

/* Writes the whole stack to `out`, which has room for `room` entries, and returns
   its size. Checks that the entries are valid and strictly descending, and that
   shorter and longer buffers get the same prefix and nothing beyond it. */
static size_t check_stack(const celg_grid *grid, celg_stack_entry *out, size_t room)
{
    size_t total = SIZE_MAX;
    CELG_CHECK_EQ(celg_grid_get_stack(grid, NULL, 0, &total), CELG_OK);
    CELG_CHECK(total <= room);
    size_t written = SIZE_MAX;
    CELG_CHECK_EQ(celg_grid_get_stack(grid, out, room, &written), CELG_OK);
    CELG_CHECK_EQ(written, total);

    for (size_t i = 0; i < total; ++i) {
        const celg_stack_entry *entry = &out[i];
        if (entry->kind == CELG_HIT_CHUNK) {
            celg_chunk_info info;
            CELG_CHECK_EQ(celg_chunk_get_info(grid, entry->chunk, &info), CELG_OK);
            CELG_CHECK(info.visible && celg_group_id_eq(info.group, entry->group));
            celg_span spans[8];
            CELG_CHECK(info.span_count <= sizeof spans / sizeof spans[0]);
            CELG_CHECK(entry->span_index < info.span_count);
            CELG_CHECK_EQ(celg_chunk_get_spans(grid, entry->chunk, spans, 8, NULL), CELG_OK);
            celg_stack_entry expected = *entry;
            expected.span = spans[entry->span_index];
            CELG_CHECK(same_stack_entry(entry, &expected));
        } else {
            CELG_CHECK(celg_group_is_valid(grid, entry->group));
        }
        if (i > 0) {
            CELG_CHECK(celg_internal_key_precedes(
                grid->overlap_policy, stack_entry_key(grid, entry - 1),
                stack_entry_key(grid, entry)));
        }
    }

    const size_t size = total + 6;
    celg_stack_entry *part = malloc(size * sizeof *part);
    unsigned char *guard = malloc(size * sizeof *part);
    CELG_CHECK(part != NULL && guard != NULL);
    memset(guard, 0xA5, size * sizeof *part);
    const size_t capacities[] = {0, 1, 2, total / 2, total > 0 ? total - 1 : 0, total, total + 5};
    for (size_t c = 0; c < sizeof capacities / sizeof capacities[0]; ++c) {
        const size_t capacity = capacities[c];
        const size_t count = capacity < total ? capacity : total;
        const celg_status expected = capacity < total ? CELG_ERR_BUFFER_TOO_SMALL : CELG_OK;
        memcpy(part, guard, size * sizeof *part);
        written = SIZE_MAX;
        CELG_CHECK_EQ(celg_grid_get_stack(grid, part, capacity, &written), expected);
        CELG_CHECK_EQ(written, total);
        for (size_t i = 0; i < count; ++i) {
            CELG_CHECK(same_stack_entry(&part[i], &out[i]));
        }
        CELG_CHECK(memcmp(part + count, guard, (size - count) * sizeof *part) == 0);
        CELG_CHECK_EQ(celg_grid_get_stack(grid, part, capacity, NULL), expected);
    }
    free(part);
    free(guard);
    return total;
}

#endif
