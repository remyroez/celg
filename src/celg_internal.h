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
} celg_group_slot;

typedef struct celg_chunk_slot {
    uint32_t generation;
    uint32_t next_free;
    bool alive;
    bool visible;
    bool interactive;
    bool seq_compacted; /* Scratch for celg_internal_next_seq. */
    celg_group_id group;
    celg_span span;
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
    uint64_t chunk_seq;
    uint32_t chunk_index;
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

/* Releases a live chunk slot, including its user data. */
void celg_internal_release_chunk(celg_grid *grid, uint32_t index);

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

/* Visible, interactive, and not inside a hidden group. */
bool celg_internal_chunk_hittable(const celg_grid *grid, const celg_chunk_slot *chunk);

/* True if the chunk / opaque background at this slot is a hit candidate for an
   in-grid cell. */
bool celg_internal_chunk_covers(const celg_grid *grid, uint32_t index, int32_t x, int32_t y);
bool celg_internal_group_covers(const celg_grid *grid, uint32_t index, int32_t x, int32_t y);

celg_hit_key celg_internal_chunk_key(const celg_grid *grid, uint32_t index);
celg_hit_key celg_internal_group_key(const celg_grid *grid, uint32_t index);

/* True if a has strictly higher priority than b. */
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
