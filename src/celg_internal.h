/* Private definitions shared by the celg core translation units. */
#ifndef CELG_INTERNAL_H
#define CELG_INTERNAL_H

#include <celg/celg.h>

/* Slots are addressed by 1-based index. A slot keeps its generation for the
   lifetime of the grid, so slot arrays only ever grow. */
typedef struct celg_group_slot {
    uint32_t generation;
    uint32_t next_free; /* 1-based; 0 ends the free list. Dead slots only. */
    bool alive;
    bool visible;
    bool opaque;
    bool seq_compacted; /* Scratch for celg_internal_next_seq. */
    int32_t layer;
    celg_rect_i32 bounds;
    celg_layout_mode layout_mode;
    celg_wrap_mode wrap_mode;
    uint64_t order_seq;
    uint64_t tag;
    size_t chunk_count;
    celg_group_overlap_policy overlap_policy;
} celg_group_slot;

typedef struct celg_chunk_slot {
    uint32_t generation;
    uint32_t next_free;
    bool alive;
    bool visible;
    bool interactive;
    bool seq_compacted; /* Scratch for celg_internal_next_seq. */
    celg_group_id group;
    celg_layout_mode layout_mode; /* Tells which span rectangle is derived. */
    int32_t z_order;
    celg_rect_i32 bounds; /* Bounding box of the cells of all spans. */
    celg_span span;       /* The only span, when span_count == 1. */
    celg_span *spans;     /* Array of span_count spans, or NULL if there is one. */
    size_t span_count;
    uint64_t order_seq;
    uint64_t tag;
    void *user_data;
    size_t user_data_size;
} celg_chunk_slot;

struct celg_grid {
    int32_t cols;
    int32_t rows;
    float cell_w;
    float cell_h;
    celg_overlap_policy overlap_policy;
    celg_group_id modal_group; /* NONE or live. */
    celg_allocator allocator; /* Resolved: functions are never NULL. */

    /* Shared by groups and chunks: ungrouped chunks are ordered against
       groups by this sequence. */
    uint64_t next_seq;

    celg_group_slot *groups;
    uint32_t group_capacity;
    uint32_t group_used; /* High-water mark of slots ever issued. */
    uint32_t group_free;
    size_t group_count;

    celg_chunk_slot *chunks;
    uint32_t chunk_capacity;
    uint32_t chunk_used;
    uint32_t chunk_free;
    size_t chunk_count;
};

/* Hit priority of one candidate, most significant member first. */
typedef struct celg_hit_key {
    int32_t layer;
    uint64_t container_seq;
    celg_hit_kind kind;
    int32_t z_order;
    uint64_t chunk_seq;
    uint32_t chunk_index;
    size_t span_index;
    /* Not compared: orders chunk_seq and span_index. Equal for all members of a
       container, and only consulted among those. */
    celg_overlap_policy inner_policy;
} celg_hit_key;

/* --- Memory (celg_grid.c) ------------------------------------------------ */

/* Grows a slot array through the allocator. Returns NULL and leaves everything
   untouched on overflow or allocation failure. */
void *celg_internal_grow(
    const celg_allocator *allocator,
    void *items,
    uint32_t *capacity,
    size_t item_size
);

/* --- Ordering (celg_grid.c) ---------------------------------------------- */

/* Issues the next order_seq. After UINT64_MAX has been issued, first renumbers
   all live groups and chunks to 1..N, keeping their relative order. Never
   allocates. Every slot below group_used / chunk_used must be initialized, so
   call this before claiming a new slot. */
uint64_t celg_internal_next_seq(celg_grid *grid);

/* --- Handles ------------------------------------------------------------- */

static inline uint32_t celg_internal_next_generation(uint32_t generation)
{
    return generation == UINT32_MAX ? 1u : generation + 1u;
}

static inline celg_group_slot *celg_internal_group(const celg_grid *grid, celg_group_id id)
{
    if (id.index == 0u || id.index > grid->group_used) {
        return NULL;
    }
    celg_group_slot *slot = &grid->groups[id.index - 1u];
    return slot->alive && slot->generation == id.generation ? slot : NULL;
}

static inline celg_chunk_slot *celg_internal_chunk(const celg_grid *grid, celg_chunk_id id)
{
    if (id.index == 0u || id.index > grid->chunk_used) {
        return NULL;
    }
    celg_chunk_slot *slot = &grid->chunks[id.index - 1u];
    return slot->alive && slot->generation == id.generation ? slot : NULL;
}

static inline celg_chunk_id celg_internal_chunk_id(const celg_grid *grid, uint32_t index)
{
    celg_chunk_id id = {index, grid->chunks[index - 1u].generation};
    return id;
}

static inline celg_group_id celg_internal_group_id(const celg_grid *grid, uint32_t index)
{
    celg_group_id id = {index, grid->groups[index - 1u].generation};
    return id;
}

/* --- Chunks (celg_chunk.c) ------------------------------------------------ */

static inline const celg_span *celg_internal_spans(const celg_chunk_slot *chunk)
{
    return chunk->spans != NULL ? chunk->spans : &chunk->span;
}

/* Computes the cell bounding box that the chunk would have with the given cell
   size. CELG_ERR_OUT_OF_BOUNDS if it cannot be represented. */
celg_status celg_internal_chunk_bounds(
    const celg_chunk_slot *chunk,
    float cell_w,
    float cell_h,
    celg_rect_i32 *out_bounds
);

/* Recomputes everything derived from the cell size: the pixel rectangles of
   CELL_SNAP chunks; the cell rectangles and bounds of PIXEL_CONTINUOUS ones,
   for which celg_internal_chunk_bounds must succeed. */
void celg_internal_update_rects(const celg_grid *grid, celg_chunk_slot *chunk);

/* Releases a live chunk slot, including its spans and user data. */
void celg_internal_release_chunk(celg_grid *grid, uint32_t index);

/* Converts a finite, non-negative pixel extent to the number of cells that
   cover it, at least 1. CELG_ERR_OUT_OF_BOUNDS beyond INT32_MAX. */
celg_status celg_internal_pixels_to_cells(float pixels, float cell_size, int32_t *out_cells);

/* --- Validation ---------------------------------------------------------- */

static inline bool celg_internal_valid_bounds(celg_rect_i32 bounds)
{
    return (bounds.w == 0 && bounds.h == 0) || (bounds.w > 0 && bounds.h > 0);
}

static inline bool celg_internal_valid_layout_mode(celg_layout_mode mode)
{
    return mode == CELG_LAYOUT_CELL_SNAP || mode == CELG_LAYOUT_PIXEL_CONTINUOUS;
}

static inline bool celg_internal_valid_wrap_mode(celg_wrap_mode mode)
{
    return mode == CELG_WRAP_NONE || mode == CELG_WRAP_CELL;
}

static inline bool celg_internal_valid_user_data(const void *user_data, size_t size)
{
    return size == 0u || user_data != NULL;
}

/* --- Geometry ------------------------------------------------------------ */

static inline bool celg_internal_rect_contains(celg_rect_i32 rect, int64_t x, int64_t y)
{
    return x >= rect.x && x < (int64_t)rect.x + rect.w &&
           y >= rect.y && y < (int64_t)rect.y + rect.h;
}

static inline bool celg_internal_in_grid(const celg_grid *grid, int32_t x, int32_t y)
{
    return x >= 0 && x < grid->cols && y >= 0 && y < grid->rows;
}

celg_rect_f32 celg_internal_pixel_rect(const celg_grid *grid, celg_rect_i32 rect);

/* Resolves {.., w = 0, h = 0} to the whole grid. */
celg_rect_i32 celg_internal_effective_bounds(const celg_grid *grid, celg_rect_i32 bounds);

/* Intersects with [0, cols) x [0, rows). Returns false when empty. */
bool celg_internal_clip_to_grid(const celg_grid *grid, celg_rect_i32 rect, celg_rect_i32 *out_rect);

/* --- Hit candidates (celg_hit.c) ----------------------------------------- */

/* Visible, interactive, not inside a hidden group and not blocked by the modal
   group. */
bool celg_internal_chunk_hittable(const celg_grid *grid, const celg_chunk_slot *chunk);

/* True if the chunk / opaque background at this slot is a hit candidate for an
   in-grid cell. For chunks, *out_span is the top span on that cell. */
bool celg_internal_chunk_covers(
    const celg_grid *grid,
    uint32_t index,
    int32_t x,
    int32_t y,
    size_t *out_span
);
bool celg_internal_group_covers(const celg_grid *grid, uint32_t index, int32_t x, int32_t y);

/* The chunk key has span_index 0: spans do not affect the order of chunks. */
celg_hit_key celg_internal_chunk_key(const celg_grid *grid, uint32_t index);
celg_hit_key celg_internal_group_key(const celg_grid *grid, uint32_t index);

/* True if a has strictly higher priority than b. `policy` is that of the grid. */
bool celg_internal_key_precedes(celg_overlap_policy policy, celg_hit_key a, celg_hit_key b);

/* --- Array getters ------------------------------------------------------- */

static inline celg_status celg_internal_array_status(
    const void *out,
    size_t capacity,
    size_t total,
    size_t *out_total
)
{
    if (out_total != NULL) {
        *out_total = total;
    }
    return out != NULL && capacity < total ? CELG_ERR_BUFFER_TOO_SMALL : CELG_OK;
}

#endif
