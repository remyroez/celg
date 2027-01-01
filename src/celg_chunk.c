#include "celg_internal.h"

#include <float.h>
#include <math.h>
#include <string.h>

static bool valid_cell_rect(celg_rect_i32 rect)
{
    return rect.w > 0 && rect.h > 0;
}

static bool valid_pixel_rect(celg_rect_f32 rect)
{
    return isfinite(rect.x) && isfinite(rect.y) &&
           isfinite(rect.w) && rect.w >= 0.0f &&
           isfinite(rect.h) && rect.h >= 0.0f;
}

/* Copies user data into a fresh buffer; *out_copy is NULL for size 0. The
   allocator contract provides max_align_t alignment. */
static celg_status copy_user_data(
    const celg_grid *grid,
    const void *user_data,
    size_t size,
    void **out_copy
)
{
    *out_copy = NULL;
    if (size == 0u) {
        return CELG_OK;
    }
    void *copy = grid->allocator.alloc(size, grid->allocator.user_ctx);
    if (copy == NULL) {
        return CELG_ERR_OUT_OF_MEMORY;
    }
    memcpy(copy, user_data, size);
    *out_copy = copy;
    return CELG_OK;
}

static void free_user_data(celg_grid *grid, celg_chunk_slot *chunk)
{
    if (chunk->user_data != NULL) {
        grid->allocator.free(chunk->user_data, chunk->user_data_size, grid->allocator.user_ctx);
    }
    chunk->user_data = NULL;
    chunk->user_data_size = 0u;
}

/* Leaves the chunk without spans. */
static void free_spans(celg_grid *grid, celg_chunk_slot *chunk)
{
    if (chunk->spans != NULL) {
        grid->allocator.free(
            chunk->spans, chunk->span_count * sizeof *chunk->spans, grid->allocator.user_ctx);
    }
    chunk->spans = NULL;
    chunk->span_count = 0u;
}

/* --- Span geometry --------------------------------------------------------- */

/* Finds the cells touched by [start_px, start_px + length_px), at least one. */
static celg_status axis_to_cells(
    float start_px,
    float length_px,
    float cell_size,
    int32_t *out_start,
    int32_t *out_length
)
{
    const double cell = (double)cell_size;
    const double end_px = (double)start_px + (double)length_px;
    const double start = floor((double)start_px / cell);
    double end = ceil(end_px / cell);

    if (!(start >= (double)INT32_MIN && start <= (double)INT32_MAX)) {
        return CELG_ERR_OUT_OF_BOUNDS;
    }
    /* An empty extent, or one that vanished in the sum, on a cell boundary. */
    if (end <= start) {
        end = start + 1.0;
    }
    /* A quotient rounded down must not leave the extent uncovered. Check the
       range first: only there does adding 1 change the value. */
    while (end - start <= (double)INT32_MAX && end * cell < end_px) {
        end += 1.0;
    }
    if (!(end - start <= (double)INT32_MAX)) {
        return CELG_ERR_OUT_OF_BOUNDS;
    }
    *out_start = (int32_t)start;
    *out_length = (int32_t)(end - start);
    return CELG_OK;
}

static celg_status rect_to_cells(
    celg_rect_f32 rect,
    float cell_w,
    float cell_h,
    celg_rect_i32 *out_rect
)
{
    celg_rect_i32 cells = {0, 0, 0, 0};
    celg_status status = axis_to_cells(rect.x, rect.w, cell_w, &cells.x, &cells.w);
    if (status == CELG_OK) {
        status = axis_to_cells(rect.y, rect.h, cell_h, &cells.y, &cells.h);
    }
    if (status == CELG_OK) {
        *out_rect = cells;
    }
    return status;
}

celg_status celg_pixel_rect_to_cells(
    const celg_grid *grid,
    celg_rect_f32 pixel_rect,
    celg_rect_i32 *out_cell_rect
)
{
    if (grid == NULL || out_cell_rect == NULL || !valid_pixel_rect(pixel_rect)) {
        return CELG_ERR_INVALID_ARG;
    }
    return rect_to_cells(pixel_rect, grid->cell_w, grid->cell_h, out_cell_rect);
}

/* Cell bounding box of at least one valid span. For PIXEL_CONTINUOUS, the cells
   are computed from the pixel rectangles and cell_rect is not read. */
static celg_status bounding_cells(
    celg_layout_mode layout_mode,
    const celg_span *spans,
    size_t count,
    float cell_w,
    float cell_h,
    celg_rect_i32 *out_rect
)
{
    int32_t x0 = INT32_MAX;
    int32_t y0 = INT32_MAX;
    int64_t x1 = INT64_MIN;
    int64_t y1 = INT64_MIN;

    for (size_t i = 0u; i < count; ++i) {
        celg_rect_i32 rect = spans[i].cell_rect;
        if (layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS) {
            const celg_status status = rect_to_cells(spans[i].pixel_rect, cell_w, cell_h, &rect);
            if (status != CELG_OK) {
                return status;
            }
        }
        const int64_t right = (int64_t)rect.x + rect.w;
        const int64_t bottom = (int64_t)rect.y + rect.h;
        x0 = rect.x < x0 ? rect.x : x0;
        y0 = rect.y < y0 ? rect.y : y0;
        x1 = right > x1 ? right : x1;
        y1 = bottom > y1 ? bottom : y1;
    }
    if (x1 - x0 > INT32_MAX || y1 - y0 > INT32_MAX) {
        return CELG_ERR_OUT_OF_BOUNDS;
    }
    *out_rect = (celg_rect_i32){x0, y0, (int32_t)(x1 - x0), (int32_t)(y1 - y0)};
    return CELG_OK;
}

celg_status celg_internal_chunk_bounds(
    const celg_chunk_slot *chunk,
    float cell_w,
    float cell_h,
    celg_rect_i32 *out_bounds
)
{
    return bounding_cells(chunk->layout_mode, celg_internal_spans(chunk), chunk->span_count,
                          cell_w, cell_h, out_bounds);
}

void celg_internal_update_rects(const celg_grid *grid, celg_chunk_slot *chunk)
{
    celg_span *spans = chunk->spans != NULL ? chunk->spans : &chunk->span;

    if (chunk->layout_mode != CELG_LAYOUT_PIXEL_CONTINUOUS) {
        for (size_t i = 0u; i < chunk->span_count; ++i) {
            spans[i].pixel_rect = celg_internal_pixel_rect(grid, spans[i].cell_rect);
        }
        return;
    }
    /* The caller has made sure that none of this fails. */
    for (size_t i = 0u; i < chunk->span_count; ++i) {
        (void)rect_to_cells(
            spans[i].pixel_rect, grid->cell_w, grid->cell_h, &spans[i].cell_rect);
    }
    (void)celg_internal_chunk_bounds(chunk, grid->cell_w, grid->cell_h, &chunk->bounds);
}

static float to_float(double value)
{
    return value <= (double)FLT_MAX ? (float)value : INFINITY;
}

/* The smallest float extent from start whose half-open interval, evaluated in
   double as by the hit test, reaches end. */
static float covering_extent(float start, double end)
{
    float extent = to_float(end - (double)start);
    while (isfinite(extent) && (double)start + (double)extent < end) {
        extent = nextafterf(extent, INFINITY);
    }
    return extent;
}

/* Pixel bounding box of a chunk. */
static celg_rect_f32 bounding_pixels(const celg_grid *grid, const celg_chunk_slot *chunk)
{
    if (chunk->layout_mode != CELG_LAYOUT_PIXEL_CONTINUOUS) {
        return celg_internal_pixel_rect(grid, chunk->bounds);
    }
    const celg_span *spans = celg_internal_spans(chunk);
    if (chunk->span_count == 1u) {
        return spans[0].pixel_rect;
    }
    float x0 = spans[0].pixel_rect.x;
    float y0 = spans[0].pixel_rect.y;
    double max_right = (double)x0 + (double)spans[0].pixel_rect.w;
    double max_bottom = (double)y0 + (double)spans[0].pixel_rect.h;
    for (size_t i = 1u; i < chunk->span_count; ++i) {
        const celg_rect_f32 rect = spans[i].pixel_rect;
        const double right = (double)rect.x + (double)rect.w;
        const double bottom = (double)rect.y + (double)rect.h;
        x0 = rect.x < x0 ? rect.x : x0;
        y0 = rect.y < y0 ? rect.y : y0;
        max_right = right > max_right ? right : max_right;
        max_bottom = bottom > max_bottom ? bottom : max_bottom;
    }
    return (celg_rect_f32){
        x0, y0, covering_extent(x0, max_right), covering_extent(y0, max_bottom)};
}

/* --- Creation ---------------------------------------------------------------- */

celg_chunk_desc celg_chunk_desc_default(void)
{
    celg_chunk_desc desc = {
        .group = {0u, 0u},
        .cell_rect = {0, 0, 1, 1},
        .elem_offset = 0u,
        .elem_length = 0u,
        .visible = true,
        .interactive = true,
        .user_data = NULL,
        .user_data_size = 0u,
        .tag = 0u,
        .z_order = 0
    };
    return desc;
}

/* Only reads the span rectangles that layout_mode treats as given. */
static celg_status create_chunk(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    celg_layout_mode layout_mode,
    const celg_span *spans,
    size_t span_count,
    celg_chunk_id *out_id
)
{
    if (out_id != NULL) {
        *out_id = CELG_CHUNK_NONE;
    }
    if (grid == NULL || desc == NULL || spans == NULL || span_count == 0u ||
        !celg_internal_valid_user_data(desc->user_data, desc->user_data_size)) {
        return CELG_ERR_INVALID_ARG;
    }
    /* No such array can exist, so do not even look at it. */
    if (span_count > SIZE_MAX / sizeof *spans) {
        return CELG_ERR_OUT_OF_MEMORY;
    }
    for (size_t i = 0u; i < span_count; ++i) {
        if (layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS
                ? !valid_pixel_rect(spans[i].pixel_rect)
                : !valid_cell_rect(spans[i].cell_rect)) {
            return CELG_ERR_INVALID_ARG;
        }
    }
    celg_rect_i32 bounds;
    celg_status status = bounding_cells(
        layout_mode, spans, span_count, grid->cell_w, grid->cell_h, &bounds);
    if (status != CELG_OK) {
        return status;
    }

    celg_group_slot *group = NULL;
    if (!celg_group_id_is_none(desc->group)) {
        group = celg_internal_group(grid, desc->group);
        if (group == NULL) {
            return CELG_ERR_INVALID_HANDLE;
        }
    }

    /* Acquire everything that can fail before touching observable state. */
    celg_chunk_slot created = {
        .alive = true,
        .visible = desc->visible,
        .interactive = desc->interactive,
        .group = group != NULL ? desc->group : CELG_GROUP_NONE,
        .layout_mode = layout_mode,
        .z_order = desc->z_order,
        .bounds = bounds,
        .span_count = span_count,
        .tag = desc->tag,
        .user_data_size = desc->user_data_size
    };
    status = copy_user_data(grid, desc->user_data, desc->user_data_size, &created.user_data);
    if (status != CELG_OK) {
        return status;
    }
    if (span_count == 1u) {
        created.span = spans[0];
    } else {
        const size_t size = span_count * sizeof *spans;
        created.spans = grid->allocator.alloc(size, grid->allocator.user_ctx);
        if (created.spans == NULL) {
            free_user_data(grid, &created);
            return CELG_ERR_OUT_OF_MEMORY;
        }
        memcpy(created.spans, spans, size);
    }
    /* Grow the slots last: a grown array could not be rolled back. */
    if (grid->chunk_free == 0u && grid->chunk_used == grid->chunk_capacity) {
        celg_chunk_slot *grown = celg_internal_grow(
            &grid->allocator, grid->chunks, &grid->chunk_capacity, sizeof *grid->chunks);
        if (grown == NULL) {
            free_spans(grid, &created);
            free_user_data(grid, &created);
            return CELG_ERR_OUT_OF_MEMORY;
        }
        grid->chunks = grown;
    }
    celg_internal_update_rects(grid, &created);

    created.order_seq = celg_internal_next_seq(grid);
    created.generation = 1u;
    uint32_t index = grid->chunk_free;
    if (index != 0u) {
        created.generation = grid->chunks[index - 1u].generation;
        grid->chunk_free = grid->chunks[index - 1u].next_free;
    } else {
        index = ++grid->chunk_used;
    }

    grid->chunks[index - 1u] = created;
    ++grid->chunk_count;
    if (group != NULL) {
        ++group->chunk_count;
    }
    if (out_id != NULL) {
        *out_id = celg_internal_chunk_id(grid, index);
    }
    return CELG_OK;
}

celg_status celg_chunk_create_spans(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    const celg_span *spans,
    size_t span_count,
    celg_chunk_id *out_id
)
{
    return create_chunk(grid, desc, CELG_LAYOUT_CELL_SNAP, spans, span_count, out_id);
}

celg_status celg_chunk_create(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    celg_chunk_id *out_id
)
{
    celg_span span = {.cell_rect = {0, 0, 0, 0}};
    if (desc != NULL) {
        span.cell_rect = desc->cell_rect;
        span.elem_offset = desc->elem_offset;
        span.elem_length = desc->elem_length;
    }
    return celg_chunk_create_spans(grid, desc, &span, 1u, out_id);
}

celg_status celg_chunk_create_pixel_spans(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    const celg_span *spans,
    size_t span_count,
    celg_chunk_id *out_id
)
{
    return create_chunk(grid, desc, CELG_LAYOUT_PIXEL_CONTINUOUS, spans, span_count, out_id);
}

celg_status celg_chunk_create_pixel_rect(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    celg_rect_f32 pixel_rect,
    celg_chunk_id *out_id
)
{
    celg_span span = {.pixel_rect = pixel_rect};
    if (desc != NULL) {
        span.elem_offset = desc->elem_offset;
        span.elem_length = desc->elem_length;
    }
    return celg_chunk_create_pixel_spans(grid, desc, &span, 1u, out_id);
}

celg_status celg_internal_pixels_to_cells(float pixels, float cell_size, int32_t *out_cells)
{
    const double cells = ceil((double)pixels / (double)cell_size);

    /* Also rejects an infinite quotient. */
    if (!(cells <= (double)INT32_MAX)) {
        return CELG_ERR_OUT_OF_BOUNDS;
    }
    int32_t out = cells > 1.0 ? (int32_t)cells : 1;

    /* A quotient rounded down must not leave the extent uncovered. */
    while ((double)out * (double)cell_size < (double)pixels) {
        if (out == INT32_MAX) {
            return CELG_ERR_OUT_OF_BOUNDS;
        }
        ++out;
    }
    *out_cells = out;
    return CELG_OK;
}

celg_status celg_chunk_create_from_pixels(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    float width_px,
    float height_px,
    celg_chunk_id *out_id
)
{
    if (out_id != NULL) {
        *out_id = CELG_CHUNK_NONE;
    }
    if (grid == NULL || desc == NULL ||
        !isfinite(width_px) || width_px < 0.0f ||
        !isfinite(height_px) || height_px < 0.0f) {
        return CELG_ERR_INVALID_ARG;
    }

    celg_chunk_desc sized = *desc;
    celg_status status = celg_internal_pixels_to_cells(width_px, grid->cell_w, &sized.cell_rect.w);
    if (status == CELG_OK) {
        status = celg_internal_pixels_to_cells(height_px, grid->cell_h, &sized.cell_rect.h);
    }
    return status == CELG_OK ? celg_chunk_create(grid, &sized, out_id) : status;
}

void celg_internal_release_chunk(celg_grid *grid, uint32_t index)
{
    celg_chunk_slot *chunk = &grid->chunks[index - 1u];
    celg_group_slot *group = celg_internal_group(grid, chunk->group);

    free_spans(grid, chunk);
    free_user_data(grid, chunk);
    chunk->alive = false;
    chunk->generation = celg_internal_next_generation(chunk->generation);
    chunk->next_free = grid->chunk_free;
    grid->chunk_free = index;
    --grid->chunk_count;
    if (group != NULL) {
        --group->chunk_count;
    }
}

/* Shared preamble of destroy and the setters. */
static celg_status find_chunk(celg_grid *grid, celg_chunk_id id, celg_chunk_slot **out_chunk)
{
    if (grid == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    *out_chunk = celg_internal_chunk(grid, id);
    return *out_chunk != NULL ? CELG_OK : CELG_ERR_INVALID_HANDLE;
}

celg_status celg_chunk_destroy(celg_grid *grid, celg_chunk_id id)
{
    celg_chunk_slot *chunk = NULL;
    const celg_status status = find_chunk(grid, id, &chunk);
    if (status == CELG_OK) {
        celg_internal_release_chunk(grid, id.index);
    }
    return status;
}

bool celg_chunk_is_valid(const celg_grid *grid, celg_chunk_id id)
{
    return grid != NULL && celg_internal_chunk(grid, id) != NULL;
}

celg_status celg_chunk_get_info(
    const celg_grid *grid,
    celg_chunk_id id,
    celg_chunk_info *out_info
)
{
    if (grid == NULL || out_info == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    const celg_chunk_slot *chunk = celg_internal_chunk(grid, id);
    if (chunk == NULL) {
        return CELG_ERR_INVALID_HANDLE;
    }
    *out_info = (celg_chunk_info){
        .id = id,
        .group = chunk->group,
        .cell_rect = chunk->bounds,
        .pixel_rect = bounding_pixels(grid, chunk),
        .span_count = chunk->span_count,
        .user_data_size = chunk->user_data_size,
        .visible = chunk->visible,
        .interactive = chunk->interactive,
        .order_seq = chunk->order_seq,
        .tag = chunk->tag,
        .z_order = chunk->z_order,
        .layout_mode = chunk->layout_mode
    };
    return CELG_OK;
}

celg_status celg_chunk_get_spans(
    const celg_grid *grid,
    celg_chunk_id id,
    celg_span *out_spans,
    size_t capacity,
    size_t *out_total
)
{
    if (grid == NULL || (out_spans == NULL && capacity > 0u)) {
        return CELG_ERR_INVALID_ARG;
    }
    const celg_chunk_slot *chunk = celg_internal_chunk(grid, id);
    if (chunk == NULL) {
        return CELG_ERR_INVALID_HANDLE;
    }
    const celg_span *spans = celg_internal_spans(chunk);
    for (size_t i = 0u; i < chunk->span_count && i < capacity; ++i) {
        out_spans[i] = spans[i];
    }
    return celg_internal_array_status(out_spans, capacity, chunk->span_count, out_total);
}

static void *user_data_of(const celg_grid *grid, celg_chunk_id id, size_t *out_size)
{
    const celg_chunk_slot *chunk = grid != NULL ? celg_internal_chunk(grid, id) : NULL;

    if (out_size != NULL) {
        *out_size = chunk != NULL ? chunk->user_data_size : 0u;
    }
    return chunk != NULL ? chunk->user_data : NULL;
}

const void *celg_chunk_user_data(const celg_grid *grid, celg_chunk_id id, size_t *out_size)
{
    return user_data_of(grid, id, out_size);
}

void *celg_chunk_user_data_mut(celg_grid *grid, celg_chunk_id id, size_t *out_size)
{
    return user_data_of(grid, id, out_size);
}

celg_status celg_chunk_set_user_data(
    celg_grid *grid,
    celg_chunk_id id,
    const void *user_data,
    size_t user_data_size
)
{
    celg_chunk_slot *chunk = NULL;
    void *copy = NULL;

    if (!celg_internal_valid_user_data(user_data, user_data_size)) {
        return CELG_ERR_INVALID_ARG;
    }
    celg_status status = find_chunk(grid, id, &chunk);
    if (status == CELG_OK) {
        /* Copy before freeing: user_data may point into the old buffer. */
        status = copy_user_data(grid, user_data, user_data_size, &copy);
    }
    if (status == CELG_OK) {
        free_user_data(grid, chunk);
        chunk->user_data = copy;
        chunk->user_data_size = user_data_size;
    }
    return status;
}

/* Replaces all spans by one, which keeps the element range of the first. The
   rectangle that layout_mode derives is filled in. */
static void set_single_span(
    celg_grid *grid,
    celg_chunk_slot *chunk,
    celg_layout_mode layout_mode,
    celg_rect_i32 cell_rect,
    celg_rect_f32 pixel_rect
)
{
    chunk->span = celg_internal_spans(chunk)[0];
    free_spans(grid, chunk);
    chunk->span.cell_rect = cell_rect;
    chunk->span.pixel_rect = pixel_rect;
    chunk->span_count = 1u;
    chunk->layout_mode = layout_mode;
    chunk->bounds = cell_rect;
    celg_internal_update_rects(grid, chunk);
}

celg_status celg_chunk_set_cell_rect(celg_grid *grid, celg_chunk_id id, celg_rect_i32 cell_rect)
{
    celg_chunk_slot *chunk = NULL;
    if (!valid_cell_rect(cell_rect)) {
        return CELG_ERR_INVALID_ARG;
    }
    const celg_status status = find_chunk(grid, id, &chunk);
    if (status == CELG_OK) {
        set_single_span(grid, chunk, CELG_LAYOUT_CELL_SNAP, cell_rect,
                        (celg_rect_f32){0.0f, 0.0f, 0.0f, 0.0f});
    }
    return status;
}

celg_status celg_chunk_set_pixel_rect(celg_grid *grid, celg_chunk_id id, celg_rect_f32 pixel_rect)
{
    celg_chunk_slot *chunk = NULL;
    celg_rect_i32 cell_rect = {0, 0, 0, 0};
    if (!valid_pixel_rect(pixel_rect)) {
        return CELG_ERR_INVALID_ARG;
    }
    celg_status status = find_chunk(grid, id, &chunk);
    if (status == CELG_OK) {
        status = rect_to_cells(pixel_rect, grid->cell_w, grid->cell_h, &cell_rect);
    }
    if (status == CELG_OK) {
        set_single_span(grid, chunk, CELG_LAYOUT_PIXEL_CONTINUOUS, cell_rect, pixel_rect);
    }
    return status;
}

celg_status celg_chunk_set_z_order(celg_grid *grid, celg_chunk_id id, int32_t z_order)
{
    celg_chunk_slot *chunk = NULL;
    const celg_status status = find_chunk(grid, id, &chunk);
    if (status == CELG_OK) {
        chunk->z_order = z_order;
    }
    return status;
}

celg_status celg_chunk_set_visible(celg_grid *grid, celg_chunk_id id, bool visible)
{
    celg_chunk_slot *chunk = NULL;
    const celg_status status = find_chunk(grid, id, &chunk);
    if (status == CELG_OK) {
        chunk->visible = visible;
    }
    return status;
}

celg_status celg_chunk_set_interactive(celg_grid *grid, celg_chunk_id id, bool interactive)
{
    celg_chunk_slot *chunk = NULL;
    const celg_status status = find_chunk(grid, id, &chunk);
    if (status == CELG_OK) {
        chunk->interactive = interactive;
    }
    return status;
}

celg_status celg_chunk_bring_to_front(celg_grid *grid, celg_chunk_id id)
{
    celg_chunk_slot *chunk = NULL;
    const celg_status status = find_chunk(grid, id, &chunk);
    if (status == CELG_OK) {
        chunk->order_seq = celg_internal_next_seq(grid);
    }
    return status;
}

size_t celg_grid_chunk_count(const celg_grid *grid)
{
    return grid != NULL ? grid->chunk_count : 0u;
}

celg_status celg_grid_get_chunks(
    const celg_grid *grid,
    celg_chunk_id *out_ids,
    size_t capacity,
    size_t *out_total
)
{
    if (grid == NULL || (out_ids == NULL && capacity > 0u)) {
        return CELG_ERR_INVALID_ARG;
    }
    size_t written = 0u;
    for (uint32_t i = 1u; i <= grid->chunk_used && written < capacity; ++i) {
        if (grid->chunks[i - 1u].alive) {
            out_ids[written++] = celg_internal_chunk_id(grid, i);
        }
    }
    return celg_internal_array_status(out_ids, capacity, grid->chunk_count, out_total);
}

size_t celg_group_chunk_count(const celg_grid *grid, celg_group_id group)
{
    const celg_group_slot *slot = grid != NULL ? celg_internal_group(grid, group) : NULL;
    return slot != NULL ? slot->chunk_count : 0u;
}

celg_status celg_group_get_chunks(
    const celg_grid *grid,
    celg_group_id group,
    celg_chunk_id *out_ids,
    size_t capacity,
    size_t *out_total
)
{
    if (grid == NULL || (out_ids == NULL && capacity > 0u)) {
        return CELG_ERR_INVALID_ARG;
    }
    const celg_group_slot *slot = celg_internal_group(grid, group);
    if (slot == NULL) {
        return CELG_ERR_INVALID_HANDLE;
    }
    size_t written = 0u;
    for (uint32_t i = 1u; i <= grid->chunk_used && written < capacity; ++i) {
        const celg_chunk_slot *chunk = &grid->chunks[i - 1u];
        if (chunk->alive && celg_group_id_eq(chunk->group, group)) {
            out_ids[written++] = celg_internal_chunk_id(grid, i);
        }
    }
    return celg_internal_array_status(out_ids, capacity, slot->chunk_count, out_total);
}
