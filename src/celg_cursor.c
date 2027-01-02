#include "celg_internal.h"

#include <float.h>
#include <math.h>

static bool valid_advance_mode(celg_line_advance_mode mode)
{
    return mode == CELG_LINE_ADVANCE_MAX_HEIGHT || mode == CELG_LINE_ADVANCE_FIXED ||
           mode == CELG_LINE_ADVANCE_CELL_ROW_SNAP;
}

static bool valid_bounds_px(celg_rect_f32 bounds)
{
    return isfinite(bounds.x) && isfinite(bounds.y) &&
           isfinite(bounds.w) && isfinite(bounds.h) &&
           ((bounds.w == 0.0f && bounds.h == 0.0f) || (bounds.w > 0.0f && bounds.h > 0.0f));
}

static bool finite_vec2(celg_vec2_f32 v)
{
    return isfinite(v.x) && isfinite(v.y);
}

/* The struct is public, so its settings may have been set to anything. */
static bool valid_settings(const celg_cursor *cursor)
{
    return celg_internal_valid_bounds(cursor->bounds) &&
           celg_internal_valid_wrap_mode(cursor->wrap_mode) &&
           valid_advance_mode(cursor->advance_mode) &&
           celg_internal_valid_layout_mode(cursor->layout_mode);
}

static bool valid_settings_px(const celg_cursor *cursor)
{
    return valid_bounds_px(cursor->bounds_px) && finite_vec2(cursor->origin_px) &&
           finite_vec2(cursor->pos_px);
}

static bool valid_cell_size(const celg_cursor *cursor)
{
    return isfinite(cursor->cell_w) && cursor->cell_w > 0.0f &&
           isfinite(cursor->cell_h) && cursor->cell_h > 0.0f;
}

/* --- Pixel positions --------------------------------------------------------- */

static celg_status cell_at(float pixel, float cell_size, int32_t *out_cell)
{
    const double cell = floor((double)pixel / (double)cell_size);
    if (!(cell >= (double)INT32_MIN && cell <= (double)INT32_MAX)) {
        return CELG_ERR_OUT_OF_BOUNDS;
    }
    *out_cell = (int32_t)cell;
    return CELG_OK;
}

/* The smallest float that is not below an exact row boundary, so that the
   stored position never falls into the row above. INFINITY if there is none. */
static float row_to_float_ceil(double exact)
{
    if (!(fabs(exact) <= (double)FLT_MAX)) {
        return INFINITY;
    }
    const float stored = (float)exact;
    return (double)stored < exact ? nextafterf(stored, INFINITY) : stored;
}

/* Moves pos_px, and pos to the cell that contains it. Changes nothing if either
   cannot be represented. */
static celg_status move_to_px(celg_cursor *cursor, double x, double y)
{
    celg_cell_pos pos = {0, 0};

    if (!(fabs(x) <= (double)FLT_MAX && fabs(y) <= (double)FLT_MAX)) {
        return CELG_ERR_OUT_OF_BOUNDS;
    }
    const celg_vec2_f32 pos_px = {(float)x, (float)y};
    celg_status status = cell_at(pos_px.x, cursor->cell_w, &pos.x);
    if (status == CELG_OK) {
        status = cell_at(pos_px.y, cursor->cell_h, &pos.y);
    }
    if (status == CELG_OK) {
        cursor->pos_px = pos_px;
        cursor->pos = pos;
    }
    return status;
}

/* --- Setup ------------------------------------------------------------------- */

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
        .advance_mode = CELG_LINE_ADVANCE_MAX_HEIGHT,
        .layout_mode = CELG_LAYOUT_CELL_SNAP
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
    celg_layout_mode layout_mode = CELG_LAYOUT_CELL_SNAP;
    if (!celg_group_id_is_none(group)) {
        const celg_group_slot *slot = celg_internal_group(grid, group);
        if (slot == NULL) {
            return CELG_ERR_INVALID_HANDLE;
        }
        bounds = celg_internal_effective_bounds(grid, slot->bounds);
        wrap_mode = slot->wrap_mode;
        layout_mode = slot->layout_mode;
    }
    const celg_status status = celg_cursor_init(out_cursor, bounds.x, bounds.y, line_height);
    if (status == CELG_OK) {
        out_cursor->bounds = bounds;
        out_cursor->wrap_mode = wrap_mode;
        out_cursor->layout_mode = layout_mode;
        const celg_rect_f32 bounds_px = celg_internal_pixel_rect(grid, bounds);
        out_cursor->origin_px = (celg_vec2_f32){bounds_px.x, bounds_px.y};
        out_cursor->pos_px = out_cursor->origin_px;
        out_cursor->cell_w = grid->cell_w;
        out_cursor->cell_h = grid->cell_h;
    }
    return status;
}

celg_status celg_cursor_init_pixels(
    const celg_grid *grid,
    celg_vec2_f32 origin_px,
    celg_rect_f32 bounds_px,
    int32_t line_height,
    celg_wrap_mode wrap_mode,
    celg_cursor *out_cursor
)
{
    if (grid == NULL || out_cursor == NULL || line_height <= 0 || !finite_vec2(origin_px) ||
        !valid_bounds_px(bounds_px) || !celg_internal_valid_wrap_mode(wrap_mode)) {
        return CELG_ERR_INVALID_ARG;
    }
    celg_cursor cursor = {
        .line_height = line_height,
        .wrap_mode = wrap_mode,
        .advance_mode = CELG_LINE_ADVANCE_MAX_HEIGHT,
        .layout_mode = CELG_LAYOUT_PIXEL_CONTINUOUS,
        .origin_px = origin_px,
        .bounds_px = bounds_px,
        .cell_w = grid->cell_w,
        .cell_h = grid->cell_h
    };
    const celg_status status = move_to_px(&cursor, (double)origin_px.x, (double)origin_px.y);
    if (status == CELG_OK) {
        cursor.origin = cursor.pos;
        *out_cursor = cursor;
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

celg_status celg_cursor_set_bounds_px(celg_cursor *cursor, celg_rect_f32 bounds_px)
{
    if (cursor == NULL || !valid_bounds_px(bounds_px)) {
        return CELG_ERR_INVALID_ARG;
    }
    cursor->bounds_px = bounds_px;
    return CELG_OK;
}

celg_status celg_cursor_set_layout_mode(celg_cursor *cursor, celg_layout_mode layout_mode)
{
    if (cursor == NULL || !celg_internal_valid_layout_mode(layout_mode)) {
        return CELG_ERR_INVALID_ARG;
    }
    cursor->layout_mode = layout_mode;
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

/* --- Rows -------------------------------------------------------------------- */

static celg_status newline_cells(celg_cursor *cursor)
{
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

celg_status celg_cursor_set_origin(celg_cursor *cursor, int32_t x, int32_t y)
{
    if (cursor == NULL || !celg_internal_valid_layout_mode(cursor->layout_mode)) {
        return CELG_ERR_INVALID_ARG;
    }
    /* A CELL_SNAP cursor from celg_cursor_init has no cell size and no pixels. */
    const bool in_pixels = cursor->layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS ||
                           !(cursor->cell_w == 0.0f && cursor->cell_h == 0.0f);
    celg_vec2_f32 px = {0.0f, 0.0f};
    if (in_pixels) {
        if (!valid_cell_size(cursor)) {
            return CELG_ERR_INVALID_ARG;
        }
        px.x = row_to_float_ceil((double)x * (double)cursor->cell_w);
        px.y = row_to_float_ceil((double)y * (double)cursor->cell_h);
        /* Large coordinates exceed float precision: the stored position must
           still map back to the requested cell. */
        celg_cell_pos back = {0, 0};
        if (!finite_vec2(px) || cell_at(px.x, cursor->cell_w, &back.x) != CELG_OK ||
            cell_at(px.y, cursor->cell_h, &back.y) != CELG_OK || back.x != x || back.y != y) {
            return CELG_ERR_OUT_OF_BOUNDS;
        }
        cursor->origin_px = px;
        cursor->pos_px = px;
    }
    cursor->origin = (celg_cell_pos){x, y};
    cursor->pos = cursor->origin;
    cursor->current_line_height = 0;
    cursor->current_line_height_px = 0.0f;
    return CELG_OK;
}

/* Finds the first row boundary at or below pos_px.y + step. A position that was
   itself stored by row_to_float_ceil stands for the exact boundary; otherwise
   its rounding error would push the result down by a row. */
static celg_status next_snapped_row(const celg_cursor *cursor, double step, int32_t *out_row)
{
    const double cell_h = (double)cursor->cell_h;
    const double boundary = floor((double)cursor->pos_px.y / cell_h) * cell_h;
    const double y = row_to_float_ceil(boundary) == cursor->pos_px.y
        ? boundary : (double)cursor->pos_px.y;
    const double row = ceil((y + step) / cell_h);

    if (!(row >= (double)INT32_MIN && row <= (double)INT32_MAX)) {
        return CELG_ERR_OUT_OF_BOUNDS;
    }
    *out_row = (int32_t)row;
    return CELG_OK;
}

static celg_status newline_pixels(celg_cursor *cursor)
{
    if (!valid_cell_size(cursor)) {
        return CELG_ERR_INVALID_ARG;
    }
    const double cell_h = (double)cursor->cell_h;
    double step = (double)cursor->line_height * cell_h;
    if (cursor->advance_mode != CELG_LINE_ADVANCE_FIXED &&
        (double)cursor->current_line_height_px > step) {
        step = (double)cursor->current_line_height_px;
    }
    const bool snap = cursor->advance_mode == CELG_LINE_ADVANCE_CELL_ROW_SNAP;
    double y = (double)cursor->pos_px.y + step;
    int32_t row = 0;
    celg_status status = CELG_OK;
    if (snap) {
        status = next_snapped_row(cursor, step, &row);
        y = (double)row_to_float_ceil((double)row * cell_h);
    }
    if (status == CELG_OK) {
        status = move_to_px(cursor, (double)cursor->origin_px.x, y);
    }
    if (status == CELG_OK) {
        if (snap) {
            cursor->pos.y = row; /* Even where floats are coarser than rows. */
        }
        cursor->current_line_height_px = 0.0f;
    }
    return status;
}

celg_status celg_cursor_newline(celg_cursor *cursor)
{
    if (cursor == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    return cursor->layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS
        ? newline_pixels(cursor) : newline_cells(cursor);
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

/* The same in pixels, where bounds_px takes precedence. */
static celg_status wrap_edge_px(
    const celg_grid *grid,
    const celg_cursor *cursor,
    celg_group_id group,
    double *out_right
)
{
    int64_t right = 0;

    if (cursor->bounds_px.w > 0.0f) {
        *out_right = (double)cursor->bounds_px.x + (double)cursor->bounds_px.w;
        return CELG_OK;
    }
    const celg_status status = wrap_edge(grid, cursor, group, &right);
    *out_right = (double)right * (double)grid->cell_w;
    return status;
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
    if (grid == NULL || cursor == NULL || desc == NULL ||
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
            status = newline_cells(&next);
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
        /* A successful grow ends the lifetime of the old pointer value. */
        const bool first_growth = list->items == NULL;
        celg_span *grown = celg_internal_grow(
            &grid->allocator, list->items, &list->capacity, sizeof *list->items);
        if (grown == NULL) {
            return CELG_ERR_OUT_OF_MEMORY;
        }
        if (first_growth) {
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

/* The largest float offer for an exact remaining width; may be rounded up. */
static float offered_width(double exact_width)
{
    return exact_width < (double)FLT_MAX ? (float)exact_width : FLT_MAX;
}

/* Both functions below split the elements of desc into spans, moving the cursor
   along. They terminate because every newline leads to the row start, where
   each round either places at least one element or fails. */
static celg_status layout_cells(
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
                status = newline_cells(cursor);
                continue;
            }
            free_cols = right - cursor->pos.x;
            exact_width = (double)free_cols * (double)grid->cell_w;
            available = offered_width(exact_width);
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
            status = mid_row(cursor) ? newline_cells(cursor) : CELG_ERR_OUT_OF_BOUNDS;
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
                status = newline_cells(cursor);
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
            status = newline_cells(cursor);
        }
    }
    return status;
}

static celg_status layout_pixels(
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
    double right = 0.0;
    celg_status status = wrap ? wrap_edge_px(grid, cursor, desc->group, &right) : CELG_OK;

    while (status == CELG_OK && remaining > 0u) {
        const bool row_started = cursor->pos_px.x > cursor->origin_px.x;
        float available = INFINITY;
        if (wrap) {
            const double free_width = right - (double)cursor->pos_px.x;
            if (free_width <= 0.0) {
                if ((double)cursor->origin_px.x >= right) {
                    return CELG_ERR_OUT_OF_BOUNDS; /* No row has any room. */
                }
                status = newline_pixels(cursor);
                continue;
            }
            available = offered_width(free_width);
        }

        celg_measure_result result = {0};
        status = measure(desc->user_data, desc->user_data_size, offset, remaining, available,
                         &result, measure_ctx);
        if (status != CELG_OK) {
            return status;
        }
        if (!valid_extent(result.width_px) || !valid_extent(result.height_px) ||
            !valid_extent(result.advance_x_px) || result.elem_count > remaining) {
            return CELG_ERR_INVALID_ARG;
        }
        if (result.elem_count == 0u) {
            status = row_started ? newline_pixels(cursor) : CELG_ERR_OUT_OF_BOUNDS;
            continue;
        }
        /* A run that fits into the offer stays, even if the offer was rounded up
           or if only its trailing advance crosses the edge. */
        if (row_started && result.width_px > available) {
            status = newline_pixels(cursor);
            continue;
        }

        /* The cells are computed when the chunk is created. */
        const celg_span span = {
            .pixel_rect = {
                cursor->pos_px.x, cursor->pos_px.y, result.width_px, result.height_px},
            .elem_offset = offset,
            .elem_length = result.elem_count
        };
        const float advance_x =
            result.advance_x_px > 0.0f ? result.advance_x_px : result.width_px;
        status = move_to_px(
            cursor, (double)cursor->pos_px.x + (double)advance_x, (double)cursor->pos_px.y);
        if (status == CELG_OK) {
            status = append_span(grid, spans, span);
        }
        if (result.height_px > cursor->current_line_height_px) {
            cursor->current_line_height_px = result.height_px;
        }
        offset += result.elem_count;
        remaining -= result.elem_count;
        if (status == CELG_OK && wrap && remaining > 0u) {
            status = newline_pixels(cursor);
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
    const bool in_pixels = cursor->layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS;
    if (in_pixels && !valid_settings_px(cursor)) {
        return CELG_ERR_INVALID_ARG;
    }
    if (!celg_group_id_is_none(desc->group) && celg_internal_group(grid, desc->group) == NULL) {
        return CELG_ERR_INVALID_HANDLE;
    }

    celg_cursor next = *cursor;
    span_list spans = {0};
    if (in_pixels) {
        /* The cursor may be uninitialized in this respect, or older than a
           resize of the grid. */
        next.cell_w = grid->cell_w;
        next.cell_h = grid->cell_h;
    }
    celg_status status = (in_pixels ? layout_pixels : layout_cells)(
        grid, &next, desc, measure, measure_ctx, &spans);
    if (status == CELG_OK) {
        status = (in_pixels ? celg_chunk_create_pixel_spans : celg_chunk_create_spans)(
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
