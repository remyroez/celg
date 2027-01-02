/*
 * celg (Cell Grid): renderer-agnostic cell layout and spatial navigation.
 *
 * Phase 1 to 3 public API. The behaviour contract is docs/spec.md.
 *
 * Conventions:
 *  - The origin is the top-left cell, +X is right, +Y is down. Rectangles are
 *    half-open: [x, x + w) x [y, y + h).
 *  - All state lives in celg_grid. Distinct grids are independent; concurrent
 *    read-only calls on one grid are safe, writes need external locking.
 *  - Array getters share one rule: (NULL, 0) only queries the total,
 *    (NULL, >0) is CELG_ERR_INVALID_ARG, and a short buffer receives the first
 *    `capacity` entries and yields CELG_ERR_BUFFER_TOO_SMALL. `out_total` is
 *    optional.
 */
#ifndef CELG_CELG_H
#define CELG_CELG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CELG_VERSION_MAJOR 0
#define CELG_VERSION_MINOR 4
#define CELG_VERSION_PATCH 0

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------------ */
/* Status, handles and basic types                                          */
/* ------------------------------------------------------------------------ */

typedef enum celg_status {
    CELG_OK = 0,
    CELG_ERR_INVALID_ARG = 1,
    CELG_ERR_INVALID_HANDLE = 2,
    CELG_ERR_OUT_OF_MEMORY = 3,
    CELG_ERR_OUT_OF_BOUNDS = 4,
    CELG_ERR_UNSUPPORTED = 5,
    CELG_ERR_BUFFER_TOO_SMALL = 6
} celg_status;

/* The name of the enumerator, such as "CELG_OK", or "CELG_STATUS_UNKNOWN" for
   any other value. Never NULL; the string is static. */
const char *celg_status_name(celg_status status);

/* Generational handles. index == 0 is NONE; live handles have index >= 1 and
   generation >= 1. */
typedef struct celg_group_id {
    uint32_t index;
    uint32_t generation;
} celg_group_id;

typedef struct celg_chunk_id {
    uint32_t index;
    uint32_t generation;
} celg_chunk_id;

#ifdef __cplusplus
#define CELG_GROUP_NONE (celg_group_id{0u, 0u})
#define CELG_CHUNK_NONE (celg_chunk_id{0u, 0u})
#else
#define CELG_GROUP_NONE ((celg_group_id){0u, 0u})
#define CELG_CHUNK_NONE ((celg_chunk_id){0u, 0u})
#endif

static inline bool celg_group_id_is_none(celg_group_id id)
{
    return id.index == 0u;
}

static inline bool celg_group_id_eq(celg_group_id a, celg_group_id b)
{
    return a.index == b.index && a.generation == b.generation;
}

static inline bool celg_chunk_id_is_none(celg_chunk_id id)
{
    return id.index == 0u;
}

static inline bool celg_chunk_id_eq(celg_chunk_id a, celg_chunk_id b)
{
    return a.index == b.index && a.generation == b.generation;
}

typedef struct celg_cell_pos {
    int32_t x;
    int32_t y;
} celg_cell_pos;

typedef struct celg_rect_i32 {
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
} celg_rect_i32;

typedef struct celg_rect_f32 {
    float x;
    float y;
    float w;
    float h;
} celg_rect_f32;

typedef struct celg_vec2_f32 {
    float x;
    float y;
} celg_vec2_f32;

/*
 * All three functions NULL selects malloc/realloc/free (user_ctx is ignored);
 * setting only some of them is an error. Returned memory must be aligned to at
 * least _Alignof(max_align_t). celg never calls realloc with a NULL pointer and
 * always passes the exact current size to realloc and free.
 * No allocator callback may reenter the grid being processed, even through
 * an alias, to read, modify or destroy it. During reallocation or destruction
 * the grid may still refer to freed memory.
 */
typedef struct celg_allocator {
    void *(*alloc)(size_t size, void *user_ctx);
    void *(*realloc)(void *ptr, size_t old_size, size_t new_size, void *user_ctx);
    void (*free)(void *ptr, size_t size, void *user_ctx);
    void *user_ctx;
} celg_allocator;

/* ------------------------------------------------------------------------ */
/* Enumerations shared by Phases 1 to 3                                     */
/* ------------------------------------------------------------------------ */

typedef enum celg_layout_mode {
    CELG_LAYOUT_CELL_SNAP = 0,       /* Placed in cells; pixel rectangles are derived */
    CELG_LAYOUT_PIXEL_CONTINUOUS = 1 /* Placed in pixels; occupied cells are derived */
} celg_layout_mode;

typedef enum celg_wrap_mode {
    CELG_WRAP_NONE = 0,
    CELG_WRAP_CELL = 1 /* Wrap at the right edge, on cell boundaries */
} celg_wrap_mode;

/* How far celg_cursor_newline (and automatic wrapping) moves down. line_height
   counts cells in both layout modes. */
typedef enum celg_line_advance_mode {
    CELG_LINE_ADVANCE_MAX_HEIGHT = 0,   /* Default: at least the tallest item in the row */
    CELG_LINE_ADVANCE_FIXED = 1,        /* Always cursor.line_height */
    CELG_LINE_ADVANCE_CELL_ROW_SNAP = 2 /* MAX_HEIGHT, then down to the next cell row
                                           boundary; same as MAX_HEIGHT in CELL_SNAP */
} celg_line_advance_mode;

typedef enum celg_overlap_policy {
    CELG_OVERLAP_LATER_WINS = 0, /* Default: the later placement wins */
    CELG_OVERLAP_EARLIER_WINS = 1
} celg_overlap_policy;

/* Order among the chunks (and the spans of a chunk) of one group. Groups are
   always ordered against each other by the policy of the grid. */
typedef enum celg_group_overlap_policy {
    CELG_GROUP_OVERLAP_INHERIT = 0, /* Default: the policy of the grid */
    CELG_GROUP_OVERLAP_LATER_WINS = 1,
    CELG_GROUP_OVERLAP_EARLIER_WINS = 2
} celg_group_overlap_policy;

typedef enum celg_dir {
    CELG_DIR_N = 0,
    CELG_DIR_NE = 1,
    CELG_DIR_E = 2,
    CELG_DIR_SE = 3,
    CELG_DIR_S = 4,
    CELG_DIR_SW = 5,
    CELG_DIR_W = 6,
    CELG_DIR_NW = 7
} celg_dir;

typedef enum celg_hit_kind {
    CELG_HIT_NONE = 0,             /* Outside the grid */
    CELG_HIT_EMPTY_CELL = 1,       /* Inside the grid, nothing there */
    CELG_HIT_GROUP_BACKGROUND = 2, /* Uncovered cell of an opaque group */
    CELG_HIT_CHUNK = 3             /* Cell occupied by a chunk */
} celg_hit_kind;

typedef enum celg_nav_scope {
    CELG_NAV_SCOPE_ALL = 0,
    CELG_NAV_SCOPE_GROUP = 1
} celg_nav_scope;

typedef struct celg_measure_result {
    float width_px;
    float height_px;
    float advance_x_px; /* Pen advance; 0 means width_px. Ignored in CELL_SNAP */
    size_t elem_count;  /* Elements that were measured, from elem_offset on */
} celg_measure_result;

/*
 * Measures a run of elements that starts at elem_offset, holds at most
 * elem_count elements and should fit into available_width_px (INFINITY when
 * there is no limit). Reports how many elements the run takes, 0 if not even
 * one fits. *out_result is zeroed beforehand. Any status other than CELG_OK
 * aborts the placement and is passed on to the caller. May update ctx and
 * query the grid through read-only APIs. Never modify or destroy the grid,
 * even through aliases. Keep the cursor, descriptor and input data alive
 * and unchanged throughout measurement.
 */
typedef celg_status (*celg_measure_fn)(
    const void *user_data,
    size_t user_data_size,
    size_t elem_offset,
    size_t elem_count,
    float available_width_px,
    celg_measure_result *out_result,
    void *ctx
);

/* One occupied region of a chunk, and the elements shown there. Depending on
   the layout mode of the chunk, pixel_rect is derived from cell_rect or the
   other way round. */
typedef struct celg_span {
    celg_rect_i32 cell_rect;
    celg_rect_f32 pixel_rect;
    size_t elem_offset;
    size_t elem_length;
} celg_span;

/* ------------------------------------------------------------------------ */
/* Grid                                                                     */
/* ------------------------------------------------------------------------ */

typedef struct celg_grid celg_grid;

typedef struct celg_grid_config {
    int32_t cols;
    int32_t rows;
    float cell_w;
    float cell_h;
    celg_overlap_policy overlap_policy;
    celg_allocator allocator;
} celg_grid_config;

typedef struct celg_grid_metrics {
    int32_t cols;
    int32_t rows;
    float cell_w;
    float cell_h;
    float total_width_px;
    float total_height_px;
} celg_grid_metrics;

/* 80x24 cells of 16x16 px, CELG_OVERLAP_LATER_WINS, standard allocator. */
celg_grid_config celg_grid_config_default(void);

/* On failure *out_grid is set to NULL. */
celg_status celg_grid_create(const celg_grid_config *config, celg_grid **out_grid);
void celg_grid_destroy(celg_grid *grid);

/* Destroys every group and chunk, invalidates every handle issued so far and
   ends the modal state. Dimensions and overlap policy are kept. */
void celg_grid_clear(celg_grid *grid);

/* Keeps all groups and chunks. CELL_SNAP chunks keep their cells,
   PIXEL_CONTINUOUS chunks their pixels; the other rectangle is recomputed. If
   the cells of any chunk would leave the int32_t range, nothing changes and the
   result is CELG_ERR_OUT_OF_BOUNDS. */
celg_status celg_grid_resize(
    celg_grid *grid,
    int32_t cols,
    int32_t rows,
    float cell_w,
    float cell_h
);
celg_status celg_grid_get_metrics(const celg_grid *grid, celg_grid_metrics *out_metrics);
celg_status celg_grid_set_overlap_policy(celg_grid *grid, celg_overlap_policy policy);
celg_status celg_grid_get_overlap_policy(const celg_grid *grid, celg_overlap_policy *out_policy);
/* While the modal group is visible, hit testing and navigation only consider
   that group and anything on a higher layer (ungrouped chunks are on layer 0).
   CELG_GROUP_NONE ends this, and so does destroying the group. */
celg_status celg_grid_set_modal_group(celg_grid *grid, celg_group_id group);
celg_status celg_grid_get_modal_group(const celg_grid *grid, celg_group_id *out_group);

/* ------------------------------------------------------------------------ */
/* Groups                                                                   */
/* ------------------------------------------------------------------------ */

typedef struct celg_group_desc {
    celg_rect_i32 bounds; /* w == 0 && h == 0 means the whole grid */
    int32_t layer;
    bool visible;
    bool opaque;
    celg_layout_mode layout_mode;
    celg_wrap_mode wrap_mode;
    uint64_t tag;
    celg_group_overlap_policy overlap_policy;
} celg_group_desc;

typedef struct celg_group_info {
    celg_group_id id;
    celg_rect_i32 bounds;
    celg_rect_i32 effective_bounds; /* Whole-grid bounds resolved; not clipped */
    int32_t layer;
    bool visible;
    bool opaque;
    celg_layout_mode layout_mode;
    celg_wrap_mode wrap_mode;
    uint64_t order_seq;
    uint64_t tag;
    size_t chunk_count;
    celg_group_overlap_policy overlap_policy;
} celg_group_info;

celg_group_desc celg_group_desc_default(void);

/* out_id is optional; on failure it receives CELG_GROUP_NONE. */
celg_status celg_group_create(
    celg_grid *grid,
    const celg_group_desc *desc,
    celg_group_id *out_id
);
/* Also destroys every chunk in the group. */
celg_status celg_group_destroy(celg_grid *grid, celg_group_id id);
celg_status celg_group_clear_chunks(celg_grid *grid, celg_group_id id);
bool celg_group_is_valid(const celg_grid *grid, celg_group_id id);

celg_status celg_group_get_info(
    const celg_grid *grid,
    celg_group_id id,
    celg_group_info *out_info
);
celg_status celg_group_set_bounds(celg_grid *grid, celg_group_id id, celg_rect_i32 bounds);
celg_status celg_group_set_layer(celg_grid *grid, celg_group_id id, int32_t layer);
celg_status celg_group_set_visible(celg_grid *grid, celg_group_id id, bool visible);
celg_status celg_group_set_opaque(celg_grid *grid, celg_group_id id, bool opaque);
/* The layout and wrap modes affect cursors initialized from the group later on;
   placed chunks stay. */
celg_status celg_group_set_layout_mode(
    celg_grid *grid,
    celg_group_id id,
    celg_layout_mode layout_mode
);
celg_status celg_group_set_wrap_mode(celg_grid *grid, celg_group_id id, celg_wrap_mode wrap_mode);
celg_status celg_group_set_overlap_policy(
    celg_grid *grid,
    celg_group_id id,
    celg_group_overlap_policy policy
);
/* Issues a new order_seq; the layer is unchanged. */
celg_status celg_group_bring_to_front(celg_grid *grid, celg_group_id id);

size_t celg_grid_group_count(const celg_grid *grid);
/* Enumerates in slot order, which is neither creation nor draw order once
   slots are reused; sort by layer and order_seq when order matters, or use
   celg_grid_get_stack. */
celg_status celg_grid_get_groups(
    const celg_grid *grid,
    celg_group_id *out_ids,
    size_t capacity,
    size_t *out_total
);

/* ------------------------------------------------------------------------ */
/* Chunks                                                                   */
/* ------------------------------------------------------------------------ */

/*
 * Which function creates a chunk:
 *   one cell rectangle                  celg_chunk_create
 *   a cell position and a pixel size    celg_chunk_create_from_pixels
 *   several cell rectangles             celg_chunk_create_spans
 *   one / several pixel rectangles      celg_chunk_create_pixel_rect / _pixel_spans
 *   a cell size, placed by a cursor     celg_cursor_put_cells
 *   elements measured and wrapped       celg_cursor_put_measured
 */

typedef struct celg_chunk_desc {
    celg_group_id group;
    celg_rect_i32 cell_rect;
    size_t elem_offset;
    size_t elem_length;
    bool visible;
    bool interactive;
    const void *user_data; /* Copied; may be NULL only when user_data_size == 0 */
    size_t user_data_size;
    uint64_t tag;
    int32_t z_order; /* Higher wins within one group; no effect without a group */
} celg_chunk_desc;

typedef struct celg_chunk_info {
    celg_chunk_id id;
    celg_group_id group;
    celg_rect_i32 cell_rect; /* Bounding boxes of all spans */
    celg_rect_f32 pixel_rect;
    size_t span_count; /* At least 1 */
    size_t user_data_size;
    bool visible;
    bool interactive;
    uint64_t order_seq;
    uint64_t tag;
    int32_t z_order;
    celg_layout_mode layout_mode;
} celg_chunk_info;

celg_chunk_desc celg_chunk_desc_default(void);

/* out_id is optional; on failure it receives CELG_CHUNK_NONE. Chunks may lie
   partly or fully outside the grid. */
celg_status celg_chunk_create(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    celg_chunk_id *out_id
);
/* Rounds the pixel size up to whole cells (at least 1x1). desc->cell_rect.x/y
   is the position; desc->cell_rect.w/h is ignored. */
celg_status celg_chunk_create_from_pixels(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    float width_px,
    float height_px,
    celg_chunk_id *out_id
);
/* Creates a chunk that occupies several regions. The spans are copied; their
   pixel_rect is ignored and computed from cell_rect. desc->cell_rect,
   desc->elem_offset and desc->elem_length are ignored. CELG_ERR_OUT_OF_BOUNDS
   when the bounding box is wider or taller than INT32_MAX cells. */
celg_status celg_chunk_create_spans(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    const celg_span *spans,
    size_t span_count,
    celg_chunk_id *out_id
);
/* The cells touched by a pixel rectangle, at least 1x1. */
celg_status celg_pixel_rect_to_cells(
    const celg_grid *grid,
    celg_rect_f32 pixel_rect,
    celg_rect_i32 *out_cell_rect
);
/* Create CELG_LAYOUT_PIXEL_CONTINUOUS chunks: pixel_rect is kept as given and
   cell_rect is computed from it. desc->cell_rect is ignored, and the other
   rules are those of celg_chunk_create and celg_chunk_create_spans. Rectangles
   may be empty, but then no pixel hits them. */
celg_status celg_chunk_create_pixel_rect(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    celg_rect_f32 pixel_rect,
    celg_chunk_id *out_id
);
celg_status celg_chunk_create_pixel_spans(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    const celg_span *spans,
    size_t span_count,
    celg_chunk_id *out_id
);
celg_status celg_chunk_destroy(celg_grid *grid, celg_chunk_id id);
bool celg_chunk_is_valid(const celg_grid *grid, celg_chunk_id id);

celg_status celg_chunk_get_info(
    const celg_grid *grid,
    celg_chunk_id id,
    celg_chunk_info *out_info
);
celg_status celg_chunk_get_spans(
    const celg_grid *grid,
    celg_chunk_id id,
    celg_span *out_spans,
    size_t capacity,
    size_t *out_total
);

/* The stored copy is aligned to at least _Alignof(max_align_t) and stays valid
   until the chunk is destroyed or its user data is replaced. Returns NULL and
   size 0 when there is no data or the handle is invalid. */
const void *celg_chunk_user_data(
    const celg_grid *grid,
    celg_chunk_id id,
    size_t *out_size
);
void *celg_chunk_user_data_mut(
    celg_grid *grid,
    celg_chunk_id id,
    size_t *out_size
);
/* On failure the existing data is left untouched. */
celg_status celg_chunk_set_user_data(
    celg_grid *grid,
    celg_chunk_id id,
    const void *user_data,
    size_t user_data_size
);

/* Both leave a single span, which keeps the element range of the first one, and
   switch the chunk to CELL_SNAP or PIXEL_CONTINUOUS, respectively. */
celg_status celg_chunk_set_cell_rect(
    celg_grid *grid,
    celg_chunk_id id,
    celg_rect_i32 cell_rect
);
celg_status celg_chunk_set_pixel_rect(
    celg_grid *grid,
    celg_chunk_id id,
    celg_rect_f32 pixel_rect
);
celg_status celg_chunk_set_z_order(celg_grid *grid, celg_chunk_id id, int32_t z_order);
celg_status celg_chunk_set_visible(celg_grid *grid, celg_chunk_id id, bool visible);
celg_status celg_chunk_set_interactive(celg_grid *grid, celg_chunk_id id, bool interactive);
celg_status celg_chunk_bring_to_front(celg_grid *grid, celg_chunk_id id);

/* Chunk enumeration uses slot order; see celg_grid_get_groups. */
size_t celg_grid_chunk_count(const celg_grid *grid);
celg_status celg_grid_get_chunks(
    const celg_grid *grid,
    celg_chunk_id *out_ids,
    size_t capacity,
    size_t *out_total
);
size_t celg_group_chunk_count(const celg_grid *grid, celg_group_id group);
celg_status celg_group_get_chunks(
    const celg_grid *grid,
    celg_group_id group,
    celg_chunk_id *out_ids,
    size_t capacity,
    size_t *out_total
);

/*
 * Cursor placement helper. With CELG_WRAP_CELL, rows end at the right edge of
 * `bounds`; unlimited bounds (w == 0 && h == 0) stand for the effective bounds
 * of the placed chunk's group, or the grid for ungrouped chunks. Nothing is
 * limited vertically.
 *
 * In CELG_LAYOUT_PIXEL_CONTINUOUS the *_px members are authoritative. `pos`
 * follows as the cell that contains pos_px, and `bounds` only applies while
 * bounds_px is unlimited (w == 0 && h == 0).
 *
 * Members may be read, but change them only through the functions below; writing
 * to them directly is not supported. Initialize the cursor again after
 * celg_grid_resize. The layout of this struct may change during 0.x.
 */
typedef struct celg_cursor {
    celg_cell_pos origin;
    celg_cell_pos pos;
    int32_t line_height;
    int32_t current_line_height; /* Tallest item placed in this row; 0 if none */
    celg_rect_i32 bounds;
    celg_wrap_mode wrap_mode;
    celg_line_advance_mode advance_mode;
    celg_layout_mode layout_mode;
    celg_vec2_f32 origin_px;
    celg_vec2_f32 pos_px;
    float current_line_height_px;
    celg_rect_f32 bounds_px;
    float cell_w; /* Cell size of the grid, used by newlines in PIXEL_CONTINUOUS */
    float cell_h;
} celg_cursor;

/* CELL_SNAP, unlimited bounds, CELG_WRAP_NONE, CELG_LINE_ADVANCE_MAX_HEIGHT.
   The pixel members and the cell size are 0. */
celg_status celg_cursor_init(
    celg_cursor *cursor,
    int32_t origin_x,
    int32_t origin_y,
    int32_t line_height
);
/* Starts at the top left of the group's effective bounds and takes over its
   layout and wrap modes. CELG_GROUP_NONE selects the whole grid, CELL_SNAP and
   CELG_WRAP_NONE. */
celg_status celg_cursor_init_in_group(
    const celg_grid *grid,
    celg_group_id group,
    int32_t line_height,
    celg_cursor *out_cursor
);
/* A PIXEL_CONTINUOUS cursor; line_height still counts cells. */
celg_status celg_cursor_init_pixels(
    const celg_grid *grid,
    celg_vec2_f32 origin_px,
    celg_rect_f32 bounds_px,
    int32_t line_height,
    celg_wrap_mode wrap_mode,
    celg_cursor *out_cursor
);
/* Moves the row start and the position to cell (x, y), and starts an empty row.
   The bounds are kept. The pixel members follow, snapped to the top left of the
   cell (rounded up to a float), unless this is a CELL_SNAP cursor without a cell
   size. CELG_ERR_INVALID_ARG for an undefined layout mode or an unusable cell
   size, which includes 0 in PIXEL_CONTINUOUS; CELG_ERR_OUT_OF_BOUNDS when the
   pixel position exceeds the float range, or is too coarse as a float to map
   back to cell (x, y). Failure changes nothing. */
celg_status celg_cursor_set_origin(celg_cursor *cursor, int32_t x, int32_t y);
celg_status celg_cursor_set_bounds(celg_cursor *cursor, celg_rect_i32 bounds);
celg_status celg_cursor_set_bounds_px(celg_cursor *cursor, celg_rect_f32 bounds_px);
/* Does not convert positions: cell placements leave pos_px alone, so switch
   right after initializing the cursor. */
celg_status celg_cursor_set_layout_mode(celg_cursor *cursor, celg_layout_mode layout_mode);
celg_status celg_cursor_set_wrap_mode(celg_cursor *cursor, celg_wrap_mode wrap_mode);
celg_status celg_cursor_set_line_advance_mode(
    celg_cursor *cursor,
    celg_line_advance_mode mode
);
celg_status celg_cursor_newline(celg_cursor *cursor);
/* Creates a cell_w x cell_h chunk at the cursor and advances it by cell_w on
   success. With CELG_WRAP_CELL, a chunk that does not fit starts a new row; one
   wider than a whole row overhangs it. out_id is optional; on failure it receives
   CELG_CHUNK_NONE. Works on the cell members in either layout mode: it neither
   uses nor moves pos_px. */
celg_status celg_cursor_put_cells(
    celg_grid *grid,
    celg_cursor *cursor,
    const celg_chunk_desc *desc,
    int32_t cell_w,
    int32_t cell_h,
    celg_chunk_id *out_id
);
/* Creates one chunk from the elements [elem_offset, elem_offset + elem_length)
   of desc, calling `measure` once or more per span and, with CELG_WRAP_CELL,
   continuing on a new row whenever a row is full. desc->cell_rect is ignored.
   The chunk gets the layout mode of the cursor; in PIXEL_CONTINUOUS, spans are
   placed at pos_px, which moves on by advance_x_px. On failure neither the grid
   nor the cursor changes. */
celg_status celg_cursor_put_measured(
    celg_grid *grid,
    celg_cursor *cursor,
    const celg_chunk_desc *desc,
    celg_measure_fn measure,
    void *measure_ctx,
    celg_chunk_id *out_id
);

/* ------------------------------------------------------------------------ */
/* Hit testing                                                              */
/* ------------------------------------------------------------------------ */

typedef struct celg_hit_result {
    celg_hit_kind kind;
    celg_cell_pos cell;
    celg_group_id group;
    celg_chunk_id chunk;
    size_t span_index; /* This and the element range are 0 unless a chunk was hit */
    size_t elem_offset;
    size_t elem_length;
} celg_hit_result;

/* CELG_ERR_OUT_OF_BOUNDS when the point is not inside the grid. */
celg_status celg_pixel_to_cell(
    const celg_grid *grid,
    float px,
    float py,
    celg_cell_pos *out_cell
);
/* Points outside the grid are CELG_OK with kind CELG_HIT_NONE. Cell tests use
   the cells a span occupies. Pixel tests use the exact pixel rectangle of
   PIXEL_CONTINUOUS spans, and cells for everything else. */
celg_status celg_hit_test_cell(
    const celg_grid *grid,
    int32_t cell_x,
    int32_t cell_y,
    celg_hit_result *out_result
);
celg_status celg_hit_test_pixel(
    const celg_grid *grid,
    float px,
    float py,
    celg_hit_result *out_result
);
/* All chunk and opaque background hits, highest priority first. Overlapping
   spans of one chunk are reported separately. */
celg_status celg_hit_test_cell_all(
    const celg_grid *grid,
    int32_t cell_x,
    int32_t cell_y,
    celg_hit_result *out_hits,
    size_t capacity,
    size_t *out_total
);
celg_status celg_hit_test_pixel_all(
    const celg_grid *grid,
    float px,
    float py,
    celg_hit_result *out_hits,
    size_t capacity,
    size_t *out_total
);

/* A span of a chunk, or the background of an opaque group. */
typedef struct celg_stack_entry {
    celg_hit_kind kind; /* CELG_HIT_CHUNK or CELG_HIT_GROUP_BACKGROUND */
    celg_group_id group;
    celg_chunk_id chunk; /* CELG_CHUNK_NONE for backgrounds */
    size_t span_index;
    celg_span span; /* Backgrounds: the effective bounds and no elements */
} celg_stack_entry;

/*
 * Everything on the grid that may be visible, in hit priority order: every span
 * of the visible chunks, and the backgrounds of opaque groups, except for hidden
 * groups. Entries run from front to back, so a short buffer misses the back. A
 * host that wants to draw in this order walks them backwards; whether, when and
 * how to draw stays its own decision.
 *
 * Unlike hit testing, this includes chunks that are not interactive, anything
 * shut out by the modal group, and whatever lies outside the grid; nothing is
 * clipped. The modal group gets no priority of its own: other elements on its
 * layer may precede it here although they cannot be hit.
 *
 * Sorts in the buffer of the caller and never allocates.
 */
celg_status celg_grid_get_stack(
    const celg_grid *grid,
    celg_stack_entry *out_entries,
    size_t capacity,
    size_t *out_total
);

/* ------------------------------------------------------------------------ */
/* Directional navigation                                                   */
/* ------------------------------------------------------------------------ */

/* Returns true to accept a chunk. May update ctx and query the grid through
   read-only APIs. Never modify or destroy the grid, even through aliases.
   The decision must not depend on call order or count, as the search can
   skip chunks that could no longer win. */
typedef bool (*celg_nav_filter_fn)(
    const celg_grid *grid,
    celg_chunk_id chunk,
    void *ctx
);

typedef struct celg_nav_options {
    celg_nav_scope scope;
    celg_group_id group;
    bool wrap;
    bool respect_occlusion; /* Chunk navigation only */
    celg_nav_filter_fn filter; /* Chunk navigation only */
    void *filter_ctx;
} celg_nav_options;

typedef struct celg_nav_result {
    bool found;
    bool wrapped;
    celg_cell_pos cell; /* Chunk navigation: top left of the selected span */
    celg_hit_kind hit;
    celg_group_id group;
    celg_chunk_id chunk;
    size_t span_index; /* 0 unless a chunk was found */
} celg_nav_result;

celg_status celg_dir_delta(celg_dir dir, int32_t *out_dx, int32_t *out_dy);
celg_nav_options celg_nav_options_default(void);

/* options == NULL means celg_nav_options_default() in all functions below. */

/* Moves one cell and reports what is there. */
celg_status celg_nav_step_cell(
    const celg_grid *grid,
    celg_cell_pos from,
    celg_dir dir,
    const celg_nav_options *options,
    celg_nav_result *out_result
);
/* Jumps to the best chunk in a direction, comparing every span of the origin
   with every span of each candidate. */
celg_status celg_nav_move_chunk(
    const celg_grid *grid,
    celg_chunk_id from,
    celg_dir dir,
    const celg_nav_options *options,
    celg_nav_result *out_result
);
celg_status celg_nav_move_from_cell(
    const celg_grid *grid,
    celg_cell_pos from_cell,
    celg_dir dir,
    const celg_nav_options *options,
    celg_nav_result *out_result
);

#ifdef __cplusplus
}
#endif

#endif
