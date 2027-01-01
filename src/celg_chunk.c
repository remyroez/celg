#include "celg_internal.h"

#include <math.h>
#include <string.h>

static bool valid_cell_rect(celg_rect_i32 rect)
{
    return rect.w > 0 && rect.h > 0;
}

static bool valid_user_data(const void *user_data, size_t size)
{
    return size == 0u || user_data != NULL;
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
        .tag = 0u
    };
    return desc;
}

celg_status celg_chunk_create(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    celg_chunk_id *out_id
)
{
    if (out_id != NULL) {
        *out_id = CELG_CHUNK_NONE;
    }
    if (grid == NULL || desc == NULL || !valid_cell_rect(desc->cell_rect) ||
        !valid_user_data(desc->user_data, desc->user_data_size)) {
        return CELG_ERR_INVALID_ARG;
    }

    celg_group_slot *group = NULL;
    if (!celg_group_id_is_none(desc->group)) {
        group = celg_internal_group(grid, desc->group);
        if (group == NULL) {
            return CELG_ERR_INVALID_HANDLE;
        }
    }

    /* Acquire everything that can fail before touching observable state. */
    if (grid->chunk_free == 0u && grid->chunk_used == grid->chunk_capacity) {
        celg_chunk_slot *grown = celg_internal_grow(
            &grid->allocator, grid->chunks, &grid->chunk_capacity, sizeof *grid->chunks);
        if (grown == NULL) {
            return CELG_ERR_OUT_OF_MEMORY;
        }
        grid->chunks = grown;
    }
    void *user_data = NULL;
    const celg_status status =
        copy_user_data(grid, desc->user_data, desc->user_data_size, &user_data);
    if (status != CELG_OK) {
        return status;
    }

    const uint64_t order_seq = celg_internal_next_seq(grid);
    uint32_t index = grid->chunk_free;
    uint32_t generation = 1u;
    if (index != 0u) {
        generation = grid->chunks[index - 1u].generation;
        grid->chunk_free = grid->chunks[index - 1u].next_free;
    } else {
        index = ++grid->chunk_used;
    }

    grid->chunks[index - 1u] = (celg_chunk_slot){
        .generation = generation,
        .alive = true,
        .visible = desc->visible,
        .interactive = desc->interactive,
        .group = group != NULL ? desc->group : CELG_GROUP_NONE,
        .span = {
            .cell_rect = desc->cell_rect,
            .pixel_rect = celg_internal_pixel_rect(grid, desc->cell_rect),
            .elem_offset = desc->elem_offset,
            .elem_length = desc->elem_length
        },
        .order_seq = order_seq,
        .tag = desc->tag,
        .user_data = user_data,
        .user_data_size = desc->user_data_size
    };
    ++grid->chunk_count;
    if (group != NULL) {
        ++group->chunk_count;
    }
    if (out_id != NULL) {
        *out_id = celg_internal_chunk_id(grid, index);
    }
    return CELG_OK;
}

/* Converts a pixel extent to a cell count, rounding up to at least 1. */
static celg_status pixels_to_cells(float pixels, float cell_size, int32_t *out_cells)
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
    celg_status status = pixels_to_cells(width_px, grid->cell_w, &sized.cell_rect.w);
    if (status == CELG_OK) {
        status = pixels_to_cells(height_px, grid->cell_h, &sized.cell_rect.h);
    }
    return status == CELG_OK ? celg_chunk_create(grid, &sized, out_id) : status;
}

void celg_internal_release_chunk(celg_grid *grid, uint32_t index)
{
    celg_chunk_slot *chunk = &grid->chunks[index - 1u];
    celg_group_slot *group = celg_internal_group(grid, chunk->group);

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
        .cell_rect = chunk->span.cell_rect,
        .pixel_rect = chunk->span.pixel_rect,
        .span_count = 1u,
        .user_data_size = chunk->user_data_size,
        .visible = chunk->visible,
        .interactive = chunk->interactive,
        .order_seq = chunk->order_seq,
        .tag = chunk->tag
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
    if (capacity > 0u) {
        out_spans[0] = chunk->span;
    }
    return celg_internal_array_status(out_spans, capacity, 1u, out_total);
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

    if (!valid_user_data(user_data, user_data_size)) {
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

celg_status celg_chunk_set_cell_rect(celg_grid *grid, celg_chunk_id id, celg_rect_i32 cell_rect)
{
    celg_chunk_slot *chunk = NULL;
    if (!valid_cell_rect(cell_rect)) {
        return CELG_ERR_INVALID_ARG;
    }
    const celg_status status = find_chunk(grid, id, &chunk);
    if (status == CELG_OK) {
        chunk->span.cell_rect = cell_rect;
        chunk->span.pixel_rect = celg_internal_pixel_rect(grid, cell_rect);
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
