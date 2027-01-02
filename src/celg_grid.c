#include "celg_internal.h"

#include <math.h>
#include <stdlib.h>

enum { CELG_INITIAL_CAPACITY = 16 };

/* One below UINT32_MAX, so that 1-based inclusive uint32_t scans terminate.
   Not an enumerator: ISO C11 limits those to the range of int. */
#define CELG_MAX_SLOTS (UINT32_MAX - 1u)

/* --- Status --------------------------------------------------------------- */

/* A switch, not a table of pointers: a table would need relocations in PIC
   builds and end up in writable storage. */
const char *celg_status_name(celg_status status)
{
    switch (status) {
    case CELG_OK:
        return "CELG_OK";
    case CELG_ERR_INVALID_ARG:
        return "CELG_ERR_INVALID_ARG";
    case CELG_ERR_INVALID_HANDLE:
        return "CELG_ERR_INVALID_HANDLE";
    case CELG_ERR_OUT_OF_MEMORY:
        return "CELG_ERR_OUT_OF_MEMORY";
    case CELG_ERR_OUT_OF_BOUNDS:
        return "CELG_ERR_OUT_OF_BOUNDS";
    case CELG_ERR_UNSUPPORTED:
        return "CELG_ERR_UNSUPPORTED";
    case CELG_ERR_BUFFER_TOO_SMALL:
        return "CELG_ERR_BUFFER_TOO_SMALL";
    }
    return "CELG_STATUS_UNKNOWN";
}

/* --- Memory --------------------------------------------------------------- */

static void *default_alloc(size_t size, void *user_ctx)
{
    (void)user_ctx;
    return malloc(size);
}

static void *default_realloc(void *ptr, size_t old_size, size_t new_size, void *user_ctx)
{
    (void)old_size;
    (void)user_ctx;
    return realloc(ptr, new_size);
}

static void default_free(void *ptr, size_t size, void *user_ctx)
{
    (void)size;
    (void)user_ctx;
    free(ptr);
}

static bool resolve_allocator(const celg_allocator *in, celg_allocator *out)
{
    const bool has_alloc = in->alloc != NULL;
    const bool has_realloc = in->realloc != NULL;
    const bool has_free = in->free != NULL;

    if (has_alloc != has_realloc || has_alloc != has_free) {
        return false;
    }
    if (has_alloc) {
        *out = *in;
    } else {
        *out = (celg_allocator){default_alloc, default_realloc, default_free, NULL};
    }
    return true;
}

void *celg_internal_grow(
    const celg_allocator *allocator,
    void *items,
    uint32_t *capacity,
    size_t item_size
)
{
    const uint32_t old_capacity = *capacity;
    uint32_t new_capacity = CELG_INITIAL_CAPACITY;

    if (old_capacity >= CELG_MAX_SLOTS) {
        return NULL;
    }
    if (old_capacity != 0u) {
        new_capacity =
            old_capacity > CELG_MAX_SLOTS / 2u ? CELG_MAX_SLOTS : old_capacity * 2u;
    }
    if (new_capacity > SIZE_MAX / item_size) {
        return NULL;
    }

    const size_t new_size = (size_t)new_capacity * item_size;
    void *grown = old_capacity == 0u
        ? allocator->alloc(new_size, allocator->user_ctx)
        : allocator->realloc(
              items, (size_t)old_capacity * item_size, new_size, allocator->user_ctx);
    if (grown != NULL) {
        *capacity = new_capacity;
    }
    return grown;
}

/* --- Ordering ------------------------------------------------------------- */

/* Renumbers live order_seq values to 1..N in place. Quadratic, but runs only
   once per 2^64 issues and cannot fail. Equal values are ordered groups first,
   then by slot index. */
static void compact_seqs(celg_grid *grid)
{
    uint64_t next = 1u;

    for (;;) {
        uint64_t *seq = NULL;
        bool *done = NULL;
        for (uint32_t i = 0u; i < grid->group_used; ++i) {
            celg_group_slot *group = &grid->groups[i];
            if (group->alive && !group->seq_compacted &&
                (seq == NULL || group->order_seq < *seq)) {
                seq = &group->order_seq;
                done = &group->seq_compacted;
            }
        }
        for (uint32_t i = 0u; i < grid->chunk_used; ++i) {
            celg_chunk_slot *chunk = &grid->chunks[i];
            if (chunk->alive && !chunk->seq_compacted &&
                (seq == NULL || chunk->order_seq < *seq)) {
                seq = &chunk->order_seq;
                done = &chunk->seq_compacted;
            }
        }
        if (seq == NULL) {
            break;
        }
        *seq = next++;
        *done = true;
    }

    for (uint32_t i = 0u; i < grid->group_used; ++i) {
        grid->groups[i].seq_compacted = false;
    }
    for (uint32_t i = 0u; i < grid->chunk_used; ++i) {
        grid->chunks[i].seq_compacted = false;
    }
    grid->next_seq = next;
}

uint64_t celg_internal_next_seq(celg_grid *grid)
{
    if (grid->next_seq == 0u) {
        compact_seqs(grid);
    }
    return grid->next_seq++;
}

/* --- Geometry ------------------------------------------------------------- */

celg_rect_f32 celg_internal_pixel_rect(const celg_grid *grid, celg_rect_i32 rect)
{
    celg_rect_f32 out = {
        (float)rect.x * grid->cell_w,
        (float)rect.y * grid->cell_h,
        (float)rect.w * grid->cell_w,
        (float)rect.h * grid->cell_h
    };
    return out;
}

celg_rect_i32 celg_internal_effective_bounds(const celg_grid *grid, celg_rect_i32 bounds)
{
    if (bounds.w == 0 && bounds.h == 0) {
        bounds = (celg_rect_i32){0, 0, grid->cols, grid->rows};
    }
    return bounds;
}

bool celg_internal_clip_to_grid(const celg_grid *grid, celg_rect_i32 rect, celg_rect_i32 *out_rect)
{
    const int64_t right = (int64_t)rect.x + rect.w;
    const int64_t bottom = (int64_t)rect.y + rect.h;
    const int64_t x0 = rect.x > 0 ? rect.x : 0;
    const int64_t y0 = rect.y > 0 ? rect.y : 0;
    const int64_t x1 = right < grid->cols ? right : grid->cols;
    const int64_t y1 = bottom < grid->rows ? bottom : grid->rows;

    if (x0 >= x1 || y0 >= y1) {
        return false;
    }
    *out_rect = (celg_rect_i32){
        (int32_t)x0, (int32_t)y0, (int32_t)(x1 - x0), (int32_t)(y1 - y0)
    };
    return true;
}

/* --- Grid ----------------------------------------------------------------- */

static bool valid_dimensions(int32_t cols, int32_t rows, float cell_w, float cell_h)
{
    return cols > 0 && rows > 0 &&
           isfinite(cell_w) && cell_w > 0.0f &&
           isfinite(cell_h) && cell_h > 0.0f;
}

static bool valid_policy(celg_overlap_policy policy)
{
    return policy == CELG_OVERLAP_LATER_WINS || policy == CELG_OVERLAP_EARLIER_WINS;
}

celg_grid_config celg_grid_config_default(void)
{
    celg_grid_config config = {
        .cols = 80,
        .rows = 24,
        .cell_w = 16.0f,
        .cell_h = 16.0f,
        .overlap_policy = CELG_OVERLAP_LATER_WINS,
        .allocator = {NULL, NULL, NULL, NULL}
    };
    return config;
}

celg_status celg_grid_create(const celg_grid_config *config, celg_grid **out_grid)
{
    celg_allocator allocator;

    if (out_grid == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    *out_grid = NULL;
    if (config == NULL ||
        !valid_dimensions(config->cols, config->rows, config->cell_w, config->cell_h) ||
        !valid_policy(config->overlap_policy) ||
        !resolve_allocator(&config->allocator, &allocator)) {
        return CELG_ERR_INVALID_ARG;
    }

    celg_grid *grid = allocator.alloc(sizeof *grid, allocator.user_ctx);
    if (grid == NULL) {
        return CELG_ERR_OUT_OF_MEMORY;
    }
    *grid = (celg_grid){
        .cols = config->cols,
        .rows = config->rows,
        .cell_w = config->cell_w,
        .cell_h = config->cell_h,
        .overlap_policy = config->overlap_policy,
        .allocator = allocator,
        .next_seq = 1u
    };
    *out_grid = grid;
    return CELG_OK;
}

void celg_grid_destroy(celg_grid *grid)
{
    if (grid == NULL) {
        return;
    }
    celg_grid_clear(grid);

    /* The grid itself lives in this allocator, so copy it out first. */
    const celg_allocator allocator = grid->allocator;
    if (grid->chunks != NULL) {
        allocator.free(
            grid->chunks, (size_t)grid->chunk_capacity * sizeof *grid->chunks, allocator.user_ctx);
    }
    if (grid->groups != NULL) {
        allocator.free(
            grid->groups, (size_t)grid->group_capacity * sizeof *grid->groups, allocator.user_ctx);
    }
    allocator.free(grid, sizeof *grid, allocator.user_ctx);
}

void celg_grid_clear(celg_grid *grid)
{
    if (grid == NULL) {
        return;
    }
    /* Chunks first, so each group is already empty when it is destroyed. Going
       backwards makes the lowest indices the first to be reused. Destroying the
       modal group also resets grid->modal_group. */
    for (uint32_t i = grid->chunk_used; i > 0u; --i) {
        if (grid->chunks[i - 1u].alive) {
            celg_internal_release_chunk(grid, i);
        }
    }
    for (uint32_t i = grid->group_used; i > 0u; --i) {
        if (grid->groups[i - 1u].alive) {
            (void)celg_group_destroy(grid, celg_internal_group_id(grid, i));
        }
    }
}

celg_status celg_grid_resize(
    celg_grid *grid,
    int32_t cols,
    int32_t rows,
    float cell_w,
    float cell_h
)
{
    if (grid == NULL || !valid_dimensions(cols, rows, cell_w, cell_h)) {
        return CELG_ERR_INVALID_ARG;
    }
    /* Check every chunk before changing anything. */
    for (uint32_t i = 0u; i < grid->chunk_used; ++i) {
        const celg_chunk_slot *chunk = &grid->chunks[i];
        celg_rect_i32 bounds;
        if (chunk->alive && chunk->layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS) {
            const celg_status status =
                celg_internal_chunk_bounds(chunk, cell_w, cell_h, &bounds);
            if (status != CELG_OK) {
                return status;
            }
        }
    }
    grid->cols = cols;
    grid->rows = rows;
    grid->cell_w = cell_w;
    grid->cell_h = cell_h;
    for (uint32_t i = 0u; i < grid->chunk_used; ++i) {
        if (grid->chunks[i].alive) {
            celg_internal_update_rects(grid, &grid->chunks[i]);
        }
    }
    return CELG_OK;
}

celg_status celg_grid_get_metrics(const celg_grid *grid, celg_grid_metrics *out_metrics)
{
    if (grid == NULL || out_metrics == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    *out_metrics = (celg_grid_metrics){
        .cols = grid->cols,
        .rows = grid->rows,
        .cell_w = grid->cell_w,
        .cell_h = grid->cell_h,
        .total_width_px = (float)grid->cols * grid->cell_w,
        .total_height_px = (float)grid->rows * grid->cell_h
    };
    return CELG_OK;
}

celg_status celg_grid_set_overlap_policy(celg_grid *grid, celg_overlap_policy policy)
{
    if (grid == NULL || !valid_policy(policy)) {
        return CELG_ERR_INVALID_ARG;
    }
    grid->overlap_policy = policy;
    return CELG_OK;
}

celg_status celg_grid_get_overlap_policy(const celg_grid *grid, celg_overlap_policy *out_policy)
{
    if (grid == NULL || out_policy == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    *out_policy = grid->overlap_policy;
    return CELG_OK;
}

celg_status celg_grid_set_modal_group(celg_grid *grid, celg_group_id group)
{
    if (grid == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    if (celg_group_id_is_none(group)) {
        group = CELG_GROUP_NONE; /* Drop a stray generation. */
    } else if (celg_internal_group(grid, group) == NULL) {
        return CELG_ERR_INVALID_HANDLE;
    }
    grid->modal_group = group;
    return CELG_OK;
}

celg_status celg_grid_get_modal_group(const celg_grid *grid, celg_group_id *out_group)
{
    if (grid == NULL || out_group == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    *out_group = grid->modal_group;
    return CELG_OK;
}
