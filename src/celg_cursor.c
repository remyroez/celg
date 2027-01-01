#include "celg_internal.h"

#include <float.h>
#include <math.h>

static bool valid_advance_mode(celg_line_advance_mode mode)
{
    return mode == CELG_LINE_ADVANCE_MAX_HEIGHT || mode == CELG_LINE_ADVANCE_FIXED;
}

/* The struct is public, so its settings may have been set to anything. */
static bool valid_settings(const celg_cursor *cursor)
{
    return celg_internal_valid_bounds(cursor->bounds) &&
           celg_internal_valid_wrap_mode(cursor->wrap_mode) &&
           valid_advance_mode(cursor->advance_mode);
}

celg_status celg_cursor_init(
    celg_cursor *cursor,
    int32_t origin_x,
    int32_t origin_y,
    int32_t line_height
)
{
    if (cursor == NULL || line_height <= 0) {
        return CELG_ERR_INVALID_ARG;
    }
    *cursor = (celg_cursor){
        .origin = {origin_x, origin_y},
        .pos = {origin_x, origin_y},
        .line_height = line_height,
        .current_line_height = 0,
        .bounds = {0, 0, 0, 0},
        .wrap_mode = CELG_WRAP_NONE,
        .advance_mode = CELG_LINE_ADVANCE_MAX_HEIGHT
    };
    return CELG_OK;
}

celg_status celg_cursor_init_in_group(
    const celg_grid *grid,
    celg_group_id group,
    int32_t line_height,
    celg_cursor *out_cursor
)
{
    if (grid == NULL || out_cursor == NULL || line_height <= 0) {
        return CELG_ERR_INVALID_ARG;
    }
    celg_rect_i32 bounds = {0, 0, grid->cols, grid->rows};
    celg_wrap_mode wrap_mode = CELG_WRAP_NONE;
    if (!celg_group_id_is_none(group)) {
        const celg_group_slot *slot = celg_internal_group(grid, group);
        if (slot == NULL) {
            return CELG_ERR_INVALID_HANDLE;
        }
        bounds = celg_internal_effective_bounds(grid, slot->bounds);
        wrap_mode = slot->wrap_mode;
    }
    const celg_status status = celg_cursor_init(out_cursor, bounds.x, bounds.y, line_height);
    if (status == CELG_OK) {
        out_cursor->bounds = bounds;
        out_cursor->wrap_mode = wrap_mode;
    }
    return status;
}

celg_status celg_cursor_set_bounds(celg_cursor *cursor, celg_rect_i32 bounds)
{
    if (cursor == NULL || !celg_internal_valid_bounds(bounds)) {
        return CELG_ERR_INVALID_ARG;
    }
    cursor->bounds = bounds;
    return CELG_OK;
}

celg_status celg_cursor_set_wrap_mode(celg_cursor *cursor, celg_wrap_mode wrap_mode)
{
    if (cursor == NULL || !celg_internal_valid_wrap_mode(wrap_mode)) {
        return CELG_ERR_INVALID_ARG;
    }
    cursor->wrap_mode = wrap_mode;
    return CELG_OK;
}

celg_status celg_cursor_set_line_advance_mode(celg_cursor *cursor, celg_line_advance_mode mode)
{
    if (cursor == NULL || !valid_advance_mode(mode)) {
        return CELG_ERR_INVALID_ARG;
    }
    cursor->advance_mode = mode;
    return CELG_OK;
}

celg_status celg_cursor_newline(celg_cursor *cursor)
{
    if (cursor == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    int32_t step = cursor->line_height;
    if (cursor->advance_mode != CELG_LINE_ADVANCE_FIXED && cursor->current_line_height > step) {
        step = cursor->current_line_height;
    }
    /* line_height may have been set to anything, hence the lower limit. */
    const int64_t y = (int64_t)cursor->pos.y + step;
    if (y > INT32_MAX || y < INT32_MIN) {
        return CELG_ERR_OUT_OF_BOUNDS;
    }
    cursor->pos.x = cursor->origin.x;
    cursor->pos.y = (int32_t)y;
    cursor->current_line_height = 0;
    return CELG_OK;
}

/* Finds the exclusive right edge of the rows for a chunk of the given group. */
static celg_status wrap_edge(
    const celg_grid *grid,
    const celg_cursor *cursor,
    celg_group_id group,
    int64_t *out_right
)
{
    celg_rect_i32 region = cursor->bounds;
    if (region.w == 0) {
        region = (celg_rect_i32){0, 0, grid->cols, grid->rows};
        if (!celg_group_id_is_none(group)) {
            const celg_group_slot *slot = celg_internal_group(grid, group);
            if (slot == NULL) {
                return CELG_ERR_INVALID_HANDLE;
            }
            region = celg_internal_effective_bounds(grid, slot->bounds);
        }
    }
    *out_right = (int64_t)region.x + region.w;
    return CELG_OK;
}

static bool mid_row(const celg_cursor *cursor)
{
    return cursor->pos.x > cursor->origin.x;
}

/* Moves past a w x h item that was placed at the cursor. */
static celg_status advance(celg_cursor *cursor, int32_t w, int32_t h)
{
    const int64_t x = (int64_t)cursor->pos.x + w;
    if (x > INT32_MAX) {
        return CELG_ERR_OUT_OF_BOUNDS;
    }
    cursor->pos.x = (int32_t)x;
    if (h > cursor->current_line_height) {
        cursor->current_line_height = h;
    }
    return CELG_OK;
}

celg_status celg_cursor_put_cells(
    celg_grid *grid,
    celg_cursor *cursor,
    const celg_chunk_desc *desc,
    int32_t cell_w,
    int32_t cell_h,
    celg_chunk_id *out_id
)
{
    if (out_id != NULL) {
        *out_id = CELG_CHUNK_NONE;
    }
    if (grid == NULL || cursor == NULL || desc == NULL || out_id == NULL ||
        cell_w <= 0 || cell_h <= 0 || !valid_settings(cursor)) {
        return CELG_ERR_INVALID_ARG;
    }

    celg_cursor next = *cursor;
    celg_status status = CELG_OK;
    if (next.wrap_mode == CELG_WRAP_CELL) {
        int64_t right = 0;
        status = wrap_edge(grid, &next, desc->group, &right);
        if (status == CELG_OK &&
            (next.pos.x >= right || (mid_row(&next) && (int64_t)next.pos.x + cell_w > right))) {
            status = celg_cursor_newline(&next);
        }
    }

    celg_chunk_desc placed = *desc;
    placed.cell_rect = (celg_rect_i32){next.pos.x, next.pos.y, cell_w, cell_h};
    if (status == CELG_OK) {
        status = advance(&next, cell_w, cell_h);
    }
    if (status == CELG_OK) {
        status = celg_chunk_create(grid, &placed, out_id);
    }
    if (status == CELG_OK) {
        *cursor = next;
    }
    return status;
}

/* --- Measured placement ---------------------------------------------------- */

/* The first span is held inline, so a single span needs no allocation. */
typedef struct span_list {
    celg_span first;
    celg_span *items; /* NULL while count <= 1 */
    uint32_t count;
    uint32_t capacity;
} span_list;

static celg_status append_span(const celg_grid *grid, span_list *list, celg_span span)
{
    if (list->count == 0u) {
        list->first = span;
        list->count = 1u;
        return CELG_OK;
    }
    if (list->items == NULL || list->count == list->capacity) {
        celg_span *grown = celg_internal_grow(
            &grid->allocator, list->items, &list->capacity, sizeof *list->items);
        if (grown == NULL) {
            return CELG_ERR_OUT_OF_MEMORY;
        }
        if (list->items == NULL) {
            grown[0] = list->first;
        }
        list->items = grown;
    }
    list->items[list->count++] = span;
    return CELG_OK;
}

static bool valid_extent(float pixels)
{
    return isfinite(pixels) && pixels >= 0.0f;
}

/* Splits the elements of desc into spans, moving the cursor along. Terminates
   because every newline leads to the row start, where each round either places
   at least one element or fails. */
static celg_status layout_spans(
    const celg_grid *grid,
    celg_cursor *cursor,
    const celg_chunk_desc *desc,
    celg_measure_fn measure,
    void *measure_ctx,
    span_list *spans
)
{
    const bool wrap = cursor->wrap_mode == CELG_WRAP_CELL;
    size_t offset = desc->elem_offset;
    size_t remaining = desc->elem_length;
    int64_t right = 0;
    celg_status status = wrap ? wrap_edge(grid, cursor, desc->group, &right) : CELG_OK;

    while (status == CELG_OK && remaining > 0u) {
        int64_t free_cols = 0;
        float available = INFINITY;
        double exact_width = 0.0;
        if (wrap) {
            if (cursor->pos.x >= right) {
                if (cursor->origin.x >= right) {
                    return CELG_ERR_OUT_OF_BOUNDS; /* No row has any room. */
                }
                status = celg_cursor_newline(cursor);
                continue;
            }
            free_cols = right - cursor->pos.x;
            exact_width = (double)free_cols * (double)grid->cell_w;
            available = exact_width < (double)FLT_MAX ? (float)exact_width : FLT_MAX;
        }

        celg_measure_result result = {0};
        status = measure(desc->user_data, desc->user_data_size, offset, remaining, available,
                         &result, measure_ctx);
        if (status != CELG_OK) {
            return status;
        }
        if (!valid_extent(result.width_px) || !valid_extent(result.height_px) ||
            result.elem_count > remaining) {
            return CELG_ERR_INVALID_ARG;
        }
        if (result.elem_count == 0u) {
            status = mid_row(cursor) ? celg_cursor_newline(cursor) : CELG_ERR_OUT_OF_BOUNDS;
            continue;
        }

        celg_span span = {
            .cell_rect = {cursor->pos.x, cursor->pos.y, 1, 1},
            .elem_offset = offset,
            .elem_length = result.elem_count
        };
        if (wrap && free_cols <= INT32_MAX && result.width_px <= available &&
            (double)result.width_px > exact_width) {
            /* `available` was rounded up to a float. Clamp before converting,
               which could otherwise exceed the int32 range. */
            span.cell_rect.w = (int32_t)free_cols;
        } else {
            status = celg_internal_pixels_to_cells(
                result.width_px, grid->cell_w, &span.cell_rect.w);
        }
        if (status == CELG_OK) {
            status = celg_internal_pixels_to_cells(
                result.height_px, grid->cell_h, &span.cell_rect.h);
        }
        if (status != CELG_OK) {
            return status;
        }
        if (wrap && span.cell_rect.w > free_cols) {
            if (result.width_px <= available) {
                /* `available` was rounded up to a float. A run that fits into
                   it must not spill over the edge by a cell. */
                span.cell_rect.w = (int32_t)free_cols;
            } else if (mid_row(cursor)) {
                status = celg_cursor_newline(cursor);
                continue;
            }
        }

        status = advance(cursor, span.cell_rect.w, span.cell_rect.h);
        if (status == CELG_OK) {
            status = append_span(grid, spans, span);
        }
        offset += result.elem_count;
        remaining -= result.elem_count;
        if (status == CELG_OK && wrap && remaining > 0u) {
            status = celg_cursor_newline(cursor);
        }
    }
    return status;
}

celg_status celg_cursor_put_measured(
    celg_grid *grid,
    celg_cursor *cursor,
    const celg_chunk_desc *desc,
    celg_measure_fn measure,
    void *measure_ctx,
    celg_chunk_id *out_id
)
{
    if (out_id != NULL) {
        *out_id = CELG_CHUNK_NONE;
    }
    if (grid == NULL || cursor == NULL || desc == NULL || measure == NULL ||
        desc->elem_length == 0u || desc->elem_length > SIZE_MAX - desc->elem_offset ||
        !celg_internal_valid_user_data(desc->user_data, desc->user_data_size) ||
        !valid_settings(cursor)) {
        return CELG_ERR_INVALID_ARG;
    }
    if (!celg_group_id_is_none(desc->group) && celg_internal_group(grid, desc->group) == NULL) {
        return CELG_ERR_INVALID_HANDLE;
    }

    celg_cursor next = *cursor;
    span_list spans = {0};
    celg_status status = layout_spans(grid, &next, desc, measure, measure_ctx, &spans);
    if (status == CELG_OK) {
        status = celg_chunk_create_spans(
            grid, desc, spans.items != NULL ? spans.items : &spans.first, spans.count, out_id);
    }
    if (spans.items != NULL) {
        grid->allocator.free(
            spans.items, (size_t)spans.capacity * sizeof *spans.items, grid->allocator.user_ctx);
    }
    if (status == CELG_OK) {
        *cursor = next;
    }
    return status;
}
