#include "celg_internal.h"

#include <math.h>

/* --- Candidates and priority ---------------------------------------------- */

bool celg_internal_chunk_hittable(const celg_grid *grid, const celg_chunk_slot *chunk)
{
    if (!chunk->alive || !chunk->visible || !chunk->interactive) {
        return false;
    }
    /* A live chunk's group is NONE or live: groups take their chunks along. */
    return celg_group_id_is_none(chunk->group) || grid->groups[chunk->group.index - 1u].visible;
}

bool celg_internal_chunk_covers(
    const celg_grid *grid,
    uint32_t index,
    int32_t x,
    int32_t y,
    size_t *out_span
)
{
    const celg_chunk_slot *chunk = &grid->chunks[index - 1u];
    if (!celg_internal_rect_contains(chunk->bounds, x, y) ||
        !celg_internal_chunk_hittable(grid, chunk)) {
        return false;
    }
    /* Scan from the span that wins an overlap. */
    const celg_span *spans = celg_internal_spans(chunk);
    for (size_t i = 0u; i < chunk->span_count; ++i) {
        const size_t at = grid->overlap_policy == CELG_OVERLAP_EARLIER_WINS
            ? i : chunk->span_count - 1u - i;
        if (celg_internal_rect_contains(spans[at].cell_rect, x, y)) {
            *out_span = at;
            return true;
        }
    }
    return false;
}

bool celg_internal_group_covers(const celg_grid *grid, uint32_t index, int32_t x, int32_t y)
{
    const celg_group_slot *group = &grid->groups[index - 1u];
    return group->alive && group->visible && group->opaque &&
           celg_internal_rect_contains(
               celg_internal_effective_bounds(grid, group->bounds), x, y);
}

celg_hit_key celg_internal_chunk_key(const celg_grid *grid, uint32_t index)
{
    const celg_chunk_slot *chunk = &grid->chunks[index - 1u];
    celg_hit_key key = {
        .layer = 0,
        .container_seq = chunk->order_seq,
        .kind = CELG_HIT_CHUNK,
        .chunk_seq = chunk->order_seq,
        .chunk_index = index,
        .span_index = 0u
    };
    if (!celg_group_id_is_none(chunk->group)) {
        const celg_group_slot *group = &grid->groups[chunk->group.index - 1u];
        key.layer = group->layer;
        key.container_seq = group->order_seq;
    }
    return key;
}

celg_hit_key celg_internal_group_key(const celg_grid *grid, uint32_t index)
{
    const celg_group_slot *group = &grid->groups[index - 1u];
    celg_hit_key key = {
        .layer = group->layer,
        .container_seq = group->order_seq,
        .kind = CELG_HIT_GROUP_BACKGROUND,
        .chunk_seq = 0u,
        .chunk_index = 0u,
        .span_index = 0u
    };
    return key;
}

static bool seq_precedes(celg_overlap_policy policy, uint64_t a, uint64_t b)
{
    return policy == CELG_OVERLAP_EARLIER_WINS ? a < b : a > b;
}

bool celg_internal_key_precedes(celg_overlap_policy policy, celg_hit_key a, celg_hit_key b)
{
    if (a.layer != b.layer) {
        return a.layer > b.layer;
    }
    if (a.container_seq != b.container_seq) {
        return seq_precedes(policy, a.container_seq, b.container_seq);
    }
    /* Sequence numbers are unique, so both are in the same group from here. */
    if (a.kind != b.kind) {
        return a.kind == CELG_HIT_CHUNK;
    }
    if (a.chunk_seq != b.chunk_seq) {
        return seq_precedes(policy, a.chunk_seq, b.chunk_seq);
    }
    if (a.chunk_index != b.chunk_index) {
        return a.chunk_index > b.chunk_index;
    }
    return a.span_index != b.span_index && seq_precedes(policy, a.span_index, b.span_index);
}

/* --- Results --------------------------------------------------------------- */

static celg_hit_result make_result(celg_hit_kind kind, int32_t x, int32_t y)
{
    celg_hit_result result = {.kind = kind, .cell = {x, y}};
    return result;
}

static celg_hit_result chunk_result(
    const celg_grid *grid,
    uint32_t index,
    size_t span_index,
    int32_t x,
    int32_t y
)
{
    const celg_chunk_slot *chunk = &grid->chunks[index - 1u];
    const celg_span *span = &celg_internal_spans(chunk)[span_index];
    celg_hit_result result = make_result(CELG_HIT_CHUNK, x, y);
    result.group = chunk->group;
    result.chunk = celg_internal_chunk_id(grid, index);
    result.span_index = span_index;
    result.elem_offset = span->elem_offset;
    result.elem_length = span->elem_length;
    return result;
}

static celg_hit_result group_result(const celg_grid *grid, uint32_t index, int32_t x, int32_t y)
{
    celg_hit_result result = make_result(CELG_HIT_GROUP_BACKGROUND, x, y);
    result.group = celg_internal_group_id(grid, index);
    return result;
}

/* Recovers the priority of a result built by the two functions above. */
static celg_hit_key result_key(const celg_grid *grid, const celg_hit_result *result)
{
    if (result->kind != CELG_HIT_CHUNK) {
        return celg_internal_group_key(grid, result->group.index);
    }
    celg_hit_key key = celg_internal_chunk_key(grid, result->chunk.index);
    key.span_index = result->span_index;
    return key;
}

/* --- Queries ---------------------------------------------------------------- */

static bool pixel_to_index(float pixel, float cell_size, int32_t count, int32_t *out_index)
{
    if (!isfinite(pixel) || pixel < 0.0f) {
        return false;
    }
    const double px = (double)pixel;
    const double cw = (double)cell_size;
    if (px >= (double)count * cw) {
        return false;
    }
    const double index = floor(px / cw);
    if (!(index >= 0.0)) {
        return false;
    }
    /* Range-check before converting; an in-bounds quotient may round up. */
    *out_index = index >= (double)count ? count - 1 : (int32_t)index;
    return true;
}

celg_status celg_pixel_to_cell(const celg_grid *grid, float px, float py, celg_cell_pos *out_cell)
{
    celg_cell_pos cell;

    if (grid == NULL || out_cell == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    if (!pixel_to_index(px, grid->cell_w, grid->cols, &cell.x) ||
        !pixel_to_index(py, grid->cell_h, grid->rows, &cell.y)) {
        return CELG_ERR_OUT_OF_BOUNDS;
    }
    *out_cell = cell;
    return CELG_OK;
}

celg_status celg_hit_test_cell(
    const celg_grid *grid,
    int32_t cell_x,
    int32_t cell_y,
    celg_hit_result *out_result
)
{
    if (grid == NULL || out_result == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    if (!celg_internal_in_grid(grid, cell_x, cell_y)) {
        *out_result = make_result(CELG_HIT_NONE, cell_x, cell_y);
        return CELG_OK;
    }

    celg_hit_key best = {0};
    uint32_t best_index = 0u; /* 0 while nothing has been found. */
    for (uint32_t i = 1u; i <= grid->group_used; ++i) {
        if (celg_internal_group_covers(grid, i, cell_x, cell_y)) {
            const celg_hit_key key = celg_internal_group_key(grid, i);
            if (best_index == 0u ||
                celg_internal_key_precedes(grid->overlap_policy, key, best)) {
                best = key;
                best_index = i;
            }
        }
    }
    for (uint32_t i = 1u; i <= grid->chunk_used; ++i) {
        size_t span_index;
        if (celg_internal_chunk_covers(grid, i, cell_x, cell_y, &span_index)) {
            celg_hit_key key = celg_internal_chunk_key(grid, i);
            key.span_index = span_index;
            if (best_index == 0u ||
                celg_internal_key_precedes(grid->overlap_policy, key, best)) {
                best = key;
                best_index = i;
            }
        }
    }

    if (best_index == 0u) {
        *out_result = make_result(CELG_HIT_EMPTY_CELL, cell_x, cell_y);
    } else if (best.kind == CELG_HIT_CHUNK) {
        *out_result = chunk_result(grid, best_index, best.span_index, cell_x, cell_y);
    } else {
        *out_result = group_result(grid, best_index, cell_x, cell_y);
    }
    return CELG_OK;
}

celg_status celg_hit_test_pixel(
    const celg_grid *grid,
    float px,
    float py,
    celg_hit_result *out_result
)
{
    celg_cell_pos cell;

    if (grid == NULL || out_result == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    if (celg_pixel_to_cell(grid, px, py, &cell) != CELG_OK) {
        *out_result = make_result(CELG_HIT_NONE, 0, 0);
        return CELG_OK;
    }
    return celg_hit_test_cell(grid, cell.x, cell.y, out_result);
}

/* Inserts a hit into the sorted prefix of out_hits, dropping the lowest entry
   once the buffer is full. Sorting in the caller's buffer avoids a temporary
   allocation; stacks on one cell are short. */
static void insert_hit(
    const celg_grid *grid,
    celg_hit_result *out_hits,
    size_t capacity,
    size_t *count,
    celg_hit_result hit
)
{
    const celg_hit_key key = result_key(grid, &hit);
    size_t at = *count;

    while (at > 0u && celg_internal_key_precedes(
                          grid->overlap_policy, key, result_key(grid, &out_hits[at - 1u]))) {
        --at;
    }
    if (at == capacity) {
        return;
    }
    if (*count < capacity) {
        ++*count;
    }
    for (size_t i = *count - 1u; i > at; --i) {
        out_hits[i] = out_hits[i - 1u];
    }
    out_hits[at] = hit;
}

celg_status celg_hit_test_cell_all(
    const celg_grid *grid,
    int32_t cell_x,
    int32_t cell_y,
    celg_hit_result *out_hits,
    size_t capacity,
    size_t *out_total
)
{
    size_t total = 0u;
    size_t count = 0u;

    if (grid == NULL || (out_hits == NULL && capacity > 0u)) {
        return CELG_ERR_INVALID_ARG;
    }
    if (celg_internal_in_grid(grid, cell_x, cell_y)) {
        for (uint32_t i = 1u; i <= grid->group_used; ++i) {
            if (celg_internal_group_covers(grid, i, cell_x, cell_y)) {
                ++total;
                if (capacity > 0u) {
                    insert_hit(grid, out_hits, capacity, &count,
                               group_result(grid, i, cell_x, cell_y));
                }
            }
        }
        for (uint32_t i = 1u; i <= grid->chunk_used; ++i) {
            const celg_chunk_slot *chunk = &grid->chunks[i - 1u];
            if (!celg_internal_rect_contains(chunk->bounds, cell_x, cell_y) ||
                !celg_internal_chunk_hittable(grid, chunk)) {
                continue;
            }
            const celg_span *spans = celg_internal_spans(chunk);
            for (size_t j = 0u; j < chunk->span_count; ++j) {
                if (!celg_internal_rect_contains(spans[j].cell_rect, cell_x, cell_y)) {
                    continue;
                }
                ++total;
                if (capacity > 0u) {
                    insert_hit(grid, out_hits, capacity, &count,
                               chunk_result(grid, i, j, cell_x, cell_y));
                }
            }
        }
    }
    return celg_internal_array_status(out_hits, capacity, total, out_total);
}
