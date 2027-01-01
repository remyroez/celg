#include "celg_internal.h"

/* --- 128-bit scores -------------------------------------------------------- */

/* With int32 rectangles and a wrapped origin, |primary| and |perp| reach about
   2^35, so primary^2 + 4 * perp^2 needs about 73 bits. */
typedef struct u128 {
    uint64_t hi;
    uint64_t lo;
} u128;

static u128 square_u64(uint64_t value)
{
    const uint64_t mask = UINT32_MAX;
    const uint64_t a = value >> 32;
    const uint64_t b = value & mask;
    const uint64_t ab = a * b;
    const uint64_t bb = b * b;
    /* 2 * ab is added as two copies so that no partial sum overflows. */
    const uint64_t mid = (bb >> 32) + (ab & mask) + (ab & mask);
    u128 out = {
        a * a + (ab >> 32) + (ab >> 32) + (mid >> 32),
        (mid << 32) | (bb & mask)
    };
    return out;
}

static u128 add_u128(u128 a, u128 b)
{
    u128 out = {a.hi + b.hi, a.lo + b.lo};
    if (out.lo < a.lo) {
        ++out.hi;
    }
    return out;
}

static int compare_u128(u128 a, u128 b)
{
    if (a.hi != b.hi) {
        return a.hi < b.hi ? -1 : 1;
    }
    if (a.lo != b.lo) {
        return a.lo < b.lo ? -1 : 1;
    }
    return 0;
}

static uint64_t magnitude(int64_t value)
{
    return value < 0 ? 0u - (uint64_t)value : (uint64_t)value;
}

/* primary^2 + 4 * perp^2, as primary^2 + (2 * perp)^2. */
static u128 make_score(int64_t primary, int64_t perp)
{
    return add_u128(square_u64(magnitude(primary)), square_u64(2u * magnitude(perp)));
}

/* --- Options ---------------------------------------------------------------- */

celg_status celg_dir_delta(celg_dir dir, int32_t *out_dx, int32_t *out_dy)
{
    int32_t dx = 0;
    int32_t dy = 0;

    if (out_dx == NULL || out_dy == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    switch (dir) {
    case CELG_DIR_N:  dy = -1;          break;
    case CELG_DIR_NE: dx = 1;  dy = -1; break;
    case CELG_DIR_E:  dx = 1;           break;
    case CELG_DIR_SE: dx = 1;  dy = 1;  break;
    case CELG_DIR_S:  dy = 1;           break;
    case CELG_DIR_SW: dx = -1; dy = 1;  break;
    case CELG_DIR_W:  dx = -1;          break;
    case CELG_DIR_NW: dx = -1; dy = -1; break;
    default: return CELG_ERR_INVALID_ARG;
    }
    *out_dx = dx;
    *out_dy = dy;
    return CELG_OK;
}

celg_nav_options celg_nav_options_default(void)
{
    celg_nav_options options = {
        .scope = CELG_NAV_SCOPE_ALL,
        .group = {0u, 0u},
        .wrap = false,
        .respect_occlusion = true,
        .filter = NULL,
        .filter_ctx = NULL
    };
    return options;
}

/* Validated arguments shared by the navigation functions. */
typedef struct nav_params {
    celg_nav_options options;
    int32_t dx;
    int32_t dy;
} nav_params;

static celg_status init_params(
    const celg_grid *grid,
    celg_dir dir,
    const celg_nav_options *options,
    celg_nav_result *out_result,
    nav_params *out_params
)
{
    if (out_result == NULL) {
        return CELG_ERR_INVALID_ARG;
    }
    *out_result = (celg_nav_result){.found = false, .hit = CELG_HIT_NONE};

    out_params->options = options != NULL ? *options : celg_nav_options_default();
    if (grid == NULL ||
        (out_params->options.scope != CELG_NAV_SCOPE_ALL &&
         out_params->options.scope != CELG_NAV_SCOPE_GROUP)) {
        return CELG_ERR_INVALID_ARG;
    }
    return celg_dir_delta(dir, &out_params->dx, &out_params->dy);
}

/* In-grid rectangle of a scope group, or the grid for NONE. False if empty. */
static bool scope_rect(const celg_grid *grid, celg_group_id group, celg_rect_i32 *out_rect)
{
    celg_rect_i32 rect = {0, 0, grid->cols, grid->rows};
    const celg_group_slot *slot = celg_internal_group(grid, group);

    if (slot != NULL) {
        rect = celg_internal_effective_bounds(grid, slot->bounds);
    }
    return celg_internal_clip_to_grid(grid, rect, out_rect);
}

/* --- Cell step --------------------------------------------------------------- */

static int32_t wrap_axis(int64_t value, int32_t start, int32_t length)
{
    const int64_t offset = ((value - start) % length + length) % length;
    return (int32_t)(start + offset);
}

celg_status celg_nav_step_cell(
    const celg_grid *grid,
    celg_cell_pos from,
    celg_dir dir,
    const celg_nav_options *options,
    celg_nav_result *out_result
)
{
    nav_params params;
    celg_rect_i32 rect;
    celg_hit_result hit;

    celg_status status = init_params(grid, dir, options, out_result, &params);
    if (status != CELG_OK) {
        return status;
    }

    celg_group_id group = CELG_GROUP_NONE;
    if (params.options.scope == CELG_NAV_SCOPE_GROUP) {
        group = params.options.group;
        if (celg_internal_group(grid, group) == NULL) {
            return CELG_ERR_INVALID_HANDLE;
        }
    }
    if (!scope_rect(grid, group, &rect)) {
        return CELG_OK;
    }

    const int64_t nx = (int64_t)from.x + params.dx;
    const int64_t ny = (int64_t)from.y + params.dy;
    const bool inside = celg_internal_rect_contains(rect, nx, ny);
    if (!inside && !params.options.wrap) {
        return CELG_OK;
    }

    const celg_cell_pos cell = {
        wrap_axis(nx, rect.x, rect.w),
        wrap_axis(ny, rect.y, rect.h)
    };
    status = celg_hit_test_cell(grid, cell.x, cell.y, &hit);
    if (status != CELG_OK) {
        return status;
    }
    *out_result = (celg_nav_result){
        .found = true,
        .wrapped = !inside,
        .cell = cell,
        .hit = hit.kind,
        .group = hit.group,
        .chunk = hit.chunk,
        .span_index = hit.span_index
    };
    return CELG_OK;
}

/* --- Chunk jump --------------------------------------------------------------- */

typedef struct chunk_search {
    const celg_grid *grid;
    nav_params params;
    celg_group_id scope_group; /* NONE: chunks of any group qualify. */
    const celg_span *origins; /* Only the cell rectangles matter. */
    size_t origin_count;
    /* Added to the doubled origin centers when wrapping, else 0. */
    int64_t shift_x2;
    int64_t shift_y2;
    uint32_t excluded; /* Chunk index, or 0. */
} chunk_search;

/* A candidate chunk together with its best span. */
typedef struct chunk_rank {
    uint32_t index; /* 0: no candidate. */
    size_t span_index;
    int tier;
    u128 score;
    uint64_t order_seq;
} chunk_rank;

/* Finds anything that outranks the given chunk on an in-grid cell. The result
   is the single span or group rectangle that covers the cell. */
static bool find_occluder(
    const celg_grid *grid,
    celg_hit_key key,
    int32_t x,
    int32_t y,
    celg_rect_i32 *out_rect
)
{
    const celg_overlap_policy policy = grid->overlap_policy;

    for (uint32_t i = 1u; i <= grid->group_used; ++i) {
        if (celg_internal_group_covers(grid, i, x, y) &&
            celg_internal_key_precedes(policy, celg_internal_group_key(grid, i), key)) {
            *out_rect = celg_internal_effective_bounds(grid, grid->groups[i - 1u].bounds);
            return true;
        }
    }
    for (uint32_t i = 1u; i <= grid->chunk_used; ++i) {
        size_t span_index;
        if (celg_internal_chunk_covers(grid, i, x, y, &span_index) &&
            celg_internal_key_precedes(policy, celg_internal_chunk_key(grid, i), key)) {
            *out_rect = celg_internal_spans(&grid->chunks[i - 1u])[span_index].cell_rect;
            return true;
        }
    }
    return false;
}

/*
 * True if the chunk with this key is the top hit on at least one in-grid cell
 * of one of its spans.
 *
 * Equivalent to hit-testing every cell, but jumps over whole occluders, so the
 * cost depends on the number of occluders rather than on the chunk's area.
 * Every occluder met in a row spans it until `next_y`, hence a fully covered
 * row stays fully covered until then.
 */
static bool is_span_exposed(const celg_grid *grid, celg_hit_key key, celg_rect_i32 span_rect)
{
    celg_rect_i32 area;

    if (!celg_internal_clip_to_grid(grid, span_rect, &area)) {
        return false;
    }
    const int64_t right = (int64_t)area.x + area.w;
    const int64_t bottom = (int64_t)area.y + area.h;
    for (int64_t y = area.y; y < bottom;) {
        int64_t next_y = bottom;
        for (int64_t x = area.x; x < right;) {
            celg_rect_i32 occluder;
            if (!find_occluder(grid, key, (int32_t)x, (int32_t)y, &occluder)) {
                return true;
            }
            const int64_t occluder_bottom = (int64_t)occluder.y + occluder.h;
            if (occluder_bottom < next_y) {
                next_y = occluder_bottom;
            }
            x = (int64_t)occluder.x + occluder.w;
        }
        y = next_y;
    }
    return false;
}

/* True if the (hittable) chunk can be hit anywhere. */
static bool is_exposed(const celg_grid *grid, uint32_t index)
{
    const celg_chunk_slot *chunk = &grid->chunks[index - 1u];
    const celg_hit_key key = celg_internal_chunk_key(grid, index);
    const celg_span *spans = celg_internal_spans(chunk);

    for (size_t i = 0u; i < chunk->span_count; ++i) {
        if (is_span_exposed(grid, key, spans[i].cell_rect)) {
            return true;
        }
    }
    return false;
}

static bool intervals_overlap(int32_t a, int32_t a_len, int32_t b, int32_t b_len)
{
    return a < (int64_t)b + b_len && b < (int64_t)a + a_len;
}

/* Ranks a candidate rectangle against one origin span, filling in the tier and
   score. False if it lies behind. */
static bool rank_rect(
    const chunk_search *search,
    celg_rect_i32 origin,
    celg_rect_i32 rect,
    chunk_rank *rank
)
{
    const int32_t dx = search->params.dx;
    const int32_t dy = search->params.dy;
    const int64_t origin_cx2 = 2 * (int64_t)origin.x + origin.w + search->shift_x2;
    const int64_t origin_cy2 = 2 * (int64_t)origin.y + origin.h + search->shift_y2;
    const int64_t vx = 2 * (int64_t)rect.x + rect.w - origin_cx2;
    const int64_t vy = 2 * (int64_t)rect.y + rect.h - origin_cy2;
    const int64_t primary = vx * dx + vy * dy;
    const int64_t perp = vx * -dy + vy * dx;
    bool in_cone;

    if (primary <= 0) {
        return false;
    }
    /* The overlap tests use the real origin even when wrapping. */
    if (dy == 0) {
        in_cone = intervals_overlap(origin.y, origin.h, rect.y, rect.h);
    } else if (dx == 0) {
        in_cone = intervals_overlap(origin.x, origin.w, rect.x, rect.w);
    } else {
        in_cone = vx * dx > 0 && vy * dy > 0;
    }
    rank->tier = in_cone ? 0 : 1;
    rank->score = make_score(primary, perp);
    return true;
}

static bool rank_precedes(celg_overlap_policy policy, const chunk_rank *a, const chunk_rank *b)
{
    if (a->tier != b->tier) {
        return a->tier < b->tier;
    }
    const int order = compare_u128(a->score, b->score);
    if (order != 0) {
        return order < 0;
    }
    if (a->order_seq != b->order_seq) {
        return policy == CELG_OVERLAP_EARLIER_WINS ? a->order_seq < b->order_seq
                                                   : a->order_seq > b->order_seq;
    }
    if (a->index != b->index) {
        return a->index < b->index;
    }
    return a->span_index < b->span_index;
}

/* Ranks a chunk by its best pair of origin span and own span. False if every
   pair lies behind. */
static bool rank_chunk(const chunk_search *search, uint32_t index, chunk_rank *out_rank)
{
    const celg_chunk_slot *chunk = &search->grid->chunks[index - 1u];
    const celg_span *spans = celg_internal_spans(chunk);
    chunk_rank rank = {.index = index, .order_seq = chunk->order_seq};
    bool found = false;

    for (size_t i = 0u; i < chunk->span_count; ++i) {
        rank.span_index = i;
        for (size_t j = 0u; j < search->origin_count; ++j) {
            if (rank_rect(search, search->origins[j].cell_rect, spans[i].cell_rect, &rank) &&
                (!found || rank_precedes(search->grid->overlap_policy, &rank, out_rank))) {
                *out_rank = rank;
                found = true;
            }
        }
    }
    return found;
}

/* The index is 0 if no chunk qualifies. */
static chunk_rank find_best(const chunk_search *search)
{
    const celg_grid *grid = search->grid;
    const celg_nav_options *options = &search->params.options;
    chunk_rank best = {0};

    for (uint32_t i = 1u; i <= grid->chunk_used; ++i) {
        const celg_chunk_slot *chunk = &grid->chunks[i - 1u];
        chunk_rank rank;

        if (i == search->excluded || !celg_internal_chunk_hittable(grid, chunk)) {
            continue;
        }
        if (!celg_group_id_is_none(search->scope_group) &&
            !celg_group_id_eq(chunk->group, search->scope_group)) {
            continue;
        }
        if (!rank_chunk(search, i, &rank) ||
            (best.index != 0u && !rank_precedes(grid->overlap_policy, &rank, &best))) {
            continue;
        }
        /* The expensive conditions only matter for a would-be winner. */
        if (options->filter != NULL &&
            !options->filter(grid, celg_internal_chunk_id(grid, i), options->filter_ctx)) {
            continue;
        }
        if (options->respect_occlusion && !is_exposed(grid, i)) {
            continue;
        }
        best = rank;
    }
    return best;
}

static void run_search(chunk_search *search, celg_nav_result *out_result)
{
    const celg_grid *grid = search->grid;
    bool wrapped = false;

    chunk_rank best = find_best(search);
    if (best.index == 0u && search->params.options.wrap) {
        celg_rect_i32 rect;
        if (!scope_rect(grid, search->scope_group, &rect)) {
            return;
        }
        /* Retry from one scope size behind the origin. */
        search->shift_x2 = -2 * (int64_t)search->params.dx * rect.w;
        search->shift_y2 = -2 * (int64_t)search->params.dy * rect.h;
        best = find_best(search);
        wrapped = true;
    }
    if (best.index == 0u) {
        return;
    }

    const celg_chunk_slot *chunk = &grid->chunks[best.index - 1u];
    const celg_rect_i32 rect = celg_internal_spans(chunk)[best.span_index].cell_rect;
    *out_result = (celg_nav_result){
        .found = true,
        .wrapped = wrapped,
        .cell = {rect.x, rect.y},
        .hit = CELG_HIT_CHUNK,
        .group = chunk->group,
        .chunk = celg_internal_chunk_id(grid, best.index),
        .span_index = best.span_index
    };
}

celg_status celg_nav_move_chunk(
    const celg_grid *grid,
    celg_chunk_id from,
    celg_dir dir,
    const celg_nav_options *options,
    celg_nav_result *out_result
)
{
    chunk_search search = {.grid = grid};

    const celg_status status = init_params(grid, dir, options, out_result, &search.params);
    if (status != CELG_OK) {
        return status;
    }
    const celg_chunk_slot *chunk = celg_internal_chunk(grid, from);
    if (chunk == NULL) {
        return CELG_ERR_INVALID_HANDLE;
    }
    if (search.params.options.scope == CELG_NAV_SCOPE_GROUP) {
        search.scope_group = search.params.options.group;
        if (celg_group_id_is_none(search.scope_group)) {
            search.scope_group = chunk->group; /* May be NONE: whole grid. */
        } else if (celg_internal_group(grid, search.scope_group) == NULL) {
            return CELG_ERR_INVALID_HANDLE;
        }
    }
    search.origins = celg_internal_spans(chunk);
    search.origin_count = chunk->span_count;
    search.excluded = from.index;
    run_search(&search, out_result);
    return CELG_OK;
}

celg_status celg_nav_move_from_cell(
    const celg_grid *grid,
    celg_cell_pos from_cell,
    celg_dir dir,
    const celg_nav_options *options,
    celg_nav_result *out_result
)
{
    chunk_search search = {.grid = grid};
    celg_hit_result hit;

    celg_status status = init_params(grid, dir, options, out_result, &search.params);
    if (status != CELG_OK) {
        return status;
    }
    if (search.params.options.scope == CELG_NAV_SCOPE_GROUP) {
        search.scope_group = search.params.options.group;
        if (celg_internal_group(grid, search.scope_group) == NULL) {
            return CELG_ERR_INVALID_HANDLE;
        }
    }
    status = celg_hit_test_cell(grid, from_cell.x, from_cell.y, &hit);
    if (status != CELG_OK) {
        return status;
    }
    const celg_span origin = {.cell_rect = {from_cell.x, from_cell.y, 1, 1}};
    search.origins = &origin;
    search.origin_count = 1u;
    search.excluded = hit.chunk.index; /* 0 unless a chunk was hit. */
    run_search(&search, out_result);
    return CELG_OK;
}
