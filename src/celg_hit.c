#include "celg_internal.h"

#include <math.h>

/* --- Candidates and priority ---------------------------------------------- */

/* The point of a query. Pixel queries carry the exact position as well. */
typedef struct hit_point {
    celg_cell_pos cell;
    bool has_pixel;
    float px;
    float py;
} hit_point;

/* False if a visible modal group shuts out this group (or NONE) and layer. */
static bool passes_modal(const celg_grid *grid, celg_group_id group, int32_t layer)
{
    const celg_group_slot *modal = celg_internal_group(grid, grid->modal_group);
    return modal == NULL || !modal->visible || layer > modal->layer ||
           celg_group_id_eq(group, grid->modal_group);
}

/* A live chunk's group is NONE or live: groups take their chunks along. */
static const celg_group_slot *group_of(const celg_grid *grid, const celg_chunk_slot *chunk)
{
    return celg_group_id_is_none(chunk->group) ? NULL : &grid->groups[chunk->group.index - 1u];
}

/* The policy among the chunks of a group and the spans of each chunk. */
static celg_overlap_policy inner_policy(const celg_grid *grid, const celg_group_slot *group)
{
    if (group == NULL || group->overlap_policy == CELG_GROUP_OVERLAP_INHERIT) {
        return grid->overlap_policy;
    }
    return group->overlap_policy == CELG_GROUP_OVERLAP_EARLIER_WINS
        ? CELG_OVERLAP_EARLIER_WINS : CELG_OVERLAP_LATER_WINS;
}

bool celg_internal_chunk_hittable(const celg_grid *grid, const celg_chunk_slot *chunk)
{
    if (!chunk->alive || !chunk->visible || !chunk->interactive) {
        return false;
    }
    const celg_group_slot *group = group_of(grid, chunk);
    return (group == NULL || group->visible) &&
           passes_modal(grid, chunk->group, group != NULL ? group->layer : 0);
}

static bool needs_exact_test(const celg_chunk_slot *chunk, const hit_point *point)
{
    return point->has_pixel && chunk->layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS;
}

static bool axis_contains(float start, float length, float at)
{
    return (double)at >= (double)start && (double)at < (double)start + (double)length;
}

static bool span_contains(
    const celg_chunk_slot *chunk,
    const celg_span *span,
    const hit_point *point
)
{
    if (needs_exact_test(chunk, point)) {
        const celg_rect_f32 rect = span->pixel_rect;
        return axis_contains(rect.x, rect.w, point->px) &&
               axis_contains(rect.y, rect.h, point->py);
    }
    return celg_internal_rect_contains(span->cell_rect, point->cell.x, point->cell.y);
}

/* True if any span of the chunk may be a hit candidate. */
static bool may_cover(const celg_grid *grid, const celg_chunk_slot *chunk, const hit_point *point)
{
    /* The bounds are in cells, so they say nothing certain about pixels. */
    return (needs_exact_test(chunk, point) ||
            celg_internal_rect_contains(chunk->bounds, point->cell.x, point->cell.y)) &&
           celg_internal_chunk_hittable(grid, chunk);
}

static bool top_span(
    const celg_grid *grid,
    const celg_chunk_slot *chunk,
    const hit_point *point,
    size_t *out_span
)
{
    if (!may_cover(grid, chunk, point)) {
        return false;
    }
    /* Scan from the span that wins an overlap. */
    const bool forward = inner_policy(grid, group_of(grid, chunk)) == CELG_OVERLAP_EARLIER_WINS;
    const celg_span *spans = celg_internal_spans(chunk);
    for (size_t i = 0u; i < chunk->span_count; ++i) {
        const size_t at = forward ? i : chunk->span_count - 1u - i;
        if (span_contains(chunk, &spans[at], point)) {
            *out_span = at;
            return true;
        }
    }
    return false;
}

bool celg_internal_chunk_covers(
    const celg_grid *grid,
    uint32_t index,
    int32_t x,
    int32_t y,
    size_t *out_span
)
{
    const hit_point point = {.cell = {x, y}};
    return top_span(grid, &grid->chunks[index - 1u], &point, out_span);
}

bool celg_internal_group_covers(const celg_grid *grid, uint32_t index, int32_t x, int32_t y)
{
    const celg_group_slot *group = &grid->groups[index - 1u];
    return group->alive && group->visible && group->opaque &&
           celg_internal_rect_contains(
               celg_internal_effective_bounds(grid, group->bounds), x, y) &&
           passes_modal(grid, celg_internal_group_id(grid, index), group->layer);
}

celg_hit_key celg_internal_chunk_key(const celg_grid *grid, uint32_t index)
{
    const celg_chunk_slot *chunk = &grid->chunks[index - 1u];
    const celg_group_slot *group = group_of(grid, chunk);
    celg_hit_key key = {
        .layer = group != NULL ? group->layer : 0,
        .container_seq = group != NULL ? group->order_seq : chunk->order_seq,
        .kind = CELG_HIT_CHUNK,
        .z_order = group != NULL ? chunk->z_order : 0,
        .chunk_seq = chunk->order_seq,
        .chunk_index = index,
        .span_index = 0u,
        .inner_policy = inner_policy(grid, group)
    };
    return key;
}

celg_hit_key celg_internal_group_key(const celg_grid *grid, uint32_t index)
{
    const celg_group_slot *group = &grid->groups[index - 1u];
    celg_hit_key key = {
        .layer = group->layer,
        .container_seq = group->order_seq,
        .kind = CELG_HIT_GROUP_BACKGROUND,
        .z_order = 0,
        .chunk_seq = 0u,
        .chunk_index = 0u,
        .span_index = 0u,
        .inner_policy = inner_policy(grid, group)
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
    /* Sequence numbers are unique, so both are in the same container from here
       and share an inner policy. Different policies never meet, which keeps
       this a strict total order. */
    if (a.kind != b.kind) {
        return a.kind == CELG_HIT_CHUNK;
    }
    if (a.z_order != b.z_order) {
        return a.z_order > b.z_order;
    }
    if (a.chunk_seq != b.chunk_seq) {
        return seq_precedes(a.inner_policy, a.chunk_seq, b.chunk_seq);
    }
    if (a.chunk_index != b.chunk_index) {
        return a.chunk_index > b.chunk_index;
    }
    return a.span_index != b.span_index &&
           seq_precedes(a.inner_policy, a.span_index, b.span_index);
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

/* Recovers the priority of a span, or of a background if `kind` says so. */
static celg_hit_key element_key(
    const celg_grid *grid,
    celg_hit_kind kind,
    celg_group_id group,
    celg_chunk_id chunk,
    size_t span_index
)
{
    if (kind != CELG_HIT_CHUNK) {
        return celg_internal_group_key(grid, group.index);
    }
    celg_hit_key key = celg_internal_chunk_key(grid, chunk.index);
    key.span_index = span_index;
    return key;
}

static celg_hit_key result_key(const celg_grid *grid, const celg_hit_result *result)
{
    return element_key(grid, result->kind, result->group, result->chunk, result->span_index);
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

/* False if the pixel lies outside the grid. */
static bool pixel_point(const celg_grid *grid, float px, float py, hit_point *out_point)
{
    *out_point = (hit_point){.has_pixel = true, .px = px, .py = py};
    return celg_pixel_to_cell(grid, px, py, &out_point->cell) == CELG_OK;
}

/* The point must be inside the grid. */
static celg_hit_result find_top_hit(const celg_grid *grid, const hit_point *point)
{
    const int32_t cell_x = point->cell.x;
    const int32_t cell_y = point->cell.y;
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
        if (top_span(grid, &grid->chunks[i - 1u], point, &span_index)) {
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
        return make_result(CELG_HIT_EMPTY_CELL, cell_x, cell_y);
    }
    return best.kind == CELG_HIT_CHUNK
        ? chunk_result(grid, best_index, best.span_index, cell_x, cell_y)
        : group_result(grid, best_index, cell_x, cell_y);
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
    const hit_point point = {.cell = {cell_x, cell_y}};
    *out_result = celg_internal_in_grid(grid, cell_x, cell_y)
        ? find_top_hit(grid, &point)
        : make_result(CELG_HIT_NONE, cell_x, cell_y);
    return CELG_OK;
}

celg_status celg_hit_test_pixel(
    const celg_grid *grid,
    float px,
    float py,
    celg_hit_result *out_result
)
{
    hit_point point;

    if (grid == NULL || out_result == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    *out_result = pixel_point(grid, px, py, &point)
        ? find_top_hit(grid, &point)
        : make_result(CELG_HIT_NONE, 0, 0);
    return CELG_OK;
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

/* Collects the hits on a point, or none if it is NULL. */
static celg_status collect_hits(
    const celg_grid *grid,
    const hit_point *point,
    celg_hit_result *out_hits,
    size_t capacity,
    size_t *out_total
)
{
    size_t total = 0u;
    size_t count = 0u;

    for (uint32_t i = 1u; point != NULL && i <= grid->group_used; ++i) {
        if (celg_internal_group_covers(grid, i, point->cell.x, point->cell.y)) {
            ++total;
            if (capacity > 0u) {
                insert_hit(grid, out_hits, capacity, &count,
                           group_result(grid, i, point->cell.x, point->cell.y));
            }
        }
    }
    for (uint32_t i = 1u; point != NULL && i <= grid->chunk_used; ++i) {
        const celg_chunk_slot *chunk = &grid->chunks[i - 1u];
        if (!may_cover(grid, chunk, point)) {
            continue;
        }
        const celg_span *spans = celg_internal_spans(chunk);
        for (size_t j = 0u; j < chunk->span_count; ++j) {
            if (!span_contains(chunk, &spans[j], point)) {
                continue;
            }
            ++total;
            if (capacity > 0u) {
                insert_hit(grid, out_hits, capacity, &count,
                           chunk_result(grid, i, j, point->cell.x, point->cell.y));
            }
        }
    }
    return celg_internal_array_status(out_hits, capacity, total, out_total);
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
    if (grid == NULL || (out_hits == NULL && capacity > 0u)) {
        return CELG_ERR_INVALID_ARG;
    }
    const hit_point point = {.cell = {cell_x, cell_y}};
    return collect_hits(grid, celg_internal_in_grid(grid, cell_x, cell_y) ? &point : NULL,
                        out_hits, capacity, out_total);
}

celg_status celg_hit_test_pixel_all(
    const celg_grid *grid,
    float px,
    float py,
    celg_hit_result *out_hits,
    size_t capacity,
    size_t *out_total
)
{
    hit_point point;

    if (grid == NULL || (out_hits == NULL && capacity > 0u)) {
        return CELG_ERR_INVALID_ARG;
    }
    return collect_hits(grid, pixel_point(grid, px, py, &point) ? &point : NULL,
                        out_hits, capacity, out_total);
}

/* --- Stack ------------------------------------------------------------------ */

static celg_hit_key entry_key(const celg_grid *grid, const celg_stack_entry *entry)
{
    return element_key(grid, entry->kind, entry->group, entry->chunk, entry->span_index);
}

/* The entries form a binary heap with the lowest priority at the root. Puts
   `entry` into the free leaf `at`, or into an ancestor whose entry moves down. */
static void sift_up(
    const celg_grid *grid,
    celg_stack_entry *heap,
    size_t at,
    celg_stack_entry entry
)
{
    const celg_hit_key key = entry_key(grid, &entry);

    while (at > 0u) {
        const size_t parent = (at - 1u) / 2u;
        if (!celg_internal_key_precedes(
                grid->overlap_policy, entry_key(grid, &heap[parent]), key)) {
            break;
        }
        heap[at] = heap[parent];
        at = parent;
    }
    heap[at] = entry;
}

/* Replaces the root of a heap of `count` >= 1 entries with `entry`. */
static void sift_down(
    const celg_grid *grid,
    celg_stack_entry *heap,
    size_t count,
    celg_stack_entry entry
)
{
    const celg_hit_key key = entry_key(grid, &entry);
    size_t at = 0u;

    while (at < count / 2u) { /* While there is a left child. */
        size_t child = 2u * at + 1u;
        celg_hit_key child_key = entry_key(grid, &heap[child]);
        if (child + 1u < count) {
            const celg_hit_key right_key = entry_key(grid, &heap[child + 1u]);
            if (celg_internal_key_precedes(grid->overlap_policy, child_key, right_key)) {
                child_key = right_key;
                ++child;
            }
        }
        if (!celg_internal_key_precedes(grid->overlap_policy, key, child_key)) {
            break;
        }
        heap[at] = heap[child];
        at = child;
    }
    heap[at] = entry;
}

/* Keeps the `capacity` >= 1 entries of highest priority. */
static void push_entry(
    const celg_grid *grid,
    celg_stack_entry *heap,
    size_t capacity,
    size_t *stored,
    celg_stack_entry entry
)
{
    if (*stored < capacity) {
        sift_up(grid, heap, *stored, entry);
        ++*stored;
    } else if (celg_internal_key_precedes(
                   grid->overlap_policy, entry_key(grid, &entry), entry_key(grid, &heap[0]))) {
        sift_down(grid, heap, capacity, entry);
    }
}

celg_status celg_grid_get_stack(
    const celg_grid *grid,
    celg_stack_entry *out_entries,
    size_t capacity,
    size_t *out_total
)
{
    /* Cannot overflow: each entry stands for a group slot or a span in memory. */
    size_t total = 0u;
    size_t stored = 0u;

    if (grid == NULL || (out_entries == NULL && capacity > 0u)) {
        return CELG_ERR_INVALID_ARG;
    }
    for (uint32_t i = 1u; i <= grid->group_used; ++i) {
        const celg_group_slot *group = &grid->groups[i - 1u];
        if (!group->alive || !group->visible || !group->opaque) {
            continue;
        }
        ++total;
        if (capacity > 0u) {
            const celg_rect_i32 bounds = celg_internal_effective_bounds(grid, group->bounds);
            const celg_stack_entry entry = {
                .kind = CELG_HIT_GROUP_BACKGROUND,
                .group = celg_internal_group_id(grid, i),
                .span = {
                    .cell_rect = bounds,
                    .pixel_rect = celg_internal_pixel_rect(grid, bounds)
                }
            };
            push_entry(grid, out_entries, capacity, &stored, entry);
        }
    }
    for (uint32_t i = 1u; i <= grid->chunk_used; ++i) {
        const celg_chunk_slot *chunk = &grid->chunks[i - 1u];
        if (!chunk->alive || !chunk->visible) {
            continue;
        }
        const celg_group_slot *group = group_of(grid, chunk);
        if (group != NULL && !group->visible) {
            continue;
        }
        total += chunk->span_count;
        if (capacity == 0u) {
            continue;
        }
        const celg_span *spans = celg_internal_spans(chunk);
        for (size_t j = 0u; j < chunk->span_count; ++j) {
            const celg_stack_entry entry = {
                .kind = CELG_HIT_CHUNK,
                .group = chunk->group,
                .chunk = celg_internal_chunk_id(grid, i),
                .span_index = j,
                .span = spans[j]
            };
            push_entry(grid, out_entries, capacity, &stored, entry);
        }
    }

    /* Heapsort: the lowest remaining entry goes behind the shrinking heap. */
    for (size_t count = stored; count > 1u; --count) {
        const celg_stack_entry last = out_entries[count - 1u];
        out_entries[count - 1u] = out_entries[0];
        sift_down(grid, out_entries, count - 1u, last);
    }
    return celg_internal_array_status(out_entries, capacity, total, out_total);
}
