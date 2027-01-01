#include "celg_internal.h"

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
    cursor->origin = (celg_cell_pos){origin_x, origin_y};
    cursor->pos = cursor->origin;
    cursor->line_height = line_height;
    return CELG_OK;
}

celg_status celg_cursor_newline(celg_cursor *cursor)
{
    if (cursor == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    /* The struct is public, so line_height may have been set to anything. */
    const int64_t y = (int64_t)cursor->pos.y + cursor->line_height;
    if (y > INT32_MAX || y < INT32_MIN) {
        return CELG_ERR_OUT_OF_BOUNDS;
    }
    cursor->pos.x = cursor->origin.x;
    cursor->pos.y = (int32_t)y;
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
        cell_w <= 0 || cell_h <= 0) {
        return CELG_ERR_INVALID_ARG;
    }
    const int64_t next_x = (int64_t)cursor->pos.x + cell_w;
    if (next_x > INT32_MAX) {
        return CELG_ERR_OUT_OF_BOUNDS;
    }

    celg_chunk_desc placed = *desc;
    placed.cell_rect = (celg_rect_i32){cursor->pos.x, cursor->pos.y, cell_w, cell_h};
    const celg_status status = celg_chunk_create(grid, &placed, out_id);
    if (status == CELG_OK) {
        cursor->pos.x = (int32_t)next_x;
    }
    return status;
}
