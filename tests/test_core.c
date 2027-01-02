#include <celg/celg.h>

#include <float.h>
#include <math.h>
#include <stdalign.h>
#include <stdint.h>
#include <string.h>

#include "celg_internal.h" /* Only for forcing slot generations. */
#include "test_harness.h"
#include "test_allocator.h"
#include "test_stack.h"

#define CHECK_OK(expr) CELG_CHECK_INT((expr), CELG_OK)
#define CHECK_RECT(r, rx, ry, rw, rh) \
    CELG_CHECK((r).x == (rx) && (r).y == (ry) && (r).w == (rw) && (r).h == (rh))

/* --- Helpers ---------------------------------------------------------------- */

static celg_grid *make_grid(int32_t cols, int32_t rows)
{
    celg_grid_config config = celg_grid_config_default();
    celg_grid *grid = NULL;
    config.cols = cols;
    config.rows = rows;
    CHECK_OK(celg_grid_create(&config, &grid));
    CELG_CHECK(grid != NULL);
    return grid;
}

static celg_chunk_id add_chunk(
    celg_grid *grid, celg_group_id group, int32_t x, int32_t y, int32_t w, int32_t h)
{
    celg_chunk_desc desc = celg_chunk_desc_default();
    celg_chunk_id id;
    desc.group = group;
    desc.cell_rect = (celg_rect_i32){x, y, w, h};
    CHECK_OK(celg_chunk_create(grid, &desc, &id));
    return id;
}

static celg_group_id add_group(celg_grid *grid, celg_rect_i32 bounds, int32_t layer, bool opaque)
{
    celg_group_desc desc = celg_group_desc_default();
    celg_group_id id;
    desc.bounds = bounds;
    desc.layer = layer;
    desc.opaque = opaque;
    CHECK_OK(celg_group_create(grid, &desc, &id));
    return id;
}

static celg_hit_result hit_at(const celg_grid *grid, int32_t x, int32_t y)
{
    celg_hit_result hit;
    CHECK_OK(celg_hit_test_cell(grid, x, y, &hit));
    CELG_CHECK(hit.cell.x == x && hit.cell.y == y);
    return hit;
}

static void check_chunk_hit(const celg_grid *grid, int32_t x, int32_t y, celg_chunk_id expected)
{
    const celg_hit_result hit = hit_at(grid, x, y);
    CELG_CHECK_EQ(hit.kind, CELG_HIT_CHUNK);
    CELG_CHECK(celg_chunk_id_eq(hit.chunk, expected));
}

static void check_background_hit(
    const celg_grid *grid, int32_t x, int32_t y, celg_group_id expected)
{
    const celg_hit_result hit = hit_at(grid, x, y);
    CELG_CHECK_EQ(hit.kind, CELG_HIT_GROUP_BACKGROUND);
    CELG_CHECK(celg_group_id_eq(hit.group, expected));
    CELG_CHECK(celg_chunk_id_is_none(hit.chunk));
}

static void check_moved(const celg_nav_result *r, celg_chunk_id expected, bool wrapped)
{
    CELG_CHECK(r->found);
    CELG_CHECK_EQ(r->hit, CELG_HIT_CHUNK);
    CELG_CHECK(celg_chunk_id_eq(r->chunk, expected));
    CELG_CHECK_EQ(r->wrapped, wrapped);
}

static void check_not_found(const celg_nav_result *r)
{
    CELG_CHECK(!r->found && !r->wrapped);
    CELG_CHECK_EQ(r->hit, CELG_HIT_NONE);
    CELG_CHECK(r->cell.x == 0 && r->cell.y == 0);
    CELG_CHECK(celg_group_id_is_none(r->group) && celg_chunk_id_is_none(r->chunk));
    CELG_CHECK_EQ(r->span_index, 0);
}

static celg_chunk_id add_spans(
    celg_grid *grid, celg_group_id group, const celg_rect_i32 *rects, size_t count)
{
    celg_chunk_desc desc = celg_chunk_desc_default();
    celg_span spans[8];
    celg_chunk_id id;
    CELG_CHECK(count <= sizeof spans / sizeof spans[0]);
    for (size_t i = 0; i < count; ++i) {
        /* A bogus pixel_rect, and an element range derived from the index. */
        spans[i] = (celg_span){rects[i], {-1.0f, -1.0f, -1.0f, -1.0f}, 10 * i, i + 1};
    }
    desc.group = group;
    CHECK_OK(celg_chunk_create_spans(grid, &desc, spans, count, &id));
    return id;
}

static void check_span_hit(
    const celg_grid *grid, int32_t x, int32_t y, celg_chunk_id expected, size_t span_index)
{
    const celg_hit_result hit = hit_at(grid, x, y);
    check_chunk_hit(grid, x, y, expected);
    CELG_CHECK_EQ(hit.span_index, span_index);
    CELG_CHECK(hit.elem_offset == 10 * span_index && hit.elem_length == span_index + 1);
}

static void check_moved_to_span(
    const celg_nav_result *r, celg_chunk_id expected, size_t span_index, int32_t x, int32_t y)
{
    CELG_CHECK(r->found && r->hit == CELG_HIT_CHUNK && celg_chunk_id_eq(r->chunk, expected));
    CELG_CHECK_EQ(r->span_index, span_index);
    CELG_CHECK(r->cell.x == x && r->cell.y == y);
}

/* --- Grid --------------------------------------------------------------------- */

static void test_status_name(void)
{
#define CHECK_NAME(status) CELG_CHECK(strcmp(celg_status_name(status), #status) == 0)
    CHECK_NAME(CELG_OK);
    CHECK_NAME(CELG_ERR_INVALID_ARG);
    CHECK_NAME(CELG_ERR_INVALID_HANDLE);
    CHECK_NAME(CELG_ERR_OUT_OF_MEMORY);
    CHECK_NAME(CELG_ERR_OUT_OF_BOUNDS);
    CHECK_NAME(CELG_ERR_UNSUPPORTED);
    CHECK_NAME(CELG_ERR_BUFFER_TOO_SMALL);
#undef CHECK_NAME
    CELG_CHECK(strcmp(celg_status_name((celg_status)-1), "CELG_STATUS_UNKNOWN") == 0);
    CELG_CHECK(strcmp(celg_status_name((celg_status)999), "CELG_STATUS_UNKNOWN") == 0);
}

static void test_grid_create_validation(void)
{
    const celg_grid_config good = celg_grid_config_default();
    celg_test_max_align_t dummy;
    celg_grid *const garbage = (celg_grid *)(void *)&dummy; /* Must be overwritten. */
    celg_grid *grid = NULL;

    CELG_CHECK(good.cols == 80 && good.rows == 24);
    CELG_CHECK(good.cell_w == 16.0f && good.cell_h == 16.0f);
    CELG_CHECK_EQ(good.overlap_policy, CELG_OVERLAP_LATER_WINS);
    CELG_CHECK(good.allocator.alloc == NULL && good.allocator.realloc == NULL);
    CELG_CHECK(good.allocator.free == NULL && good.allocator.user_ctx == NULL);

    CELG_CHECK_EQ(celg_grid_create(&good, NULL), CELG_ERR_INVALID_ARG);
    grid = garbage;
    CELG_CHECK_EQ(celg_grid_create(NULL, &grid), CELG_ERR_INVALID_ARG);
    CELG_CHECK(grid == NULL);

    const float bad_floats[] = {0.0f, -1.0f, NAN, INFINITY, -INFINITY};
    for (size_t i = 0; i < sizeof bad_floats / sizeof bad_floats[0]; ++i) {
        celg_grid_config c = good;
        c.cell_w = bad_floats[i];
        grid = garbage;
        CELG_CHECK_EQ(celg_grid_create(&c, &grid), CELG_ERR_INVALID_ARG);
        CELG_CHECK(grid == NULL);
        c = good;
        c.cell_h = bad_floats[i];
        CELG_CHECK_EQ(celg_grid_create(&c, &grid), CELG_ERR_INVALID_ARG);
    }
    const int32_t bad_ints[] = {0, -1, INT32_MIN};
    for (size_t i = 0; i < sizeof bad_ints / sizeof bad_ints[0]; ++i) {
        celg_grid_config c = good;
        c.cols = bad_ints[i];
        CELG_CHECK_EQ(celg_grid_create(&c, &grid), CELG_ERR_INVALID_ARG);
        c = good;
        c.rows = bad_ints[i];
        CELG_CHECK_EQ(celg_grid_create(&c, &grid), CELG_ERR_INVALID_ARG);
    }

    celg_grid_config bad_policy = good;
    bad_policy.overlap_policy = (celg_overlap_policy)2;
    CELG_CHECK_EQ(celg_grid_create(&bad_policy, &grid), CELG_ERR_INVALID_ARG);

    /* Every partial combination of allocator functions is rejected. */
    tracker t = {0};
    for (unsigned mask = 1; mask < 7; ++mask) {
        celg_grid_config c = tracked_config(&t);
        if ((mask & 1u) == 0) { c.allocator.alloc = NULL; }
        if ((mask & 2u) == 0) { c.allocator.realloc = NULL; }
        if ((mask & 4u) == 0) { c.allocator.free = NULL; }
        grid = garbage;
        CELG_CHECK_EQ(celg_grid_create(&c, &grid), CELG_ERR_INVALID_ARG);
        CELG_CHECK(grid == NULL);
    }
    CELG_CHECK_EQ(t.calls, 0);

    /* user_ctx alone is ignored. */
    celg_grid_config only_ctx = good;
    only_ctx.allocator.user_ctx = &t;
    CHECK_OK(celg_grid_create(&only_ctx, &grid));
    celg_grid_destroy(grid);

    celg_grid_destroy(NULL);
    celg_grid_clear(NULL);
}

static void test_grid_resize_and_metrics(void)
{
    celg_grid *grid = make_grid(10, 5);
    celg_grid_metrics m;
    celg_chunk_info info;
    celg_group_info group_info;
    celg_span span;
    const celg_group_id group = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, false);
    const celg_chunk_id id = add_chunk(grid, group, 2, 3, 4, 1);

    CHECK_OK(celg_grid_get_metrics(grid, &m));
    CELG_CHECK(m.cols == 10 && m.rows == 5 && m.cell_w == 16.0f && m.cell_h == 16.0f);
    CELG_CHECK(m.total_width_px == 160.0f && m.total_height_px == 80.0f);
    CELG_CHECK_EQ(celg_grid_get_metrics(NULL, &m), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_get_metrics(grid, NULL), CELG_ERR_INVALID_ARG);

    CELG_CHECK_EQ(celg_grid_resize(NULL, 1, 1, 1.0f, 1.0f), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_resize(grid, 0, 1, 1.0f, 1.0f), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_resize(grid, 1, -1, 1.0f, 1.0f), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_resize(grid, 1, 1, NAN, 1.0f), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_resize(grid, 1, 1, 1.0f, INFINITY), CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_grid_get_metrics(grid, &m));
    CELG_CHECK(m.cols == 10 && m.rows == 5);

    CHECK_OK(celg_grid_resize(grid, 20, 6, 8.0f, 12.0f));
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CHECK_RECT(info.cell_rect, 2, 3, 4, 1);
    CHECK_RECT(info.pixel_rect, 16.0f, 36.0f, 32.0f, 12.0f);
    CHECK_OK(celg_chunk_get_spans(grid, id, &span, 1, NULL));
    CHECK_RECT(span.pixel_rect, 16.0f, 36.0f, 32.0f, 12.0f);
    CHECK_OK(celg_group_get_info(grid, group, &group_info));
    CHECK_RECT(group_info.bounds, 0, 0, 0, 0);
    CHECK_RECT(group_info.effective_bounds, 0, 0, 20, 6);

    celg_overlap_policy policy;
    CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_EARLIER_WINS));
    CELG_CHECK_EQ(celg_grid_set_overlap_policy(grid, (celg_overlap_policy)9), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_set_overlap_policy(NULL, CELG_OVERLAP_LATER_WINS), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_get_overlap_policy(grid, NULL), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_get_overlap_policy(NULL, &policy), CELG_ERR_INVALID_ARG);

    /* Clear keeps configuration and invalidates handles, also once reused. */
    celg_grid_clear(grid);
    CHECK_OK(celg_grid_get_overlap_policy(grid, &policy));
    CELG_CHECK_EQ(policy, CELG_OVERLAP_EARLIER_WINS);
    CHECK_OK(celg_grid_get_metrics(grid, &m));
    CELG_CHECK(m.cols == 20 && m.rows == 6 && m.cell_w == 8.0f && m.cell_h == 12.0f);
    CELG_CHECK_EQ(celg_grid_group_count(grid), 0);
    CELG_CHECK_EQ(celg_grid_chunk_count(grid), 0);
    CELG_CHECK(!celg_group_is_valid(grid, group) && !celg_chunk_is_valid(grid, id));
    const celg_group_id group2 = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, false);
    const celg_chunk_id id2 = add_chunk(grid, group2, 0, 0, 1, 1);
    CELG_CHECK(group2.index == group.index && group2.generation != group.generation);
    CELG_CHECK(id2.index == id.index && id2.generation != id.generation);
    CELG_CHECK_EQ(celg_chunk_get_info(grid, id, &info), CELG_ERR_INVALID_HANDLE);
    CELG_CHECK_EQ(celg_group_get_info(grid, group, &group_info), CELG_ERR_INVALID_HANDLE);
    celg_grid_destroy(grid);
}

/* --- Groups ---------------------------------------------------------------------- */

static void test_group_validation(void)
{
    celg_grid *grid = make_grid(10, 10);
    const celg_group_desc good = celg_group_desc_default();
    celg_group_id id;

    CHECK_RECT(good.bounds, 0, 0, 0, 0);
    CELG_CHECK(good.layer == 0 && good.visible && !good.opaque && good.tag == 0);
    CELG_CHECK(good.layout_mode == CELG_LAYOUT_CELL_SNAP && good.wrap_mode == CELG_WRAP_NONE);

    const celg_rect_i32 bad_bounds[] = {
        {0, 0, -1, 5}, {0, 0, 5, -1}, {0, 0, 0, 5}, {0, 0, 5, 0}, {0, 0, -1, -1}
    };
    const celg_group_id valid = add_group(grid, (celg_rect_i32){1, 1, 2, 2}, 0, false);
    for (size_t i = 0; i < sizeof bad_bounds / sizeof bad_bounds[0]; ++i) {
        celg_group_desc d = good;
        d.bounds = bad_bounds[i];
        id = valid;
        CELG_CHECK_EQ(celg_group_create(grid, &d, &id), CELG_ERR_INVALID_ARG);
        CELG_CHECK(celg_group_id_eq(id, CELG_GROUP_NONE));
        CELG_CHECK_EQ(celg_group_set_bounds(grid, valid, bad_bounds[i]), CELG_ERR_INVALID_ARG);
    }

    /* Every defined mode versus plain garbage. */
    celg_group_desc d = good;
    d.layout_mode = CELG_LAYOUT_PIXEL_CONTINUOUS;
    CELG_CHECK_EQ(celg_group_create(grid, &d, &id), CELG_OK);
    CHECK_OK(celg_group_destroy(grid, id));
    d = good;
    d.wrap_mode = CELG_WRAP_CELL;
    CHECK_OK(celg_group_create(grid, &d, &id));
    celg_group_info info;
    CHECK_OK(celg_group_get_info(grid, id, &info));
    CELG_CHECK_EQ(info.wrap_mode, CELG_WRAP_CELL);
    d.layout_mode = CELG_LAYOUT_PIXEL_CONTINUOUS;
    d.wrap_mode = (celg_wrap_mode)2;
    CELG_CHECK_EQ(celg_group_create(grid, &d, &id), CELG_ERR_INVALID_ARG);
    d.layout_mode = (celg_layout_mode)2;
    d.wrap_mode = CELG_WRAP_CELL;
    CELG_CHECK_EQ(celg_group_create(grid, &d, &id), CELG_ERR_INVALID_ARG);
    d = good;
    d.wrap_mode = (celg_wrap_mode)2;
    CELG_CHECK_EQ(celg_group_create(grid, &d, &id), CELG_ERR_INVALID_ARG);

    CELG_CHECK_EQ(celg_group_create(NULL, &good, &id), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_group_create(grid, NULL, &id), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_group_count(grid), 2);
    CHECK_OK(celg_group_create(grid, &good, NULL));
    CELG_CHECK_EQ(celg_grid_group_count(grid), 3);

    CHECK_OK(celg_group_set_wrap_mode(grid, valid, CELG_WRAP_CELL));
    CELG_CHECK_EQ(celg_group_set_wrap_mode(grid, valid, (celg_wrap_mode)2), CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_group_get_info(grid, valid, &info));
    CELG_CHECK_EQ(info.wrap_mode, CELG_WRAP_CELL);
    CHECK_OK(celg_group_set_wrap_mode(grid, valid, CELG_WRAP_NONE));
    CHECK_OK(celg_group_get_info(grid, valid, &info));
    CELG_CHECK_EQ(info.wrap_mode, CELG_WRAP_NONE);
    CELG_CHECK_EQ(celg_group_set_wrap_mode(NULL, valid, CELG_WRAP_CELL), CELG_ERR_INVALID_ARG);
    celg_grid_destroy(grid);
}

static void test_group_lifecycle(void)
{
    celg_grid *grid = make_grid(10, 10);
    celg_group_desc desc = celg_group_desc_default();
    celg_group_info info;
    celg_group_id a;

    desc.bounds = (celg_rect_i32){-2, 7, 6, 9};
    desc.layer = -3;
    desc.opaque = true;
    desc.tag = UINT64_MAX;
    CHECK_OK(celg_group_create(grid, &desc, &a));
    CELG_CHECK(a.index >= 1 && a.generation >= 1);
    const celg_group_id b = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, false);

    CHECK_OK(celg_group_get_info(grid, a, &info));
    CELG_CHECK(celg_group_id_eq(info.id, a));
    CHECK_RECT(info.bounds, -2, 7, 6, 9);
    CHECK_RECT(info.effective_bounds, -2, 7, 6, 9); /* Not clipped. */
    CELG_CHECK(info.layer == -3 && info.visible && info.opaque && info.tag == UINT64_MAX);
    CELG_CHECK_EQ(info.chunk_count, 0);
    CELG_CHECK_EQ(celg_group_get_info(grid, a, NULL), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_group_get_info(NULL, a, &info), CELG_ERR_INVALID_ARG);

    CHECK_OK(celg_group_set_bounds(grid, a, (celg_rect_i32){0, 0, 0, 0}));
    CHECK_OK(celg_group_set_layer(grid, a, 12));
    CHECK_OK(celg_group_set_visible(grid, a, false));
    CHECK_OK(celg_group_set_opaque(grid, a, false));
    CHECK_OK(celg_group_get_info(grid, a, &info));
    CHECK_RECT(info.effective_bounds, 0, 0, 10, 10);
    CELG_CHECK(info.layer == 12 && !info.visible && !info.opaque);

    celg_group_info info_b;
    CHECK_OK(celg_group_get_info(grid, b, &info_b));
    CELG_CHECK(info_b.order_seq > info.order_seq);
    CHECK_OK(celg_group_bring_to_front(grid, a));
    CHECK_OK(celg_group_get_info(grid, a, &info));
    CELG_CHECK(info.order_seq > info_b.order_seq && info.layer == 12);

    /* Clearing chunks keeps the group; other chunks are unaffected. */
    const celg_chunk_id a1 = add_chunk(grid, a, 0, 0, 1, 1);
    const celg_chunk_id b1 = add_chunk(grid, b, 1, 0, 1, 1);
    const celg_chunk_id a2 = add_chunk(grid, a, 2, 0, 1, 1);
    const celg_chunk_id n1 = add_chunk(grid, CELG_GROUP_NONE, 3, 0, 1, 1);
    CELG_CHECK_EQ(celg_group_chunk_count(grid, a), 2);
    CHECK_OK(celg_group_clear_chunks(grid, a));
    CELG_CHECK(celg_group_is_valid(grid, a));
    CELG_CHECK_EQ(celg_group_chunk_count(grid, a), 0);
    CELG_CHECK(!celg_chunk_is_valid(grid, a1) && !celg_chunk_is_valid(grid, a2));
    CELG_CHECK(celg_chunk_is_valid(grid, b1) && celg_chunk_is_valid(grid, n1));

    const celg_chunk_id a3 = add_chunk(grid, a, 0, 0, 1, 1);
    CELG_CHECK_EQ(celg_grid_chunk_count(grid), 3);
    CHECK_OK(celg_group_destroy(grid, a));
    CELG_CHECK(!celg_group_is_valid(grid, a) && !celg_chunk_is_valid(grid, a3));
    CELG_CHECK_EQ(celg_grid_chunk_count(grid), 2);
    CELG_CHECK_EQ(celg_grid_group_count(grid), 1);

    /* Every entry point rejects the stale handle, even after slot reuse. */
    const celg_group_id reused = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, false);
    CELG_CHECK_EQ(reused.index, a.index);
    const celg_group_id stale[] = {a, CELG_GROUP_NONE, {99u, 1u}, {UINT32_MAX, 1u}, {0u, 1u}};
    for (size_t i = 0; i < sizeof stale / sizeof stale[0]; ++i) {
        const celg_group_id s = stale[i];
        size_t total = 77;
        CELG_CHECK(!celg_group_is_valid(grid, s));
        CELG_CHECK_EQ(celg_group_destroy(grid, s), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_group_clear_chunks(grid, s), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_group_get_info(grid, s, &info), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_group_set_bounds(grid, s, (celg_rect_i32){0, 0, 1, 1}),
                      CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_group_set_layer(grid, s, 1), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_group_set_visible(grid, s, true), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_group_set_opaque(grid, s, true), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_group_set_wrap_mode(grid, s, CELG_WRAP_CELL), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_group_bring_to_front(grid, s), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_group_chunk_count(grid, s), 0);
        CELG_CHECK_EQ(celg_group_get_chunks(grid, s, NULL, 0, &total), CELG_ERR_INVALID_HANDLE);
    }
    CELG_CHECK_EQ(celg_group_destroy(NULL, b), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_group_clear_chunks(NULL, b), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_group_set_layer(NULL, b, 1), CELG_ERR_INVALID_ARG);
    CELG_CHECK(!celg_group_is_valid(NULL, b));
    CELG_CHECK_EQ(celg_group_chunk_count(NULL, b), 0);
    CELG_CHECK_EQ(celg_grid_group_count(NULL), 0);
    celg_grid_destroy(grid);
}

/* --- Chunks ------------------------------------------------------------------------ */

static void test_chunk_lifecycle(void)
{
    celg_grid *grid = make_grid(10, 10);
    celg_chunk_desc desc = celg_chunk_desc_default();
    celg_chunk_info info;
    celg_chunk_id id;
    celg_span span;
    size_t total = 0;

    CELG_CHECK(celg_group_id_is_none(desc.group));
    CHECK_RECT(desc.cell_rect, 0, 0, 1, 1);
    CELG_CHECK(desc.visible && desc.interactive && desc.user_data == NULL);
    CELG_CHECK(desc.elem_offset == 0 && desc.elem_length == 0);
    CELG_CHECK(desc.user_data_size == 0 && desc.tag == 0);

    const celg_group_id group = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, false);
    desc.group = group;
    desc.cell_rect = (celg_rect_i32){-1, 2, 3, 4};
    desc.elem_offset = 5;
    desc.elem_length = 6;
    desc.interactive = false;
    desc.tag = 42;
    CHECK_OK(celg_chunk_create(grid, &desc, &id));
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CELG_CHECK(celg_chunk_id_eq(info.id, id) && celg_group_id_eq(info.group, group));
    CHECK_RECT(info.cell_rect, -1, 2, 3, 4);
    CHECK_RECT(info.pixel_rect, -16.0f, 32.0f, 48.0f, 64.0f);
    CELG_CHECK(info.span_count == 1 && info.user_data_size == 0);
    CELG_CHECK(info.visible && !info.interactive && info.tag == 42);
    CHECK_OK(celg_chunk_get_spans(grid, id, &span, 1, &total));
    CHECK_RECT(span.cell_rect, -1, 2, 3, 4);
    CHECK_RECT(span.pixel_rect, -16.0f, 32.0f, 48.0f, 64.0f);
    CELG_CHECK(span.elem_offset == 5 && span.elem_length == 6 && total == 1);

    const celg_rect_i32 bad_rects[] = {{0, 0, 0, 1}, {0, 0, 1, 0}, {0, 0, -1, 1}, {0, 0, 1, INT32_MIN}};
    for (size_t i = 0; i < sizeof bad_rects / sizeof bad_rects[0]; ++i) {
        celg_chunk_desc d = celg_chunk_desc_default();
        celg_chunk_id out = id;
        d.cell_rect = bad_rects[i];
        CELG_CHECK_EQ(celg_chunk_create(grid, &d, &out), CELG_ERR_INVALID_ARG);
        CELG_CHECK(celg_chunk_id_eq(out, CELG_CHUNK_NONE));
        CELG_CHECK_EQ(celg_chunk_set_cell_rect(grid, id, bad_rects[i]), CELG_ERR_INVALID_ARG);
    }
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CHECK_RECT(info.cell_rect, -1, 2, 3, 4);

    CHECK_OK(celg_chunk_set_cell_rect(grid, id, (celg_rect_i32){1, 1, 2, 2}));
    CHECK_OK(celg_chunk_set_visible(grid, id, false));
    CHECK_OK(celg_chunk_set_interactive(grid, id, true));
    const uint64_t old_seq = info.order_seq;
    CHECK_OK(celg_chunk_bring_to_front(grid, id));
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CHECK_RECT(info.pixel_rect, 16.0f, 16.0f, 32.0f, 32.0f);
    CELG_CHECK(!info.visible && info.interactive && info.order_seq > old_seq);

    /* A chunk may not refer to a dead group. */
    const celg_group_id dead = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, false);
    CHECK_OK(celg_group_destroy(grid, dead));
    celg_chunk_desc d = celg_chunk_desc_default();
    celg_chunk_id out = id;
    d.group = dead;
    CELG_CHECK_EQ(celg_chunk_create(grid, &d, &out), CELG_ERR_INVALID_HANDLE);
    CELG_CHECK(celg_chunk_id_is_none(out));
    CELG_CHECK_EQ(celg_chunk_create(grid, NULL, &out), CELG_ERR_INVALID_ARG);
    d = celg_chunk_desc_default();
    CELG_CHECK_EQ(celg_chunk_create(NULL, &d, &out), CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_chunk_create(grid, &d, NULL));
    CELG_CHECK_EQ(celg_grid_chunk_count(grid), 2);

    CHECK_OK(celg_chunk_destroy(grid, id));
    CELG_CHECK_EQ(celg_group_chunk_count(grid, group), 0);
    const celg_chunk_id reused = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);
    CELG_CHECK_EQ(reused.index, id.index);
    const celg_chunk_id stale[] = {id, CELG_CHUNK_NONE, {99u, 1u}, {UINT32_MAX, 1u}, {0u, 1u}};
    for (size_t i = 0; i < sizeof stale / sizeof stale[0]; ++i) {
        const celg_chunk_id s = stale[i];
        size_t size = 9;
        CELG_CHECK(!celg_chunk_is_valid(grid, s));
        CELG_CHECK_EQ(celg_chunk_destroy(grid, s), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_chunk_get_info(grid, s, &info), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_chunk_get_spans(grid, s, &span, 1, &total), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK(celg_chunk_user_data(grid, s, &size) == NULL && size == 0);
        size = 9;
        CELG_CHECK(celg_chunk_user_data_mut(grid, s, &size) == NULL && size == 0);
        CELG_CHECK_EQ(celg_chunk_set_user_data(grid, s, "x", 1), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_chunk_set_cell_rect(grid, s, (celg_rect_i32){0, 0, 1, 1}),
                      CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_chunk_set_visible(grid, s, true), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_chunk_set_interactive(grid, s, true), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_EQ(celg_chunk_bring_to_front(grid, s), CELG_ERR_INVALID_HANDLE);
    }
    CELG_CHECK_EQ(celg_chunk_destroy(NULL, reused), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_chunk_get_info(grid, reused, NULL), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_chunk_get_info(NULL, reused, &info), CELG_ERR_INVALID_ARG);
    CELG_CHECK(!celg_chunk_is_valid(NULL, reused));
    CELG_CHECK_EQ(celg_grid_chunk_count(NULL), 0);
    celg_grid_destroy(grid);
}

static void test_user_data(void)
{
    tracker t = {0};
    const celg_grid_config config = tracked_config(&t);
    celg_grid *grid = NULL;
    celg_chunk_desc desc = celg_chunk_desc_default();
    celg_chunk_id id;
    char source[] = "hello";
    size_t size = 0;

    CHECK_OK(celg_grid_create(&config, &grid));
    desc.user_data = source;
    desc.user_data_size = sizeof source;
    CHECK_OK(celg_chunk_create(grid, &desc, &id));
    source[0] = 'J'; /* The chunk owns a copy. */
    const void *data = celg_chunk_user_data(grid, id, &size);
    CELG_CHECK(data != NULL && size == sizeof source && memcmp(data, "hello", size) == 0);
    CELG_CHECK_EQ((uintptr_t)data % alignof(celg_test_max_align_t), 0);
    CELG_CHECK(celg_chunk_user_data(grid, id, NULL) == data);
    CELG_CHECK(celg_chunk_user_data_mut(grid, id, &size) == data);
    ((char *)celg_chunk_user_data_mut(grid, id, NULL))[0] = 'c';
    CELG_CHECK(memcmp(celg_chunk_user_data(grid, id, NULL), "cello", 6) == 0);

    /* Failures leave data, size and pointer alone. */
    CELG_CHECK_EQ(celg_chunk_set_user_data(grid, id, NULL, 4), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_chunk_set_user_data(NULL, id, "x", 1), CELG_ERR_INVALID_ARG);
    t.fail_at = t.calls + 1;
    const size_t live = t.live;
    CELG_CHECK_EQ(celg_chunk_set_user_data(grid, id, "replacement", 12), CELG_ERR_OUT_OF_MEMORY);
    CELG_CHECK_EQ(t.live, live);
    CELG_CHECK(celg_chunk_user_data(grid, id, &size) == data && size == sizeof source);
    CELG_CHECK(memcmp(data, "cello", 6) == 0);

    /* The source may alias the buffer being replaced. */
    CHECK_OK(celg_chunk_set_user_data(grid, id, (const char *)data + 1, 5));
    data = celg_chunk_user_data(grid, id, &size);
    CELG_CHECK(size == 5 && memcmp(data, "ello", 5) == 0);
    CELG_CHECK_EQ((uintptr_t)data % alignof(celg_test_max_align_t), 0);
    CELG_CHECK_EQ(t.live, live);

    /* Size 0 stores nothing, whatever the pointer. */
    CHECK_OK(celg_chunk_set_user_data(grid, id, "ignored", 0));
    size = 9;
    CELG_CHECK(celg_chunk_user_data(grid, id, &size) == NULL && size == 0);
    CELG_CHECK_EQ(t.live, live - 1);
    CHECK_OK(celg_chunk_set_user_data(grid, id, NULL, 0));
    size = 9;
    CELG_CHECK(celg_chunk_user_data(NULL, id, &size) == NULL && size == 0);

    celg_chunk_id out = id;
    desc.user_data = NULL;
    desc.user_data_size = 3;
    CELG_CHECK_EQ(celg_chunk_create(grid, &desc, &out), CELG_ERR_INVALID_ARG);
    CELG_CHECK(celg_chunk_id_is_none(out));
    desc.user_data = source;
    desc.user_data_size = 0;
    CHECK_OK(celg_chunk_create(grid, &desc, &out));
    CELG_CHECK(celg_chunk_user_data(grid, out, &size) == NULL && size == 0);

    celg_grid_destroy(grid);
    CELG_CHECK_EQ(t.live, 0);
}

static void test_create_from_pixels(void)
{
    celg_grid *grid = make_grid(10, 10);
    celg_chunk_desc desc = celg_chunk_desc_default();
    celg_chunk_info info;
    celg_chunk_id id;
    const struct { float w, h; int32_t cw, ch; } cases[] = {
        {0.0f, 0.0f, 1, 1}, {1.0f, 15.9f, 1, 1}, {16.0f, 16.0f, 1, 1},
        {16.1f, 32.0f, 2, 2}, {33.0f, 48.5f, 3, 4}
    };

    desc.cell_rect = (celg_rect_i32){3, 4, -7, 0}; /* w and h are ignored. */
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        CHECK_OK(celg_chunk_create_from_pixels(grid, &desc, cases[i].w, cases[i].h, &id));
        CHECK_OK(celg_chunk_get_info(grid, id, &info));
        CHECK_RECT(info.cell_rect, 3, 4, cases[i].cw, cases[i].ch);
    }
    const float bad[] = {-0.5f, NAN, INFINITY, -INFINITY};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        celg_chunk_id out = id;
        CELG_CHECK_EQ(celg_chunk_create_from_pixels(grid, &desc, bad[i], 1.0f, &out),
                      CELG_ERR_INVALID_ARG);
        CELG_CHECK(celg_chunk_id_is_none(out));
        CELG_CHECK_EQ(celg_chunk_create_from_pixels(grid, &desc, 1.0f, bad[i], &out),
                      CELG_ERR_INVALID_ARG);
    }
    celg_chunk_id out = id;
    CELG_CHECK_EQ(celg_chunk_create_from_pixels(grid, &desc, 1e30f, 1.0f, &out),
                  CELG_ERR_OUT_OF_BOUNDS);
    CELG_CHECK(celg_chunk_id_is_none(out));
    /* 2^35 px / 16 px is 2^31 cells, one more than INT32_MAX. */
    CELG_CHECK_EQ(celg_chunk_create_from_pixels(grid, &desc, 1.0f, 34359738368.0f, &out),
                  CELG_ERR_OUT_OF_BOUNDS);
    CHECK_OK(celg_grid_resize(grid, 10, 10, 1e-30f, 1.0f)); /* Quotient overflows to Inf. */
    CELG_CHECK_EQ(celg_chunk_create_from_pixels(grid, &desc, 1e30f, 1.0f, &out),
                  CELG_ERR_OUT_OF_BOUNDS);
    CELG_CHECK_EQ(celg_chunk_create_from_pixels(NULL, &desc, 1.0f, 1.0f, &out),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_chunk_create_from_pixels(grid, NULL, 1.0f, 1.0f, &out),
                  CELG_ERR_INVALID_ARG);
    celg_grid_destroy(grid);
}

static void test_cursor(void)
{
    celg_grid *grid = make_grid(10, 10);
    const celg_chunk_desc desc = celg_chunk_desc_default();
    celg_cursor cursor;
    celg_chunk_info info;
    celg_chunk_id id;

    CELG_CHECK_EQ(celg_cursor_init(NULL, 0, 0, 1), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_init(&cursor, 0, 0, 0), CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_cursor_init(&cursor, 2, 3, 2));
    CELG_CHECK(cursor.pos.x == 2 && cursor.pos.y == 3 && cursor.origin.x == 2);
    CELG_CHECK(cursor.current_line_height == 0 && cursor.wrap_mode == CELG_WRAP_NONE);
    CELG_CHECK_EQ(cursor.advance_mode, CELG_LINE_ADVANCE_MAX_HEIGHT);
    CHECK_RECT(cursor.bounds, 0, 0, 0, 0);

    CHECK_OK(celg_cursor_put_cells(grid, &cursor, &desc, 2, 1, &id));
    CHECK_OK(celg_cursor_put_cells(grid, &cursor, &desc, 1, 5, &id));
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CHECK_RECT(info.cell_rect, 4, 3, 1, 5);
    CELG_CHECK(cursor.pos.x == 5 && cursor.pos.y == 3 && cursor.line_height == 2);
    CELG_CHECK_EQ(cursor.current_line_height, 5);

    /* FIXED ignores the 5 cells tall chunk, MAX_HEIGHT clears it. */
    celg_cursor tall = cursor;
    CHECK_OK(celg_cursor_newline(&tall));
    CELG_CHECK(tall.pos.x == 2 && tall.pos.y == 8);
    CELG_CHECK(tall.current_line_height == 0 && tall.line_height == 2);
    CHECK_OK(celg_cursor_newline(&tall)); /* An empty row is line_height tall. */
    CELG_CHECK_EQ(tall.pos.y, 10);
    CHECK_OK(celg_cursor_set_line_advance_mode(&cursor, CELG_LINE_ADVANCE_FIXED));
    CHECK_OK(celg_cursor_newline(&cursor));
    CELG_CHECK(cursor.pos.x == 2 && cursor.pos.y == 5 && cursor.current_line_height == 0);

    CELG_CHECK_EQ(celg_cursor_put_cells(NULL, &cursor, &desc, 1, 1, &id), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, NULL, &desc, 1, 1, &id), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &cursor, NULL, 1, 1, &id), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &cursor, &desc, 0, 1, NULL), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &cursor, &desc, 1, 0, NULL), CELG_ERR_INVALID_ARG);
    CELG_CHECK(cursor.pos.x == 2 && cursor.pos.y == 5);

    /* out_id is optional. */
    celg_cursor no_id = cursor;
    const size_t before = celg_grid_chunk_count(grid);
    CHECK_OK(celg_cursor_put_cells(grid, &no_id, &desc, 2, 3, NULL));
    CELG_CHECK_EQ(celg_grid_chunk_count(grid), before + 1);
    CELG_CHECK(no_id.pos.x == 4 && no_id.pos.y == 5 && no_id.current_line_height == 3);
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &cursor, &desc, 0, 1, &id), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &cursor, &desc, 1, 0, &id), CELG_ERR_INVALID_ARG);
    celg_chunk_desc bad_group = desc;
    bad_group.group = (celg_group_id){7u, 7u};
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &cursor, &bad_group, 1, 1, &id),
                  CELG_ERR_INVALID_HANDLE);
    CELG_CHECK(celg_chunk_id_is_none(id));
    CELG_CHECK(cursor.pos.x == 2 && cursor.pos.y == 5);

    CHECK_OK(celg_cursor_init(&cursor, INT32_MAX - 2, INT32_MAX - 1, 2));
    const size_t count = celg_grid_chunk_count(grid);
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &cursor, &desc, 3, 1, &id), CELG_ERR_OUT_OF_BOUNDS);
    CELG_CHECK_EQ(celg_grid_chunk_count(grid), count);
    CHECK_OK(celg_cursor_put_cells(grid, &cursor, &desc, 2, 1, &id));
    CELG_CHECK_EQ(cursor.pos.x, INT32_MAX);
    CELG_CHECK_EQ(celg_cursor_newline(&cursor), CELG_ERR_OUT_OF_BOUNDS);
    CELG_CHECK(cursor.pos.x == INT32_MAX && cursor.pos.y == INT32_MAX - 1);
    CELG_CHECK_EQ(celg_cursor_newline(NULL), CELG_ERR_INVALID_ARG);
    celg_grid_destroy(grid);
}

static void test_generation_rollover(void)
{
    celg_grid *grid = make_grid(10, 10);
    celg_group_id group = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, false);

    grid->groups[group.index - 1u].generation = UINT32_MAX;
    group.generation = UINT32_MAX;
    celg_chunk_id chunk = add_chunk(grid, group, 0, 0, 1, 1);
    grid->chunks[chunk.index - 1u].generation = UINT32_MAX;
    chunk.generation = UINT32_MAX;
    CELG_CHECK(celg_group_is_valid(grid, group) && celg_chunk_is_valid(grid, chunk));

    CHECK_OK(celg_group_destroy(grid, group));
    CELG_CHECK(!celg_group_is_valid(grid, group) && !celg_chunk_is_valid(grid, chunk));
    const celg_group_id group2 = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, false);
    const celg_chunk_id chunk2 = add_chunk(grid, group2, 0, 0, 1, 1);
    CELG_CHECK(group2.index == group.index && group2.generation == 1);
    CELG_CHECK(chunk2.index == chunk.index && chunk2.generation == 1);
    CELG_CHECK(!celg_group_is_valid(grid, group) && !celg_chunk_is_valid(grid, chunk));
    CELG_CHECK(!celg_chunk_is_valid(grid, (celg_chunk_id){chunk.index, 0u}));

    /* A dead slot must not validate even with its upcoming generation. */
    CHECK_OK(celg_chunk_destroy(grid, chunk2));
    CELG_CHECK(!celg_chunk_is_valid(grid, (celg_chunk_id){chunk2.index, 2u}));
    celg_grid_destroy(grid);
}

static void test_array_getters(void)
{
    celg_grid *grid = make_grid(10, 10);
    celg_group_id groups[3];
    celg_chunk_id chunks[3];
    celg_group_id group_out[4];
    celg_chunk_id chunk_out[4];
    celg_span spans[2];
    size_t total = 99;

    CHECK_OK(celg_grid_get_groups(grid, group_out, 0, &total)); /* Empty: 0 is enough. */
    CELG_CHECK_EQ(total, 0);
    for (int i = 0; i < 3; ++i) {
        groups[i] = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, false);
    }
    for (int i = 0; i < 3; ++i) {
        chunks[i] = add_chunk(grid, i == 1 ? CELG_GROUP_NONE : groups[0], i, 0, 1, 1);
    }

    CELG_CHECK_EQ(celg_grid_get_groups(NULL, NULL, 0, &total), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_get_groups(grid, NULL, 1, &total), CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_grid_get_groups(grid, NULL, 0, &total));
    CELG_CHECK_EQ(total, 3);
    CHECK_OK(celg_grid_get_groups(grid, NULL, 0, NULL));
    group_out[2] = CELG_GROUP_NONE;
    total = 0;
    CELG_CHECK_EQ(celg_grid_get_groups(grid, group_out, 2, &total), CELG_ERR_BUFFER_TOO_SMALL);
    CELG_CHECK(total == 3 && celg_group_id_eq(group_out[1], groups[1]));
    CELG_CHECK(celg_group_id_is_none(group_out[2]));
    CELG_CHECK_EQ(celg_grid_get_groups(grid, group_out, 0, NULL), CELG_ERR_BUFFER_TOO_SMALL);
    CHECK_OK(celg_grid_get_groups(grid, group_out, 4, &total));
    CELG_CHECK(total == 3 && celg_group_id_eq(group_out[2], groups[2]));

    CELG_CHECK_EQ(celg_grid_get_chunks(NULL, NULL, 0, &total), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_get_chunks(grid, NULL, 1, &total), CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_grid_get_chunks(grid, NULL, 0, &total));
    CELG_CHECK_EQ(total, 3);
    CELG_CHECK_EQ(celg_grid_get_chunks(grid, chunk_out, 2, &total), CELG_ERR_BUFFER_TOO_SMALL);
    CHECK_OK(celg_grid_get_chunks(grid, chunk_out, 3, NULL));
    CELG_CHECK(celg_chunk_id_eq(chunk_out[2], chunks[2]));

    CELG_CHECK_EQ(celg_group_get_chunks(NULL, groups[0], NULL, 0, &total), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_group_get_chunks(grid, groups[0], NULL, 1, &total), CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_group_get_chunks(grid, groups[0], NULL, 0, &total));
    CELG_CHECK_EQ(total, 2);
    CELG_CHECK_EQ(celg_group_get_chunks(grid, groups[0], chunk_out, 1, &total),
                  CELG_ERR_BUFFER_TOO_SMALL);
    CELG_CHECK(total == 2 && celg_chunk_id_eq(chunk_out[0], chunks[0]));
    CHECK_OK(celg_group_get_chunks(grid, groups[0], chunk_out, 2, &total));
    CELG_CHECK(celg_chunk_id_eq(chunk_out[1], chunks[2]));
    CHECK_OK(celg_group_get_chunks(grid, groups[1], chunk_out, 2, &total));
    CELG_CHECK_EQ(total, 0);

    CELG_CHECK_EQ(celg_chunk_get_spans(NULL, chunks[0], spans, 2, &total), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_chunk_get_spans(grid, chunks[0], NULL, 1, &total), CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_chunk_get_spans(grid, chunks[0], NULL, 0, &total));
    CELG_CHECK_EQ(total, 1);
    CELG_CHECK_EQ(celg_chunk_get_spans(grid, chunks[0], spans, 0, &total),
                  CELG_ERR_BUFFER_TOO_SMALL);
    CHECK_OK(celg_chunk_get_spans(grid, chunks[0], spans, 2, NULL));
    celg_grid_destroy(grid);
}

/* --- Allocator ------------------------------------------------------------------------- */

/* Runs a workload that hits every allocation site, including slot growth.
   Returns false if an allocation failed along the way. */
static bool run_workload(tracker *t)
{
    const celg_grid_config config = tracked_config(t);
    celg_grid *grid = (celg_grid *)(void *)t;
    bool complete = true;
    const celg_status created = celg_grid_create(&config, &grid);

    if (created != CELG_OK) {
        CELG_CHECK_EQ(created, CELG_ERR_OUT_OF_MEMORY);
        CELG_CHECK(grid == NULL);
        return false;
    }
    for (int i = 0; i < 40; ++i) {
        const celg_group_desc group_desc = celg_group_desc_default();
        celg_chunk_desc desc = celg_chunk_desc_default();
        celg_group_id group = {5u, 5u};
        celg_chunk_id chunk = {5u, 5u};
        const size_t groups = celg_grid_group_count(grid);
        const size_t chunks = celg_grid_chunk_count(grid);

        celg_status status = celg_group_create(grid, &group_desc, &group);
        if (status != CELG_OK) {
            CELG_CHECK_EQ(status, CELG_ERR_OUT_OF_MEMORY);
            CELG_CHECK(celg_group_id_is_none(group));
            CELG_CHECK_EQ(celg_grid_group_count(grid), groups);
            complete = false;
        }
        desc.group = group;
        desc.user_data = &i;
        desc.user_data_size = sizeof i;
        status = celg_chunk_create(grid, &desc, &chunk);
        if (status != CELG_OK) {
            CELG_CHECK_EQ(status, CELG_ERR_OUT_OF_MEMORY);
            CELG_CHECK(celg_chunk_id_is_none(chunk));
            CELG_CHECK_EQ(celg_grid_chunk_count(grid), chunks);
            complete = false;
        } else if (i % 3 == 0) {
            const long long bigger = i;
            status = celg_chunk_set_user_data(grid, chunk, &bigger, sizeof bigger);
            if (status != CELG_OK) {
                CELG_CHECK_EQ(status, CELG_ERR_OUT_OF_MEMORY);
                CELG_CHECK_EQ(*(const int *)celg_chunk_user_data(grid, chunk, NULL), i);
                complete = false;
            }
        } else if (i % 3 == 1) {
            CHECK_OK(celg_chunk_destroy(grid, chunk));
        }
    }
    celg_grid_clear(grid);
    celg_grid_destroy(grid);
    return complete;
}

static void test_allocator_accounting(void)
{
    /* Fail each allocation in turn until the workload survives. */
    size_t fail_at = 1;
    for (;; ++fail_at) {
        tracker t = {.fail_at = fail_at};
        const bool complete = run_workload(&t);
        CELG_CHECK_EQ(t.live, 0);
        if (complete) {
            CELG_CHECK(t.calls < fail_at);
            break;
        }
    }
    CELG_CHECK(fail_at > 40);

    /* Clear releases user data but keeps the three long-lived blocks. */
    tracker t = {0};
    const celg_grid_config config = tracked_config(&t);
    celg_grid *grid = NULL;
    CHECK_OK(celg_grid_create(&config, &grid));
    CELG_CHECK_EQ(t.live, 1);
    celg_chunk_desc desc = celg_chunk_desc_default();
    desc.group = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, false);
    desc.user_data = &desc;
    desc.user_data_size = sizeof desc;
    CHECK_OK(celg_chunk_create(grid, &desc, NULL));
    CELG_CHECK_EQ(t.live, 4);
    celg_grid_clear(grid);
    CELG_CHECK_EQ(t.live, 3);
    celg_grid_destroy(grid);
    CELG_CHECK_EQ(t.live, 0);

    /* Slot array size overflow is reported without calling the allocator. */
    uint32_t capacity = UINT32_MAX / 2u;
    int dummy = 0;
    const celg_allocator allocator = tracked_config(&t).allocator;
    const size_t calls = t.calls;
    CELG_CHECK(celg_internal_grow(&allocator, &dummy, &capacity, SIZE_MAX / 1024u) == NULL);
    capacity = UINT32_MAX;
    CELG_CHECK(celg_internal_grow(&allocator, &dummy, &capacity, 1) == NULL);
    CELG_CHECK_EQ(t.calls, calls);
}

/* --- Hit testing ------------------------------------------------------------------------ */

static void test_pixel_to_cell(void)
{
    celg_grid *grid = make_grid(10, 5);
    celg_cell_pos cell = {-7, -7};
    celg_hit_result hit;

    CHECK_OK(celg_pixel_to_cell(grid, 0.0f, 0.0f, &cell));
    CELG_CHECK(cell.x == 0 && cell.y == 0);
    CHECK_OK(celg_pixel_to_cell(grid, 159.9f, 79.9f, &cell));
    CELG_CHECK(cell.x == 9 && cell.y == 4);
    CHECK_OK(celg_pixel_to_cell(grid, 16.0f, 15.99f, &cell));
    CELG_CHECK(cell.x == 1 && cell.y == 0);
    CELG_CHECK_EQ(celg_pixel_to_cell(NULL, 0.0f, 0.0f, &cell), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_pixel_to_cell(grid, 0.0f, 0.0f, NULL), CELG_ERR_INVALID_ARG);

    const float outside[] = {-0.01f, 160.0f, 1e30f, NAN, INFINITY, -INFINITY};
    for (size_t i = 0; i < sizeof outside / sizeof outside[0]; ++i) {
        CELG_CHECK_EQ(celg_pixel_to_cell(grid, outside[i], 0.0f, &cell), CELG_ERR_OUT_OF_BOUNDS);
        CELG_CHECK_EQ(celg_pixel_to_cell(grid, 0.0f, outside[i], &cell), CELG_ERR_OUT_OF_BOUNDS);
        CHECK_OK(celg_hit_test_pixel(grid, outside[i], 0.0f, &hit));
        CELG_CHECK_EQ(hit.kind, CELG_HIT_NONE);
        CELG_CHECK(hit.cell.x == 0 && hit.cell.y == 0);
    }
    CELG_CHECK_EQ(celg_hit_test_pixel(NULL, 0.0f, 0.0f, &hit), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_hit_test_pixel(grid, 0.0f, 0.0f, NULL), CELG_ERR_INVALID_ARG);

    /* Conversion limits: a huge grid with tiny cells. */
    CHECK_OK(celg_grid_resize(grid, INT32_MAX, INT32_MAX, 1e-30f, 1.0f));
    CELG_CHECK_EQ(celg_pixel_to_cell(grid, 1e30f, 0.0f, &cell), CELG_ERR_OUT_OF_BOUNDS);
    CELG_CHECK_EQ(celg_pixel_to_cell(grid, 0.0f, 2147483648.0f, &cell), CELG_ERR_OUT_OF_BOUNDS);
    CHECK_OK(celg_pixel_to_cell(grid, 0.0f, 2147483520.0f, &cell));
    CELG_CHECK_EQ(cell.y, 2147483520);
    celg_grid_destroy(grid);
}

static void test_hit_priority(void)
{
    celg_grid *grid = make_grid(20, 10);
    celg_hit_result hit;

    CELG_CHECK_EQ(celg_hit_test_cell(NULL, 0, 0, &hit), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_hit_test_cell(grid, 0, 0, NULL), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(hit_at(grid, -1, 0).kind, CELG_HIT_NONE);
    CELG_CHECK_EQ(hit_at(grid, 20, 0).kind, CELG_HIT_NONE);
    CELG_CHECK_EQ(hit_at(grid, 0, 10).kind, CELG_HIT_NONE);
    CELG_CHECK_EQ(hit_at(grid, INT32_MIN, INT32_MAX).kind, CELG_HIT_NONE);
    CELG_CHECK_EQ(hit_at(grid, 19, 9).kind, CELG_HIT_EMPTY_CELL);

    /* Ungrouped: placement order, both policies, half-open edges. */
    const celg_chunk_id a = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 3, 1);
    const celg_chunk_id b = add_chunk(grid, CELG_GROUP_NONE, 2, 0, 3, 1);
    check_chunk_hit(grid, 1, 0, a);
    check_chunk_hit(grid, 2, 0, b);
    CELG_CHECK_EQ(hit_at(grid, 5, 0).kind, CELG_HIT_EMPTY_CELL);
    CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_EARLIER_WINS));
    check_chunk_hit(grid, 2, 0, a);
    CHECK_OK(celg_chunk_bring_to_front(grid, a));
    check_chunk_hit(grid, 2, 0, b);
    CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_LATER_WINS));
    check_chunk_hit(grid, 2, 0, a);

    /* Hidden and non-interactive chunks let the hit through. */
    CHECK_OK(celg_chunk_set_interactive(grid, a, false));
    check_chunk_hit(grid, 2, 0, b);
    CHECK_OK(celg_chunk_set_visible(grid, b, false));
    CELG_CHECK_EQ(hit_at(grid, 2, 0).kind, CELG_HIT_EMPTY_CELL);
    celg_grid_clear(grid);

    /* An opaque window blocks an older window on the same layer, including
       chunks added to the older one later. */
    const celg_group_id back = add_group(grid, (celg_rect_i32){0, 0, 10, 10}, 0, true);
    const celg_group_id front = add_group(grid, (celg_rect_i32){5, 0, 10, 10}, 0, true);
    const celg_chunk_id front_item = add_chunk(grid, front, 6, 1, 2, 1);
    const celg_chunk_id back_item = add_chunk(grid, back, 0, 1, 10, 1);
    check_chunk_hit(grid, 4, 1, back_item);
    check_background_hit(grid, 5, 1, front);
    check_chunk_hit(grid, 6, 1, front_item);
    check_background_hit(grid, 0, 0, back);
    CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_EARLIER_WINS));
    check_chunk_hit(grid, 6, 1, back_item);
    check_background_hit(grid, 6, 2, back);
    CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_LATER_WINS));
    CHECK_OK(celg_group_bring_to_front(grid, back));
    check_chunk_hit(grid, 6, 1, back_item);

    /* Layer beats order; the same group prefers chunks over background under
       either policy. */
    CHECK_OK(celg_group_set_layer(grid, front, 1));
    check_chunk_hit(grid, 6, 1, front_item);
    CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_EARLIER_WINS));
    check_chunk_hit(grid, 6, 1, front_item);
    CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_LATER_WINS));
    CHECK_OK(celg_group_set_opaque(grid, front, false));
    check_chunk_hit(grid, 5, 1, back_item);
    CHECK_OK(celg_group_set_visible(grid, front, false));
    check_chunk_hit(grid, 6, 1, back_item);

    /* Ungrouped chunks sit on layer 0 and order against groups by sequence. */
    const celg_chunk_id loose = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 2);
    check_chunk_hit(grid, 0, 1, loose);
    CHECK_OK(celg_group_bring_to_front(grid, back));
    check_background_hit(grid, 0, 0, back);
    CHECK_OK(celg_group_set_layer(grid, back, -1));
    check_chunk_hit(grid, 0, 0, loose);

    /* Hits carry the element range. */
    celg_chunk_desc desc = celg_chunk_desc_default();
    desc.cell_rect = (celg_rect_i32){15, 5, 1, 1};
    desc.elem_offset = 3;
    desc.elem_length = 4;
    desc.group = back;
    CHECK_OK(celg_chunk_create(grid, &desc, NULL));
    hit = hit_at(grid, 15, 5);
    CELG_CHECK(hit.span_index == 0 && hit.elem_offset == 3 && hit.elem_length == 4);
    CELG_CHECK(celg_group_id_eq(hit.group, back));

    /* Rectangles reaching past INT32_MAX do not overflow. */
    const celg_chunk_id huge =
        add_chunk(grid, CELG_GROUP_NONE, 19, 9, INT32_MAX, INT32_MAX);
    check_chunk_hit(grid, 19, 9, huge);
    celg_grid_destroy(grid);
}

static void test_hit_all(void)
{
    celg_grid *grid = make_grid(10, 10);
    celg_hit_result hits[8];
    size_t total = 99;

    const celg_group_id low = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, true);
    const celg_group_id high = add_group(grid, (celg_rect_i32){0, 0, 5, 5}, 7, true);
    const celg_chunk_id low_1 = add_chunk(grid, low, 0, 0, 2, 2);
    const celg_chunk_id high_1 = add_chunk(grid, high, 0, 0, 1, 1);
    const celg_chunk_id low_2 = add_chunk(grid, low, 0, 0, 1, 1);
    const celg_chunk_id loose = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);

    CHECK_OK(celg_hit_test_cell_all(grid, 0, 0, hits, 8, &total));
    CELG_CHECK_EQ(total, 6);
    CELG_CHECK(celg_chunk_id_eq(hits[0].chunk, high_1));
    CELG_CHECK(hits[1].kind == CELG_HIT_GROUP_BACKGROUND && celg_group_id_eq(hits[1].group, high));
    CELG_CHECK(celg_chunk_id_eq(hits[2].chunk, loose));
    CELG_CHECK(celg_chunk_id_eq(hits[3].chunk, low_2));
    CELG_CHECK(celg_chunk_id_eq(hits[4].chunk, low_1));
    CELG_CHECK(hits[5].kind == CELG_HIT_GROUP_BACKGROUND && celg_group_id_eq(hits[5].group, low));

    /* A short buffer gets the best hits, not the first ones found. */
    for (size_t capacity = 0; capacity < 6; ++capacity) {
        celg_hit_result few[8];
        memset(few, 0, sizeof few);
        total = 0;
        CELG_CHECK_EQ(celg_hit_test_cell_all(grid, 0, 0, few, capacity, &total),
                      CELG_ERR_BUFFER_TOO_SMALL);
        CELG_CHECK_EQ(total, 6);
        for (size_t i = 0; i < capacity; ++i) {
            CELG_CHECK_EQ(few[i].kind, hits[i].kind);
            CELG_CHECK(celg_chunk_id_eq(few[i].chunk, hits[i].chunk));
            CELG_CHECK(celg_group_id_eq(few[i].group, hits[i].group));
        }
        CELG_CHECK_EQ(few[capacity].kind, CELG_HIT_NONE);
    }
    CHECK_OK(celg_hit_test_cell_all(grid, 0, 0, NULL, 0, &total));
    CELG_CHECK_EQ(total, 6);

    CHECK_OK(celg_group_set_opaque(grid, low, false));
    CHECK_OK(celg_hit_test_cell_all(grid, 9, 9, hits, 8, &total)); /* No EMPTY_CELL entry. */
    CELG_CHECK_EQ(total, 0);
    total = 5;
    CHECK_OK(celg_hit_test_cell_all(grid, -1, 0, hits, 8, &total));
    CELG_CHECK_EQ(total, 0);
    CHECK_OK(celg_hit_test_cell_all(grid, 10, 0, NULL, 0, NULL));
    CELG_CHECK_EQ(celg_hit_test_cell_all(NULL, 0, 0, hits, 8, &total), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_hit_test_cell_all(grid, 0, 0, NULL, 1, &total), CELG_ERR_INVALID_ARG);
    celg_grid_destroy(grid);
}

/* --- Navigation ---------------------------------------------------------------------------- */

static const int32_t DIR_DX[8] = {0, 1, 1, 1, 0, -1, -1, -1};
static const int32_t DIR_DY[8] = {-1, -1, 0, 1, 1, 1, 0, -1};

static void test_nav_basics(void)
{
    celg_grid *grid = make_grid(4, 4);
    celg_nav_options options = celg_nav_options_default();
    celg_nav_result r;
    int32_t dx;
    int32_t dy;
    const celg_cell_pos origin = {1, 1};
    const celg_chunk_id id = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);

    CELG_CHECK(options.scope == CELG_NAV_SCOPE_ALL && celg_group_id_is_none(options.group));
    CELG_CHECK(!options.wrap && options.respect_occlusion);
    CELG_CHECK(options.filter == NULL && options.filter_ctx == NULL);
    for (int d = 0; d < 8; ++d) {
        CHECK_OK(celg_dir_delta((celg_dir)d, &dx, &dy));
        CELG_CHECK(dx == DIR_DX[d] && dy == DIR_DY[d]);
    }
    CELG_CHECK_EQ(celg_dir_delta((celg_dir)8, &dx, &dy), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_dir_delta(CELG_DIR_N, NULL, &dy), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_dir_delta(CELG_DIR_N, &dx, NULL), CELG_ERR_INVALID_ARG);

    CELG_CHECK_EQ(celg_nav_step_cell(NULL, origin, CELG_DIR_N, NULL, &r), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_nav_step_cell(grid, origin, CELG_DIR_N, NULL, NULL), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_nav_step_cell(grid, origin, (celg_dir)8, NULL, &r), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_nav_move_chunk(NULL, id, CELG_DIR_N, NULL, &r), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_nav_move_chunk(grid, id, CELG_DIR_N, NULL, NULL), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_nav_move_chunk(grid, id, (celg_dir)8, NULL, &r), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_nav_move_chunk(grid, CELG_CHUNK_NONE, CELG_DIR_N, NULL, &r),
                  CELG_ERR_INVALID_HANDLE);
    CELG_CHECK_EQ(celg_nav_move_from_cell(NULL, origin, CELG_DIR_N, NULL, &r), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_nav_move_from_cell(grid, origin, CELG_DIR_N, NULL, NULL), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_nav_move_from_cell(grid, origin, (celg_dir)8, NULL, &r), CELG_ERR_INVALID_ARG);

    options.scope = (celg_nav_scope)2;
    CELG_CHECK_EQ(celg_nav_step_cell(grid, origin, CELG_DIR_N, &options, &r), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_nav_move_chunk(grid, id, CELG_DIR_N, &options, &r), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_nav_move_from_cell(grid, origin, CELG_DIR_N, &options, &r),
                  CELG_ERR_INVALID_ARG);

    /* NONE as group scope is only meaningful for move_chunk. */
    options.scope = CELG_NAV_SCOPE_GROUP;
    CELG_CHECK_EQ(celg_nav_step_cell(grid, origin, CELG_DIR_N, &options, &r),
                  CELG_ERR_INVALID_HANDLE);
    CELG_CHECK_EQ(celg_nav_move_from_cell(grid, origin, CELG_DIR_N, &options, &r),
                  CELG_ERR_INVALID_HANDLE);
    CHECK_OK(celg_nav_move_chunk(grid, id, CELG_DIR_N, &options, &r));
    check_not_found(&r);
    options.group = (celg_group_id){3u, 1u};
    CELG_CHECK_EQ(celg_nav_move_chunk(grid, id, CELG_DIR_N, &options, &r),
                  CELG_ERR_INVALID_HANDLE);
    celg_grid_destroy(grid);
}

static void test_nav_step_cell(void)
{
    celg_grid *grid = make_grid(5, 4);
    celg_nav_options options = celg_nav_options_default();
    celg_nav_result r;
    const celg_chunk_id item = add_chunk(grid, CELG_GROUP_NONE, 3, 2, 1, 1);

    for (int d = 0; d < 8; ++d) {
        CHECK_OK(celg_nav_step_cell(grid, (celg_cell_pos){1, 1}, (celg_dir)d, NULL, &r));
        CELG_CHECK(r.found && !r.wrapped && r.hit == CELG_HIT_EMPTY_CELL);
        CELG_CHECK(r.cell.x == 1 + DIR_DX[d] && r.cell.y == 1 + DIR_DY[d]);
    }
    CHECK_OK(celg_nav_step_cell(grid, (celg_cell_pos){2, 1}, CELG_DIR_SE, NULL, &r));
    check_moved(&r, item, false);

    CHECK_OK(celg_nav_step_cell(grid, (celg_cell_pos){0, 0}, CELG_DIR_NW, NULL, &r));
    check_not_found(&r);
    options.wrap = true;
    CHECK_OK(celg_nav_step_cell(grid, (celg_cell_pos){0, 0}, CELG_DIR_NW, &options, &r));
    CELG_CHECK(r.found && r.wrapped && r.cell.x == 4 && r.cell.y == 3);
    CHECK_OK(celg_nav_step_cell(grid, (celg_cell_pos){4, 2}, CELG_DIR_E, &options, &r));
    CELG_CHECK(r.found && r.wrapped && r.cell.x == 0 && r.cell.y == 2);
    CHECK_OK(celg_nav_step_cell(grid, (celg_cell_pos){1, 2}, CELG_DIR_E, &options, &r));
    CELG_CHECK(r.found && !r.wrapped);
    CHECK_OK(celg_nav_step_cell(
        grid, (celg_cell_pos){INT32_MAX, INT32_MIN}, CELG_DIR_NE, &options, &r));
    CELG_CHECK(r.found && r.wrapped);
    CELG_CHECK_EQ(r.cell.x, 3); /* 2^31 mod 5 */
    CELG_CHECK_EQ(r.cell.y, 3); /* (-2^31 - 1) mod 4 */

    /* Group scope is clipped to the grid before wrapping. */
    options.scope = CELG_NAV_SCOPE_GROUP;
    options.group = add_group(grid, (celg_rect_i32){2, -3, 100, 5}, 0, true);
    CHECK_OK(celg_nav_step_cell(grid, (celg_cell_pos){4, 0}, CELG_DIR_E, &options, &r));
    CELG_CHECK(r.found && r.wrapped && r.cell.x == 2 && r.cell.y == 0);
    CELG_CHECK(r.hit == CELG_HIT_GROUP_BACKGROUND && celg_group_id_eq(r.group, options.group));
    CHECK_OK(celg_nav_step_cell(grid, (celg_cell_pos){3, 0}, CELG_DIR_N, &options, &r));
    CELG_CHECK(r.found && r.wrapped && r.cell.x == 3 && r.cell.y == 1);
    options.wrap = false;
    CHECK_OK(celg_nav_step_cell(grid, (celg_cell_pos){3, 1}, CELG_DIR_S, &options, &r));
    check_not_found(&r);

    options.wrap = true;
    CHECK_OK(celg_group_set_bounds(grid, options.group, (celg_rect_i32){50, 50, 2, 2}));
    CHECK_OK(celg_nav_step_cell(grid, (celg_cell_pos){50, 50}, CELG_DIR_E, &options, &r));
    check_not_found(&r);
    celg_grid_destroy(grid);
}

static bool reject_one(const celg_grid *grid, celg_chunk_id chunk, void *ctx)
{
    (void)grid;
    return !celg_chunk_id_eq(chunk, *(const celg_chunk_id *)ctx);
}

static void test_nav_move_chunk(void)
{
    celg_grid *grid = make_grid(30, 30);
    celg_nav_options options = celg_nav_options_default();
    celg_nav_result r;

    /* A ring of eight neighbours plus the centre. */
    const celg_chunk_id centre = add_chunk(grid, CELG_GROUP_NONE, 15, 15, 1, 1);
    celg_chunk_id ring[8];
    for (int d = 0; d < 8; ++d) {
        ring[d] = add_chunk(grid, CELG_GROUP_NONE, 15 + 5 * DIR_DX[d], 15 + 5 * DIR_DY[d], 1, 1);
    }
    for (int d = 0; d < 8; ++d) {
        CHECK_OK(celg_nav_move_chunk(grid, centre, (celg_dir)d, NULL, &r));
        check_moved(&r, ring[d], false);
        CELG_CHECK(r.cell.x == 15 + 5 * DIR_DX[d] && r.cell.y == 15 + 5 * DIR_DY[d]);
        CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){15, 15}, (celg_dir)d, NULL, &r));
        check_moved(&r, ring[d], false); /* The chunk under the cell is excluded. */
        CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){15, 16}, CELG_DIR_N, NULL, &r));
        check_moved(&r, centre, false);
    }

    /* Filter and visibility conditions fall back to the next best chunk. */
    options.filter = reject_one;
    options.filter_ctx = &ring[CELG_DIR_E];
    CHECK_OK(celg_nav_move_chunk(grid, centre, CELG_DIR_E, &options, &r));
    CELG_CHECK(r.found && !celg_chunk_id_eq(r.chunk, ring[CELG_DIR_E]));
    /* NE and SE tie; the later one wins by default, the earlier one otherwise. */
    check_moved(&r, ring[CELG_DIR_SE], false);
    CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_EARLIER_WINS));
    CHECK_OK(celg_nav_move_chunk(grid, centre, CELG_DIR_E, &options, &r));
    check_moved(&r, ring[CELG_DIR_NE], false);
    CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_LATER_WINS));
    CHECK_OK(celg_chunk_set_interactive(grid, ring[CELG_DIR_W], false));
    CHECK_OK(celg_chunk_set_visible(grid, ring[CELG_DIR_SW], false));
    CHECK_OK(celg_nav_move_chunk(grid, centre, CELG_DIR_W, NULL, &r));
    check_moved(&r, ring[CELG_DIR_NW], false);
    celg_grid_clear(grid);

    /* Tier 0 (row overlap) beats a much closer diagonal chunk. */
    const celg_chunk_id from = add_chunk(grid, CELG_GROUP_NONE, 0, 10, 2, 2);
    const celg_chunk_id near_diagonal = add_chunk(grid, CELG_GROUP_NONE, 3, 12, 1, 1);
    const celg_chunk_id far_aligned = add_chunk(grid, CELG_GROUP_NONE, 28, 11, 1, 1);
    CHECK_OK(celg_nav_move_chunk(grid, from, CELG_DIR_E, NULL, &r));
    check_moved(&r, far_aligned, false);
    CHECK_OK(celg_chunk_destroy(grid, far_aligned));
    CHECK_OK(celg_nav_move_chunk(grid, from, CELG_DIR_E, NULL, &r));
    check_moved(&r, near_diagonal, false);

    /* Wrapping: east from the last column lands on the first. */
    CHECK_OK(celg_nav_move_chunk(grid, near_diagonal, CELG_DIR_E, NULL, &r));
    check_not_found(&r);
    options = celg_nav_options_default();
    options.wrap = true;
    CHECK_OK(celg_nav_move_chunk(grid, near_diagonal, CELG_DIR_E, &options, &r));
    check_moved(&r, from, true);
    CHECK_OK(celg_chunk_destroy(grid, from));
    CHECK_OK(celg_nav_move_chunk(grid, near_diagonal, CELG_DIR_E, &options, &r));
    check_not_found(&r); /* Never wraps onto itself. */
    celg_grid_destroy(grid);
}

static void test_nav_groups_and_occlusion(void)
{
    celg_grid *grid = make_grid(20, 20);
    celg_nav_options options = celg_nav_options_default();
    celg_nav_result r;

    /* A three-item menu next to a loose chunk in the same column. */
    const celg_group_id menu = add_group(grid, (celg_rect_i32){2, 2, 6, 5}, 1, true);
    celg_chunk_id items[3];
    for (int i = 0; i < 3; ++i) {
        items[i] = add_chunk(grid, menu, 3, 3 + i, 4, 1);
    }
    const celg_chunk_id below = add_chunk(grid, CELG_GROUP_NONE, 3, 15, 4, 1);

    CHECK_OK(celg_nav_move_chunk(grid, items[2], CELG_DIR_S, NULL, &r));
    check_moved(&r, below, false);
    options.scope = CELG_NAV_SCOPE_GROUP; /* group NONE: the group of `from`. */
    CHECK_OK(celg_nav_move_chunk(grid, items[0], CELG_DIR_S, &options, &r));
    check_moved(&r, items[1], false);
    CELG_CHECK(celg_group_id_eq(r.group, menu));
    CHECK_OK(celg_nav_move_chunk(grid, items[2], CELG_DIR_S, &options, &r));
    check_not_found(&r);
    options.wrap = true;
    CHECK_OK(celg_nav_move_chunk(grid, items[2], CELG_DIR_S, &options, &r));
    check_moved(&r, items[0], true);
    CHECK_OK(celg_nav_move_chunk(grid, items[0], CELG_DIR_N, &options, &r));
    check_moved(&r, items[2], true);
    options.wrap = false;
    options.group = menu;
    CHECK_OK(celg_nav_move_chunk(grid, below, CELG_DIR_N, &options, &r));
    check_moved(&r, items[2], false);
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){4, 2}, CELG_DIR_S, &options, &r));
    check_moved(&r, items[0], false);
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){-5, 4}, CELG_DIR_E, &options, &r));
    check_moved(&r, items[1], false);
    /* An ungrouped origin with group NONE searches the whole grid. */
    options.group = CELG_GROUP_NONE;
    CHECK_OK(celg_nav_move_chunk(grid, below, CELG_DIR_N, &options, &r));
    check_moved(&r, items[2], false);

    /* Fully covered chunks are skipped; one exposed cell is enough. */
    const celg_chunk_id hidden = add_chunk(grid, CELG_GROUP_NONE, 2, 6, 6, 1);
    options = celg_nav_options_default();
    CHECK_OK(celg_nav_move_chunk(grid, items[2], CELG_DIR_S, &options, &r));
    check_moved(&r, below, false);
    options.respect_occlusion = false;
    CHECK_OK(celg_nav_move_chunk(grid, items[2], CELG_DIR_S, &options, &r));
    check_moved(&r, hidden, false);
    options.respect_occlusion = true;
    CHECK_OK(celg_chunk_set_cell_rect(grid, hidden, (celg_rect_i32){2, 6, 7, 1}));
    CHECK_OK(celg_nav_move_chunk(grid, items[2], CELG_DIR_S, &options, &r));
    check_moved(&r, hidden, false);

    /* Off-grid chunks are never exposed but count without occlusion checks. */
    const celg_chunk_id outside = add_chunk(grid, CELG_GROUP_NONE, 3, 25, 4, 1);
    CHECK_OK(celg_nav_move_chunk(grid, below, CELG_DIR_S, &options, &r));
    check_not_found(&r);
    options.respect_occlusion = false;
    CHECK_OK(celg_nav_move_chunk(grid, below, CELG_DIR_S, &options, &r));
    check_moved(&r, outside, false);

    /* A hidden group takes its chunks out of the running. */
    CHECK_OK(celg_group_set_visible(grid, menu, false));
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){4, 0}, CELG_DIR_S, NULL, &r));
    check_moved(&r, hidden, false);

    /* An off-grid scope group has nothing to wrap around. */
    CHECK_OK(celg_group_set_visible(grid, menu, true));
    CHECK_OK(celg_group_set_bounds(grid, menu, (celg_rect_i32){100, 100, 5, 5}));
    options = celg_nav_options_default();
    options.scope = CELG_NAV_SCOPE_GROUP;
    options.wrap = true;
    CHECK_OK(celg_nav_move_chunk(grid, items[2], CELG_DIR_S, &options, &r));
    check_not_found(&r);
    celg_grid_destroy(grid);
}

/* Side-by-side covers of different heights leave a gap under the shorter one,
   above a base that covers the rest of the target. */
static void test_nav_occlusion_gaps(void)
{
    const struct { int32_t left_h, right_h; bool exposed; } cases[] = {
        {2, 1, true}, {1, 2, true}, {1, 1, true}, {2, 2, false}, {3, 2, false}, {2, 3, false}
    };

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        celg_grid *grid = make_grid(10, 10);
        celg_nav_options options = celg_nav_options_default();
        celg_nav_result r;
        const celg_group_id group = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, false);
        const celg_chunk_id target = add_chunk(grid, group, 2, 2, 4, 3);

        (void)add_chunk(grid, CELG_GROUP_NONE, 2, 2, 2, cases[i].left_h);
        (void)add_chunk(grid, CELG_GROUP_NONE, 4, 2, 2, cases[i].right_h);
        (void)add_chunk(grid, CELG_GROUP_NONE, 2, 4, 4, 1);
        options.scope = CELG_NAV_SCOPE_GROUP;
        options.group = group;
        CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){3, 0}, CELG_DIR_S, &options, &r));
        if (cases[i].exposed) {
            check_moved(&r, target, false);
        } else {
            check_not_found(&r);
        }
        celg_grid_destroy(grid);
    }
}

static void test_nav_extremes(void)
{
    celg_grid *grid = make_grid(INT32_MAX, INT32_MAX);
    celg_nav_options options = celg_nav_options_default();
    celg_nav_result r;

    /* From the far west, `wraps` has primary = 2^32, whose square is 0 modulo
       2^64: truncated arithmetic would prefer it over the nearer chunk. */
    const celg_chunk_id west = add_chunk(grid, CELG_GROUP_NONE, INT32_MIN, 0, 1, 1);
    const celg_chunk_id nearer = add_chunk(grid, CELG_GROUP_NONE, -1000, 0, 1, 1);
    const celg_chunk_id wraps = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);
    options.respect_occlusion = false;
    CHECK_OK(celg_nav_move_chunk(grid, west, CELG_DIR_E, &options, &r));
    check_moved(&r, nearer, false);

    /* Scores 2^64 and 2^64 + 4: the difference is only in the low word. */
    const celg_chunk_id level = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);
    CHECK_OK(celg_chunk_destroy(grid, nearer));
    CHECK_OK(celg_chunk_set_cell_rect(grid, wraps, (celg_rect_i32){0, 0, 1, 2}));
    CHECK_OK(celg_chunk_bring_to_front(grid, wraps));
    CHECK_OK(celg_nav_move_chunk(grid, west, CELG_DIR_E, &options, &r));
    check_moved(&r, level, false);

    /* Corner to corner in every direction, with and without wrapping. */
    const celg_rect_i32 corners[] = {
        {INT32_MIN, INT32_MIN, 1, 1},
        {INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX},
        {INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX},
        {INT32_MAX, INT32_MIN, INT32_MAX, 1},
        {INT32_MIN, INT32_MAX, 1, INT32_MAX}
    };
    celg_chunk_id ids[5];
    for (int i = 0; i < 5; ++i) {
        ids[i] = add_chunk(grid, CELG_GROUP_NONE,
                           corners[i].x, corners[i].y, corners[i].w, corners[i].h);
    }
    for (int i = 0; i < 5; ++i) {
        for (int d = 0; d < 8; ++d) {
            for (int flags = 0; flags < 4; ++flags) {
                const celg_cell_pos cell = {corners[i].x, corners[i].y};
                options.wrap = (flags & 1) != 0;
                options.respect_occlusion = (flags & 2) != 0;
                CHECK_OK(celg_nav_move_chunk(grid, ids[i], (celg_dir)d, &options, &r));
                CHECK_OK(celg_nav_move_from_cell(grid, cell, (celg_dir)d, &options, &r));
                CHECK_OK(celg_nav_step_cell(grid, cell, (celg_dir)d, &options, &r));
            }
        }
    }
    celg_grid_clear(grid);

    /* A fully covered chunk of ~2^62 cells must not be scanned cell by cell. */
    const celg_chunk_id origin = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);
    const celg_chunk_id map = add_chunk(grid, CELG_GROUP_NONE, 1, 0, INT32_MAX, INT32_MAX);
    const celg_chunk_id left = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1000000000, INT32_MAX);
    (void)add_chunk(grid, CELG_GROUP_NONE, 1000000000, 0, INT32_MAX, INT32_MAX);
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){-1, 0}, CELG_DIR_E, NULL, &r));
    check_moved(&r, left, false);
    CHECK_OK(celg_chunk_set_visible(grid, left, false));
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){-1, 0}, CELG_DIR_E, NULL, &r));
    check_moved(&r, origin, false);
    CHECK_OK(celg_nav_move_chunk(grid, origin, CELG_DIR_E, NULL, &r));
    check_moved(&r, map, false);
    celg_grid_destroy(grid);
}

/* --- Randomized comparison with a literal reading of the spec -------------------------------- */

enum { RANDOM_SIDE = 12, RANDOM_CHUNKS = 14, RANDOM_GROUPS = 3, RANDOM_SPANS = 4 };

static int32_t random_int(uint32_t *state, int32_t low, int32_t high)
{
    *state = *state * 1664525u + 1013904223u;
    return low + (int32_t)((*state >> 8) % (uint32_t)(high - low + 1));
}

typedef struct ref_hit {
    bool found;
    int32_t layer;
    uint64_t container;
    bool is_chunk;
    uint64_t chunk_seq;
    celg_group_id group;
    celg_chunk_id chunk;
    size_t span_index;
} ref_hit;

static bool ref_contains(celg_rect_i32 r, int32_t x, int32_t y)
{
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

/* Spec 7.2, using public getters only. */
static ref_hit ref_hit_test(const celg_grid *grid, int32_t x, int32_t y)
{
    celg_group_id groups[RANDOM_GROUPS];
    celg_chunk_id chunks[RANDOM_CHUNKS];
    size_t group_total;
    size_t chunk_total;
    celg_overlap_policy policy;
    ref_hit best = {0};

    CHECK_OK(celg_grid_get_overlap_policy(grid, &policy));
    CHECK_OK(celg_grid_get_groups(grid, groups, RANDOM_GROUPS, &group_total));
    CHECK_OK(celg_grid_get_chunks(grid, chunks, RANDOM_CHUNKS, &chunk_total));
    for (size_t i = 0; i < group_total + chunk_total; ++i) {
        ref_hit c = {.found = true};
        celg_group_info g = {.visible = true};
        if (i < group_total) {
            CHECK_OK(celg_group_get_info(grid, groups[i], &g));
            if (!g.visible || !g.opaque || !ref_contains(g.effective_bounds, x, y)) {
                continue;
            }
            c.layer = g.layer;
            c.container = g.order_seq;
            c.group = groups[i];
        } else {
            celg_chunk_info info;
            CHECK_OK(celg_chunk_get_info(grid, chunks[i - group_total], &info));
            c.container = info.order_seq;
            if (!celg_group_id_is_none(info.group)) {
                CHECK_OK(celg_group_get_info(grid, info.group, &g));
                c.layer = g.layer;
                c.container = g.order_seq;
            }
            celg_span spans[RANDOM_SPANS];
            size_t at = SIZE_MAX;
            CHECK_OK(celg_chunk_get_spans(grid, info.id, spans, RANDOM_SPANS, NULL));
            for (size_t j = 0; j < info.span_count; ++j) {
                if (ref_contains(spans[j].cell_rect, x, y) &&
                    (at == SIZE_MAX || policy == CELG_OVERLAP_LATER_WINS)) {
                    at = j;
                }
            }
            if (!g.visible || !info.visible || !info.interactive || at == SIZE_MAX) {
                continue;
            }
            c.span_index = at;
            c.is_chunk = true;
            c.chunk_seq = info.order_seq;
            c.group = info.group;
            c.chunk = info.id;
        }
        const bool later = policy == CELG_OVERLAP_LATER_WINS;
        bool wins = !best.found;
        if (!wins) {
            if (c.layer != best.layer) {
                wins = c.layer > best.layer;
            } else if (c.container != best.container) {
                wins = (c.container > best.container) == later;
            } else if (c.is_chunk != best.is_chunk) {
                wins = c.is_chunk;
            } else {
                wins = (c.chunk_seq > best.chunk_seq) == later;
            }
        }
        if (wins) {
            best = c;
        }
    }
    return best;
}

static bool ref_exposed(const celg_grid *grid, const celg_chunk_info *info)
{
    for (int32_t y = 0; y < RANDOM_SIDE; ++y) {
        for (int32_t x = 0; x < RANDOM_SIDE; ++x) {
            if (celg_chunk_id_eq(ref_hit_test(grid, x, y).chunk, info->id)) {
                return true;
            }
        }
    }
    return false;
}

/* One pass of spec 8.3 from a given doubled origin. */
static celg_chunk_id ref_search(
    const celg_grid *grid, const celg_span *origins, size_t origin_count,
    int64_t shift_x2, int64_t shift_y2,
    celg_chunk_id excluded, celg_group_id scope, int d, bool occlusion, celg_span *out_span,
    size_t *out_span_index)
{
    celg_chunk_id chunks[RANDOM_CHUNKS];
    size_t total;
    celg_overlap_policy policy;
    celg_chunk_id best = CELG_CHUNK_NONE;
    int best_tier = 2;
    int64_t best_score = INT64_MAX;
    uint64_t best_seq = 0;

    CHECK_OK(celg_grid_get_overlap_policy(grid, &policy));
    CHECK_OK(celg_grid_get_chunks(grid, chunks, RANDOM_CHUNKS, &total));
    for (size_t i = 0; i < total; ++i) {
        celg_chunk_info c;
        celg_group_info g = {.visible = true};
        CHECK_OK(celg_chunk_get_info(grid, chunks[i], &c));
        if (!celg_group_id_is_none(c.group)) {
            CHECK_OK(celg_group_get_info(grid, c.group, &g));
        }
        if (celg_chunk_id_eq(c.id, excluded) || !c.visible || !c.interactive || !g.visible ||
            (!celg_group_id_is_none(scope) && !celg_group_id_eq(scope, c.group)) ||
            (occlusion && !ref_exposed(grid, &c))) {
            continue;
        }
        celg_span spans[RANDOM_SPANS];
        CHECK_OK(celg_chunk_get_spans(grid, c.id, spans, RANDOM_SPANS, NULL));
        for (size_t pair = 0; pair < c.span_count * origin_count; ++pair) {
        const size_t at = pair / origin_count;
        const celg_rect_i32 origin = origins[pair % origin_count].cell_rect;
        const celg_rect_i32 q = spans[at].cell_rect;
        const int64_t ox2 = 2 * origin.x + origin.w + shift_x2;
        const int64_t oy2 = 2 * origin.y + origin.h + shift_y2;
        const int64_t vx = 2 * q.x + q.w - ox2;
        const int64_t vy = 2 * q.y + q.h - oy2;
        const int64_t primary = vx * DIR_DX[d] + vy * DIR_DY[d];
        const int64_t perp = vy * DIR_DX[d] - vx * DIR_DY[d];
        if (primary <= 0) {
            continue;
        }
        bool cone;
        if (d == CELG_DIR_E || d == CELG_DIR_W) {
            cone = q.y < origin.y + origin.h && origin.y < q.y + q.h;
        } else if (d == CELG_DIR_N || d == CELG_DIR_S) {
            cone = q.x < origin.x + origin.w && origin.x < q.x + q.w;
        } else {
            cone = vx * DIR_DX[d] > 0 && vy * DIR_DY[d] > 0;
        }
        const int tier = cone ? 0 : 1;
        const int64_t score = primary * primary + 4 * perp * perp;
        const bool seq_wins = policy == CELG_OVERLAP_LATER_WINS ? c.order_seq > best_seq
                                                                : c.order_seq < best_seq;
        if (tier < best_tier ||
            (tier == best_tier &&
             (score < best_score || (score == best_score && seq_wins)))) {
            best = c.id;
            best_tier = tier;
            best_score = score;
            best_seq = c.order_seq;
            *out_span = spans[at];
            *out_span_index = at;
        }
        }
    }
    return best;
}

static void check_random_moves(const celg_grid *grid, const celg_group_id *groups, uint32_t *state)
{
    celg_chunk_id chunks[RANDOM_CHUNKS];
    size_t total;

    CHECK_OK(celg_grid_get_chunks(grid, chunks, RANDOM_CHUNKS, &total));
    for (int d = 0; d < 8; ++d) {
        celg_nav_options options = celg_nav_options_default();
        celg_nav_result r;
        celg_chunk_id excluded;
        celg_span origins[RANDOM_SPANS] = {0};
        size_t origin_count = 1;
        celg_span best_span = {0};
        size_t best_index = 0;
        celg_rect_i32 scope_rect = {0, 0, RANDOM_SIDE, RANDOM_SIDE};

        ++current_case.operation;
        options.wrap = random_int(state, 0, 1) != 0;
        options.respect_occlusion = random_int(state, 0, 3) != 0;
        if (random_int(state, 0, 1) != 0) {
            celg_group_info g;
            options.scope = CELG_NAV_SCOPE_GROUP;
            options.group = groups[random_int(state, 0, RANDOM_GROUPS - 1)];
            CHECK_OK(celg_group_get_info(grid, options.group, &g));
            const celg_rect_i32 b = g.effective_bounds;
            const int32_t x1 = b.x + b.w < RANDOM_SIDE ? b.x + b.w : RANDOM_SIDE;
            const int32_t y1 = b.y + b.h < RANDOM_SIDE ? b.y + b.h : RANDOM_SIDE;
            scope_rect.x = b.x > 0 ? b.x : 0;
            scope_rect.y = b.y > 0 ? b.y : 0;
            scope_rect.w = x1 - scope_rect.x;
            scope_rect.h = y1 - scope_rect.y;
        }
        if (random_int(state, 0, 1) != 0) {
            excluded = chunks[random_int(state, 0, (int32_t)total - 1)];
            CHECK_OK(celg_chunk_get_spans(grid, excluded, origins, RANDOM_SPANS, &origin_count));
            CHECK_OK(celg_nav_move_chunk(grid, excluded, (celg_dir)d, &options, &r));
        } else {
            const int32_t x = random_int(state, 0, RANDOM_SIDE - 1);
            const int32_t y = random_int(state, 0, RANDOM_SIDE - 1);
            origins[0].cell_rect = (celg_rect_i32){x, y, 1, 1};
            excluded = ref_hit_test(grid, x, y).chunk;
            CHECK_OK(celg_nav_move_from_cell(
                grid, (celg_cell_pos){x, y}, (celg_dir)d, &options, &r));
        }

        bool wrapped = false;
        celg_chunk_id expected = ref_search(
            grid, origins, origin_count, 0, 0, excluded, options.group, d,
            options.respect_occlusion, &best_span, &best_index);
        if (celg_chunk_id_is_none(expected) && options.wrap &&
            scope_rect.w > 0 && scope_rect.h > 0) {
            wrapped = true;
            expected = ref_search(
                grid, origins, origin_count,
                -2 * DIR_DX[d] * scope_rect.w, -2 * DIR_DY[d] * scope_rect.h,
                excluded, options.group, d, options.respect_occlusion, &best_span, &best_index);
        }
        const bool found = !celg_chunk_id_is_none(expected);
        CELG_CHECK_INT(r.found, found);
        CELG_CHECK_INT(r.wrapped, found && wrapped);
        CELG_CHECK_INT(r.hit, found ? CELG_HIT_CHUNK : CELG_HIT_NONE);
        CELG_CHECK_INT(r.chunk.index, expected.index);
        CELG_CHECK_INT(r.chunk.generation, expected.generation);
        CELG_CHECK_INT(r.span_index, best_index);
        CELG_CHECK_INT(r.cell.x, best_span.cell_rect.x);
        CELG_CHECK_INT(r.cell.y, best_span.cell_rect.y);
        if (!found) check_not_found(&r);
    }
}

static void test_random_against_reference(void)
{
    const uint32_t seed = 20240229u;
    uint32_t state = seed;
    for (int round = 0; round < 800; ++round) {
        current_case = (test_case_context){__func__, seed, round, 0};
        celg_grid *grid = make_grid(RANDOM_SIDE, RANDOM_SIDE);
        celg_group_id groups[RANDOM_GROUPS];

        if (random_int(&state, 0, 1) != 0) {
            CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_EARLIER_WINS));
        }
        for (int i = 0; i < RANDOM_GROUPS; ++i) {
            ++current_case.operation;
            celg_rect_i32 bounds;
            bounds.x = random_int(&state, -3, 14);
            bounds.y = random_int(&state, -3, 14);
            bounds.w = random_int(&state, 1, 9);
            bounds.h = random_int(&state, 1, 9);
            if (random_int(&state, 0, 5) == 0) {
                bounds = (celg_rect_i32){0, 0, 0, 0};
            }
            const int32_t layer = random_int(&state, -1, 1);
            const bool opaque = random_int(&state, 0, 1) != 0;
            groups[i] = add_group(grid, bounds, layer, opaque);
            CHECK_OK(celg_group_set_visible(grid, groups[i], random_int(&state, 0, 5) != 0));
        }
        for (int i = 0; i < RANDOM_CHUNKS; ++i) {
            ++current_case.operation;
            const int32_t owner = random_int(&state, -1, RANDOM_GROUPS - 1);
            celg_rect_i32 rects[RANDOM_SPANS];
            /* Single spans in the first rounds, small mixed ones later on. */
            const int32_t count = round < 200 ? 1 : random_int(&state, 1, RANDOM_SPANS);
            for (int32_t j = 0; j < count; ++j) {
                const int32_t side = count == 1 ? 6 : 4;
                rects[j].x = random_int(&state, -3, 13);
                rects[j].y = random_int(&state, -3, 13);
                rects[j].w = random_int(&state, 1, side);
                rects[j].h = random_int(&state, 1, side);
            }
            const celg_chunk_id id = add_spans(
                grid, owner < 0 ? CELG_GROUP_NONE : groups[owner], rects, (size_t)count);
            CHECK_OK(celg_chunk_set_visible(grid, id, random_int(&state, 0, 7) != 0));
            CHECK_OK(celg_chunk_set_interactive(grid, id, random_int(&state, 0, 7) != 0));
            if (random_int(&state, 0, 4) == 0) {
                CHECK_OK(celg_chunk_bring_to_front(grid, id));
            }
        }
        CHECK_OK(celg_group_bring_to_front(grid, groups[random_int(&state, 0, RANDOM_GROUPS - 1)]));

        for (int32_t y = 0; y < RANDOM_SIDE; ++y) {
            for (int32_t x = 0; x < RANDOM_SIDE; ++x) {
                ++current_case.operation;
                const ref_hit expected = ref_hit_test(grid, x, y);
                const celg_hit_result hit = hit_at(grid, x, y);
                celg_hit_result all[RANDOM_CHUNKS * RANDOM_SPANS + RANDOM_GROUPS];
                size_t total;

                CHECK_OK(celg_hit_test_cell_all(
                    grid, x, y, all, sizeof all / sizeof all[0], &total));
                CELG_CHECK_INT(total > 0, expected.found);
                if (!expected.found) {
                    CELG_CHECK_INT(hit.kind, CELG_HIT_EMPTY_CELL);
                    continue;
                }
                CELG_CHECK_INT(hit.kind, expected.is_chunk ? CELG_HIT_CHUNK : CELG_HIT_GROUP_BACKGROUND);
                CELG_CHECK_INT(hit.chunk.index, expected.chunk.index);
                CELG_CHECK_INT(hit.chunk.generation, expected.chunk.generation);
                CELG_CHECK_INT(hit.group.index, expected.group.index);
                CELG_CHECK_INT(hit.group.generation, expected.group.generation);
                CELG_CHECK_INT(hit.span_index, expected.span_index);
                CELG_CHECK_INT(all[0].span_index, hit.span_index);
                CELG_CHECK_INT(all[0].kind, hit.kind);
                CELG_CHECK_INT(all[0].chunk.index, hit.chunk.index);
                CELG_CHECK_INT(all[0].chunk.generation, hit.chunk.generation);
                CELG_CHECK_INT(all[0].group.index, hit.group.index);
                CELG_CHECK_INT(all[0].group.generation, hit.group.generation);
            }
        }
        check_random_moves(grid, groups, &state);
        celg_grid_destroy(grid);
    }
    current_case = (test_case_context){0};
}

static uint64_t group_seq(const celg_grid *grid, celg_group_id id)
{
    celg_group_info info;
    CHECK_OK(celg_group_get_info(grid, id, &info));
    return info.order_seq;
}

static uint64_t chunk_seq(const celg_grid *grid, celg_chunk_id id)
{
    celg_chunk_info info;
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    return info.order_seq;
}

static void test_order_compaction(void)
{
    celg_grid *grid = make_grid(4, 4);
    const celg_rect_i32 bounds = {0, 0, 4, 4};
    const celg_group_id g1 = add_group(grid, bounds, 0, true);
    const celg_chunk_id c1 = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);
    const celg_chunk_id dead = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);
    const celg_group_id g2 = add_group(grid, bounds, 0, true);
    const celg_chunk_id c2 = add_chunk(grid, g1, 0, 0, 1, 1);
    const celg_chunk_id c3 = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);
    CHECK_OK(celg_chunk_destroy(grid, dead));
    CHECK_OK(celg_chunk_bring_to_front(grid, c1));

    /* Relative order is now g1 < g2 < c2 < c3 < c1. */
    grid->next_seq = UINT64_MAX;
    CHECK_OK(celg_group_bring_to_front(grid, g1));
    CELG_CHECK(group_seq(grid, g1) == UINT64_MAX);

    /* Compaction triggered by a create that reuses the dead slot. */
    const celg_chunk_id c4 = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);
    CELG_CHECK(group_seq(grid, g2) == 1u);
    CELG_CHECK(chunk_seq(grid, c2) == 2u);
    CELG_CHECK(chunk_seq(grid, c3) == 3u);
    CELG_CHECK(chunk_seq(grid, c1) == 4u);
    CELG_CHECK(group_seq(grid, g1) == 5u);
    CELG_CHECK(chunk_seq(grid, c4) == 6u);

    /* Compaction triggered by creates that claim never-used slots, twice, so
       the scratch flags must have been cleared. */
    grid->next_seq = 0u;
    const celg_chunk_id c5 = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);
    CELG_CHECK(chunk_seq(grid, c4) == 6u && chunk_seq(grid, c5) == 7u);
    grid->next_seq = 0u;
    const celg_group_id g3 = add_group(grid, bounds, 0, false);
    CELG_CHECK(chunk_seq(grid, c5) == 7u && group_seq(grid, g3) == 8u);

    /* Equal values (not reachable through the API): groups first, then slot. */
    grid->chunks[c1.index - 1u].order_seq = 1u;
    grid->chunks[c2.index - 1u].order_seq = 1u;
    grid->next_seq = 0u;
    CHECK_OK(celg_group_bring_to_front(grid, g3));
    CELG_CHECK(group_seq(grid, g2) == 1u);
    CELG_CHECK(chunk_seq(grid, c1) < chunk_seq(grid, c2) ? c1.index < c2.index
                                                         : c2.index < c1.index);
    CELG_CHECK(chunk_seq(grid, c1) <= 3u && chunk_seq(grid, c2) <= 3u);
    CELG_CHECK(group_seq(grid, g3) == 9u);

    CHECK_OK(celg_chunk_bring_to_front(grid, c3));
    CELG_CHECK(chunk_seq(grid, c3) == 10u);
    celg_grid_destroy(grid);
}

/* --- Several spans per chunk ---------------------------------------------------------------- */

static void test_create_spans(void)
{
    celg_grid *grid = make_grid(20, 10);
    const celg_chunk_desc desc = celg_chunk_desc_default();
    const celg_rect_i32 rects[] = {{7, 1, 3, 1}, {-2, 2, 10, 1}, {0, 3, 2, 4}};
    celg_chunk_info info;
    celg_span spans[4];
    celg_span one = {.cell_rect = {1, 2, 3, 4}, .elem_offset = 5, .elem_length = 6};
    size_t total = 0;

    const celg_chunk_id id = add_spans(grid, CELG_GROUP_NONE, rects, 3);
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CELG_CHECK_EQ(info.span_count, 3);
    CHECK_RECT(info.cell_rect, -2, 1, 12, 6);
    CHECK_RECT(info.pixel_rect, -32.0f, 16.0f, 192.0f, 96.0f);
    spans[2].elem_offset = 99;
    CELG_CHECK_EQ(celg_chunk_get_spans(grid, id, spans, 2, &total), CELG_ERR_BUFFER_TOO_SMALL);
    CELG_CHECK(total == 3 && spans[2].elem_offset == 99);
    CHECK_OK(celg_chunk_get_spans(grid, id, spans, 4, &total));
    for (size_t i = 0; i < 3; ++i) {
        const celg_rect_i32 q = rects[i];
        CHECK_RECT(spans[i].cell_rect, q.x, q.y, q.w, q.h);
        CHECK_RECT(spans[i].pixel_rect, (float)q.x * 16.0f, (float)q.y * 16.0f,
                   (float)q.w * 16.0f, (float)q.h * 16.0f);
        CELG_CHECK(spans[i].elem_offset == 10 * i && spans[i].elem_length == i + 1);
    }

    /* Resizing reaches every span. */
    CHECK_OK(celg_grid_resize(grid, 20, 10, 2.0f, 3.0f));
    CHECK_OK(celg_chunk_get_spans(grid, id, spans, 4, NULL));
    CHECK_RECT(spans[0].pixel_rect, 14.0f, 3.0f, 6.0f, 3.0f);
    CHECK_RECT(spans[1].pixel_rect, -4.0f, 6.0f, 20.0f, 3.0f);
    CHECK_RECT(spans[2].pixel_rect, 0.0f, 9.0f, 4.0f, 12.0f);
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CHECK_RECT(info.pixel_rect, -4.0f, 3.0f, 24.0f, 18.0f);

    celg_chunk_id out = id;
    CELG_CHECK_EQ(celg_chunk_create_spans(NULL, &desc, &one, 1, &out), CELG_ERR_INVALID_ARG);
    CELG_CHECK(celg_chunk_id_is_none(out));
    CELG_CHECK_EQ(celg_chunk_create_spans(grid, NULL, &one, 1, &out), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_chunk_create_spans(grid, &desc, NULL, 1, &out), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_chunk_create_spans(grid, &desc, &one, 0, &out), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_chunk_create_spans(grid, &desc, &one, SIZE_MAX, &out),
                  CELG_ERR_OUT_OF_MEMORY);
    for (size_t i = 0; i < 3; ++i) {
        celg_span bad[3] = {one, one, one};
        bad[i].cell_rect.w = 0;
        CELG_CHECK_EQ(celg_chunk_create_spans(grid, &desc, bad, 3, NULL), CELG_ERR_INVALID_ARG);
        bad[i].cell_rect.w = 1;
        bad[i].cell_rect.h = -1;
        CELG_CHECK_EQ(celg_chunk_create_spans(grid, &desc, bad, 3, NULL), CELG_ERR_INVALID_ARG);
    }
    celg_chunk_desc bad_desc = desc;
    bad_desc.group = (celg_group_id){4u, 4u};
    out = id;
    CELG_CHECK_EQ(celg_chunk_create_spans(grid, &bad_desc, &one, 1, &out),
                  CELG_ERR_INVALID_HANDLE);
    CELG_CHECK(celg_chunk_id_is_none(out));
    bad_desc = desc;
    bad_desc.user_data_size = 1;
    CELG_CHECK_EQ(celg_chunk_create_spans(grid, &bad_desc, &one, 1, NULL), CELG_ERR_INVALID_ARG);

    /* The bounding box may be INT32_MAX cells wide or tall, but no more. */
    celg_span far[2] = {one, one};
    far[0].cell_rect = (celg_rect_i32){-1, -1, 1, 1};
    far[1].cell_rect = (celg_rect_i32){INT32_MAX - 2, INT32_MAX - 2, 1, 1};
    CHECK_OK(celg_chunk_create_spans(grid, &desc, far, 2, &out));
    CHECK_OK(celg_chunk_get_info(grid, out, &info));
    CHECK_RECT(info.cell_rect, -1, -1, INT32_MAX, INT32_MAX);
    far[1].cell_rect.w = 2;
    CELG_CHECK_EQ(celg_chunk_create_spans(grid, &desc, far, 2, NULL), CELG_ERR_OUT_OF_BOUNDS);
    far[1].cell_rect.w = 1;
    far[1].cell_rect.h = 2;
    CELG_CHECK_EQ(celg_chunk_create_spans(grid, &desc, far, 2, NULL), CELG_ERR_OUT_OF_BOUNDS);
    far[0].cell_rect = (celg_rect_i32){INT32_MIN, 0, 1, 1};
    far[1].cell_rect = (celg_rect_i32){INT32_MAX, 0, INT32_MAX, 1};
    CELG_CHECK_EQ(celg_chunk_create_spans(grid, &desc, far, 2, NULL), CELG_ERR_OUT_OF_BOUNDS);
    CELG_CHECK_EQ(celg_grid_chunk_count(grid), 2);

    /* Collapsing keeps the first element range. */
    celg_span shifted[2] = {one, one};
    shifted[1].elem_offset = 11;
    CHECK_OK(celg_chunk_create_spans(grid, &desc, shifted, 2, &out));
    CHECK_OK(celg_chunk_set_cell_rect(grid, out, (celg_rect_i32){4, 5, 6, 1}));
    CHECK_OK(celg_chunk_get_info(grid, out, &info));
    CELG_CHECK_EQ(info.span_count, 1);
    CHECK_RECT(info.cell_rect, 4, 5, 6, 1);
    CHECK_OK(celg_chunk_get_spans(grid, out, spans, 4, &total));
    CELG_CHECK(total == 1 && spans[0].elem_offset == 5 && spans[0].elem_length == 6);
    CHECK_RECT(spans[0].cell_rect, 4, 5, 6, 1);
    CHECK_RECT(spans[0].pixel_rect, 8.0f, 15.0f, 12.0f, 3.0f);
    celg_grid_destroy(grid);
}

static void test_span_memory(void)
{
    const celg_rect_i32 rects[] = {{0, 0, 1, 1}, {0, 1, 1, 1}, {0, 2, 1, 1}};
    tracker t = {0};
    const celg_grid_config config = tracked_config(&t);
    celg_grid *grid = NULL;
    celg_chunk_desc desc = celg_chunk_desc_default();

    CHECK_OK(celg_grid_create(&config, &grid));
    const celg_group_id group = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, false);
    CHECK_OK(celg_chunk_destroy(grid, add_chunk(grid, group, 0, 0, 1, 1)));
    const size_t live = t.live;
    const size_t bytes = t.bytes;
    CELG_CHECK_EQ(live, 3);

    /* A single span costs nothing; several take one exact block, which every
       way of dropping them returns. The allocator checks the sizes. */
    (void)add_spans(grid, group, rects, 1);
    CELG_CHECK(t.live == live && t.bytes == bytes);
    celg_chunk_id id = add_spans(grid, group, rects, 3);
    CELG_CHECK(t.live == live + 1 && t.bytes == bytes + 3 * sizeof(celg_span));
    CELG_CHECK_EQ(celg_chunk_set_cell_rect(grid, id, (celg_rect_i32){0, 0, 0, 1}),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(t.live, live + 1);
    CHECK_OK(celg_chunk_set_cell_rect(grid, id, rects[1]));
    CELG_CHECK(t.live == live && t.bytes == bytes);
    CHECK_OK(celg_chunk_set_cell_rect(grid, id, rects[2]));
    CHECK_OK(celg_chunk_destroy(grid, id));
    id = add_spans(grid, group, rects, 2);
    CHECK_OK(celg_chunk_destroy(grid, id));
    CELG_CHECK(t.live == live && t.bytes == bytes);
    (void)add_spans(grid, group, rects, 2);
    CHECK_OK(celg_group_clear_chunks(grid, group));
    CELG_CHECK(t.live == live && t.bytes == bytes);
    (void)add_spans(grid, group, rects, 3);
    celg_grid_clear(grid);
    CELG_CHECK(t.live == live && t.bytes == bytes);

    /* User data and the span array each fail without a trace. */
    const celg_span spans[2] = {{.cell_rect = rects[0]}, {.cell_rect = rects[1]}};
    desc.user_data = "ab";
    desc.user_data_size = 2;
    for (size_t k = 1; k <= 2; ++k) {
        celg_chunk_id out = id;
        t.fail_at = t.calls + k;
        CELG_CHECK_EQ(celg_chunk_create_spans(grid, &desc, spans, 2, &out),
                      CELG_ERR_OUT_OF_MEMORY);
        CELG_CHECK(celg_chunk_id_is_none(out) && celg_grid_chunk_count(grid) == 0);
        CELG_CHECK(t.live == live && t.bytes == bytes);
    }
    CHECK_OK(celg_chunk_create_spans(grid, &desc, spans, 2, NULL));
    celg_grid_destroy(grid);
    CELG_CHECK(t.live == 0 && t.bytes == 0);
}

static void test_cursor_settings(void)
{
    celg_grid *grid = make_grid(20, 10);
    celg_group_desc desc = celg_group_desc_default();
    celg_group_id group;
    celg_cursor c;

    desc.bounds = (celg_rect_i32){3, 4, 5, 6};
    desc.wrap_mode = CELG_WRAP_CELL;
    CHECK_OK(celg_group_create(grid, &desc, &group));
    memset(&c, 0x7f, sizeof c);
    CHECK_OK(celg_cursor_init_in_group(grid, group, 2, &c));
    CELG_CHECK(c.origin.x == 3 && c.origin.y == 4 && c.pos.x == 3 && c.pos.y == 4);
    CHECK_RECT(c.bounds, 3, 4, 5, 6);
    CELG_CHECK(c.line_height == 2 && c.current_line_height == 0);
    CELG_CHECK_EQ(c.wrap_mode, CELG_WRAP_CELL);
    CELG_CHECK_EQ(c.advance_mode, CELG_LINE_ADVANCE_MAX_HEIGHT);

    CHECK_OK(celg_group_set_bounds(grid, group, (celg_rect_i32){0, 0, 0, 0}));
    CHECK_OK(celg_cursor_init_in_group(grid, group, 1, &c));
    CHECK_RECT(c.bounds, 0, 0, 20, 10);
    CHECK_OK(celg_cursor_init_in_group(grid, CELG_GROUP_NONE, 1, &c));
    CHECK_RECT(c.bounds, 0, 0, 20, 10);
    CELG_CHECK(c.wrap_mode == CELG_WRAP_NONE && c.pos.x == 0 && c.pos.y == 0);

    CELG_CHECK_EQ(celg_cursor_init_in_group(NULL, group, 1, &c), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_init_in_group(grid, group, 1, NULL), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_init_in_group(grid, group, 0, &c), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_init_in_group(grid, (celg_group_id){9u, 9u}, 1, &c),
                  CELG_ERR_INVALID_HANDLE);

    CHECK_OK(celg_cursor_set_bounds(&c, (celg_rect_i32){1, 2, 3, 4}));
    const celg_rect_i32 bad[] = {{0, 0, -1, 1}, {0, 0, 1, -1}, {0, 0, 0, 1}, {0, 0, 1, 0}};
    celg_chunk_desc chunk = celg_chunk_desc_default();
    celg_chunk_id id;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        CELG_CHECK_EQ(celg_cursor_set_bounds(&c, bad[i]), CELG_ERR_INVALID_ARG);
        CHECK_RECT(c.bounds, 1, 2, 3, 4);
        celg_cursor broken = c;
        broken.bounds = bad[i];
        CELG_CHECK_EQ(celg_cursor_put_cells(grid, &broken, &chunk, 1, 1, &id),
                      CELG_ERR_INVALID_ARG);
    }
    CHECK_OK(celg_cursor_set_bounds(&c, (celg_rect_i32){5, 5, 0, 0}));
    CELG_CHECK_EQ(celg_cursor_set_bounds(NULL, c.bounds), CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    CELG_CHECK_EQ(celg_cursor_set_wrap_mode(&c, (celg_wrap_mode)2), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_set_wrap_mode(NULL, CELG_WRAP_CELL), CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_cursor_set_line_advance_mode(&c, CELG_LINE_ADVANCE_FIXED));
    CELG_CHECK_EQ(celg_cursor_set_line_advance_mode(&c, (celg_line_advance_mode)3),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_set_line_advance_mode(NULL, CELG_LINE_ADVANCE_FIXED),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK(c.wrap_mode == CELG_WRAP_CELL && c.advance_mode == CELG_LINE_ADVANCE_FIXED);
    celg_cursor broken = c;
    broken.wrap_mode = (celg_wrap_mode)2;
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &broken, &chunk, 1, 1, &id), CELG_ERR_INVALID_ARG);
    broken = c;
    broken.advance_mode = (celg_line_advance_mode)3;
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &broken, &chunk, 1, 1, &id), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_chunk_count(grid), 0);
    celg_grid_destroy(grid);
}

static void check_origin(const celg_cursor *c, int32_t x, int32_t y)
{
    CELG_CHECK(c->origin.x == x && c->origin.y == y && c->pos.x == x && c->pos.y == y);
    CELG_CHECK(c->current_line_height == 0 && c->current_line_height_px == 0.0f);
}

/* The pixel position lies in cell (x, y), not in the one before it. */
static void check_origin_px(const celg_cursor *c, int32_t x, int32_t y)
{
    check_origin(c, x, y);
    CELG_CHECK(c->origin_px.x == c->pos_px.x && c->origin_px.y == c->pos_px.y);
    CELG_CHECK(floor((double)c->pos_px.x / (double)c->cell_w) == (double)x);
    CELG_CHECK(floor((double)c->pos_px.y / (double)c->cell_h) == (double)y);
}

static void check_origin_rejected(celg_cursor c, int32_t x, int32_t y, celg_status expected)
{
    const celg_cursor before = c;
    CELG_CHECK_EQ(celg_cursor_set_origin(&c, x, y), expected);
    CELG_CHECK(memcmp(&c, &before, sizeof c) == 0);
}

static celg_status measure_origin(const void *user_data, size_t user_data_size, size_t elem_offset,
                                  size_t elem_count, float available_width_px,
                                  celg_measure_result *out_result, void *ctx)
{
    (void)user_data;
    (void)user_data_size;
    (void)elem_offset;
    (void)available_width_px;
    (void)ctx;
    out_result->width_px = 5.0f;
    out_result->height_px = 1.0f;
    out_result->elem_count = elem_count;
    return CELG_OK;
}

static void test_cursor_set_origin(void)
{
    celg_grid *grid = make_grid(20, 10);
    celg_chunk_desc desc = celg_chunk_desc_default();
    celg_cursor c;

    /* CELL_SNAP without a cell size leaves the pixel positions alone. */
    CHECK_OK(celg_cursor_init(&c, 1, 2, 1));
    CHECK_OK(celg_cursor_set_bounds(&c, (celg_rect_i32){1, 2, 3, 4}));
    CHECK_OK(celg_cursor_set_bounds_px(&c, (celg_rect_f32){5.0f, 6.0f, 7.0f, 8.0f}));
    CHECK_OK(celg_cursor_put_cells(grid, &c, &desc, 2, 3, NULL));
    CHECK_OK(celg_cursor_set_origin(&c, -4, 7));
    check_origin(&c, -4, 7);
    CHECK_RECT(c.bounds, 1, 2, 3, 4);
    CELG_CHECK(c.bounds_px.x == 5.0f && c.bounds_px.y == 6.0f && c.bounds_px.w == 7.0f &&
               c.bounds_px.h == 8.0f);
    CELG_CHECK(c.pos_px.x == 0.0f && c.pos_px.y == 0.0f && c.origin_px.x == 0.0f);
    CHECK_OK(celg_cursor_set_origin(&c, INT32_MAX, INT32_MIN));
    check_origin(&c, INT32_MAX, INT32_MIN);

    /* A known cell size keeps them in step. */
    CHECK_OK(celg_cursor_init_in_group(grid, CELG_GROUP_NONE, 1, &c));
    c.current_line_height_px = 9.0f;
    CHECK_OK(celg_cursor_set_origin(&c, 3, -2));
    check_origin_px(&c, 3, -2);
    CELG_CHECK(c.pos_px.x == 48.0f && c.pos_px.y == -32.0f);
    CHECK_RECT(c.bounds, 0, 0, 20, 10);

    /* Cell sizes that are not binary fractions. */
    CHECK_OK(celg_grid_resize(grid, 20, 10, 13.3f, 1.1f));
    CHECK_OK(celg_cursor_init_pixels(grid, (celg_vec2_f32){0.0f, 0.0f},
                                     (celg_rect_f32){0.0f, 0.0f, 0.0f, 0.0f}, 1,
                                     CELG_WRAP_NONE, &c));
    for (int32_t i = -2000; i <= 2000; ++i) {
        CHECK_OK(celg_cursor_set_origin(&c, i, -i));
        check_origin_px(&c, i, -i);
    }
    desc.elem_length = 1;
    CHECK_OK(celg_cursor_set_line_advance_mode(&c, CELG_LINE_ADVANCE_CELL_ROW_SNAP));
    for (int32_t i = -7; i <= 7; ++i) {
        celg_chunk_id id;
        celg_chunk_info info;
        CHECK_OK(celg_cursor_set_origin(&c, i, i));
        CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_origin, NULL, &id));
        CHECK_OK(celg_chunk_get_info(grid, id, &info));
        CELG_CHECK(info.cell_rect.x == i && info.cell_rect.y == i);
        CHECK_OK(celg_cursor_newline(&c));
        CELG_CHECK(c.pos.x == i && c.pos.y == i + 1 && c.pos_px.x == c.origin_px.x);
    }

    CELG_CHECK_EQ(celg_cursor_set_origin(NULL, 0, 0), CELG_ERR_INVALID_ARG);
    celg_cursor bad = c;
    bad.layout_mode = (celg_layout_mode)2;
    check_origin_rejected(bad, 1, 1, CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_cursor_init(&bad, 1, 1, 1));
    CHECK_OK(celg_cursor_set_layout_mode(&bad, CELG_LAYOUT_PIXEL_CONTINUOUS));
    check_origin_rejected(bad, 2, 2, CELG_ERR_INVALID_ARG);
    const float broken[] = {0.0f, -1.0f, INFINITY, NAN};
    const celg_layout_mode modes[] = {CELG_LAYOUT_CELL_SNAP, CELG_LAYOUT_PIXEL_CONTINUOUS};
    for (size_t m = 0; m < 2; ++m) {
        for (size_t i = 0; i < sizeof broken / sizeof broken[0]; ++i) {
            bad = c;
            bad.layout_mode = modes[m];
            bad.cell_w = broken[i];
            check_origin_rejected(bad, 2, 2, CELG_ERR_INVALID_ARG);
            bad = c;
            bad.layout_mode = modes[m];
            bad.cell_h = broken[i];
            check_origin_rejected(bad, 2, 2, CELG_ERR_INVALID_ARG);
        }
        bad = c;
        bad.layout_mode = modes[m];
        bad.cell_w = FLT_MAX;
        check_origin_rejected(bad, 2, 0, CELG_ERR_OUT_OF_BOUNDS);
        check_origin_rejected(bad, -2, 0, CELG_ERR_OUT_OF_BOUNDS);
        bad.cell_w = 1.0f;
        bad.cell_h = FLT_MAX;
        check_origin_rejected(bad, 0, 2, CELG_ERR_OUT_OF_BOUNDS);

        /* Finite, but too coarse as a float to stay in the requested cell. */
        const struct {
            float cell;
            int32_t v;
        } coarse[] = {{1.0f, 16777217}, {1.0f, -16777217}, {1.0f, INT32_MAX},
                      {13.3f, 16777215}, {1.1f, 16777215}};
        for (size_t i = 0; i < sizeof coarse / sizeof coarse[0]; ++i) {
            bad = c;
            bad.layout_mode = modes[m];
            bad.cell_w = coarse[i].cell;
            bad.cell_h = coarse[i].cell;
            check_origin_rejected(bad, coarse[i].v, 0, CELG_ERR_OUT_OF_BOUNDS);
            check_origin_rejected(bad, 0, coarse[i].v, CELG_ERR_OUT_OF_BOUNDS);
        }
    }
    celg_grid_destroy(grid);
}

static void put(celg_grid *grid, celg_cursor *c, celg_group_id group, int32_t w, int32_t h,
                int32_t x, int32_t y)
{
    celg_chunk_desc desc = celg_chunk_desc_default();
    celg_chunk_info info;
    celg_chunk_id id;
    desc.group = group;
    CHECK_OK(celg_cursor_put_cells(grid, c, &desc, w, h, &id));
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CHECK_RECT(info.cell_rect, x, y, w, h);
    CELG_CHECK(c->pos.x == x + w && c->pos.y == y && c->current_line_height >= h);
}

static void test_cursor_wrap_cells(void)
{
    celg_grid *grid = make_grid(20, 10);
    const celg_chunk_desc desc = celg_chunk_desc_default();
    celg_cursor c;
    celg_chunk_id id;

    /* Explicit bounds [2, 8): an exact fit stays, the next one wraps below the
       tallest chunk of the row. */
    CHECK_OK(celg_cursor_init(&c, 2, 1, 1));
    CHECK_OK(celg_cursor_set_bounds(&c, (celg_rect_i32){2, 1, 6, 2}));
    CHECK_OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    put(grid, &c, CELG_GROUP_NONE, 4, 3, 2, 1);
    put(grid, &c, CELG_GROUP_NONE, 2, 1, 6, 1);
    put(grid, &c, CELG_GROUP_NONE, 1, 1, 2, 4);
    put(grid, &c, CELG_GROUP_NONE, 9, 1, 2, 5); /* Too wide for any row. */
    put(grid, &c, CELG_GROUP_NONE, 9, 2, 2, 6); /* Already at a row start... */
    CELG_CHECK_EQ(c.current_line_height, 2);
    CHECK_OK(celg_cursor_newline(&c));
    put(grid, &c, CELG_GROUP_NONE, 9, 1, 2, 8); /* ...so no extra blank row. */

    CHECK_OK(celg_cursor_init(&c, 0, 0, 1));
    CHECK_OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    CHECK_OK(celg_cursor_set_line_advance_mode(&c, CELG_LINE_ADVANCE_FIXED));
    put(grid, &c, CELG_GROUP_NONE, 19, 5, 0, 0); /* Unlimited: the grid is the limit. */
    put(grid, &c, CELG_GROUP_NONE, 2, 1, 0, 1);
    const celg_group_id group = add_group(grid, (celg_rect_i32){0, 0, 4, 9}, 0, false);
    put(grid, &c, group, 2, 1, 2, 1); /* Now the group of the chunk is. */
    put(grid, &c, group, 1, 1, 0, 2);
    CHECK_OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_NONE));
    put(grid, &c, group, 30, 1, 1, 2);

    /* Failures create nothing and do not move the cursor. */
    CHECK_OK(celg_cursor_init(&c, 0, INT32_MAX - 2, 1));
    CHECK_OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    put(grid, &c, CELG_GROUP_NONE, 20, 3, 0, INT32_MAX - 2);
    const celg_cursor before = c;
    const size_t count = celg_grid_chunk_count(grid);
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &c, &desc, 1, 1, &id), CELG_ERR_OUT_OF_BOUNDS);
    CELG_CHECK(celg_chunk_id_is_none(id));
    celg_chunk_desc bad = desc;
    bad.group = (celg_group_id){9u, 9u};
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &c, &bad, 1, 1, &id), CELG_ERR_INVALID_HANDLE);
    CELG_CHECK_EQ(memcmp(&before, &c, sizeof c), 0);
    CELG_CHECK_EQ(celg_grid_chunk_count(grid), count);
    celg_grid_destroy(grid);
}

/* Measures a string with 16 px per character; 'W' is a 40 x 24 px glyph and
   '|' ends the run, like a word boundary. */
typedef struct text_measure {
    int calls;
    int fail_call; /* 1-based; 0 never fails. */
    celg_status status;
    celg_measure_result bad; /* Returned instead of failing if status is OK. */
    float last_available;
} text_measure;

static celg_status measure_text(
    const void *user_data, size_t user_data_size, size_t elem_offset, size_t elem_count,
    float available_width_px, celg_measure_result *out_result, void *ctx)
{
    text_measure *m = ctx;
    const char *text = user_data;

    CELG_CHECK(elem_count > 0 && elem_offset + elem_count <= user_data_size);
    CELG_CHECK(out_result->elem_count == 0 && out_result->width_px == 0.0f);
    m->last_available = available_width_px;
    if (++m->calls == m->fail_call) {
        *out_result = m->bad;
        return m->status;
    }
    for (size_t i = 0; i < elem_count; ++i) {
        const char glyph = text[elem_offset + i];
        const float w = glyph == 'W' ? 40.0f : 16.0f;
        const float h = glyph == 'W' ? 24.0f : 16.0f;
        if (out_result->width_px + w > available_width_px) {
            break;
        }
        out_result->width_px += w;
        out_result->height_px = h > out_result->height_px ? h : out_result->height_px;
        ++out_result->elem_count;
        if (glyph == '|') {
            break;
        }
    }
    return CELG_OK;
}

static celg_chunk_desc text_desc(const char *text)
{
    celg_chunk_desc desc = celg_chunk_desc_default();
    desc.user_data = text;
    desc.user_data_size = strlen(text);
    desc.elem_length = strlen(text);
    return desc;
}

static void check_spans(
    const celg_grid *grid, celg_chunk_id id, const celg_span *expected, size_t count)
{
    celg_span spans[8];
    size_t total;
    CHECK_OK(celg_chunk_get_spans(grid, id, spans, 8, &total));
    CELG_CHECK_EQ(total, count);
    for (size_t i = 0; i < count; ++i) {
        const celg_rect_i32 q = expected[i].cell_rect;
        CHECK_RECT(spans[i].cell_rect, q.x, q.y, q.w, q.h);
        CHECK_RECT(spans[i].pixel_rect, (float)q.x * 16.0f, (float)q.y * 16.0f,
                   (float)q.w * 16.0f, (float)q.h * 16.0f);
        CELG_CHECK_EQ(spans[i].elem_offset, expected[i].elem_offset);
        CELG_CHECK_EQ(spans[i].elem_length, expected[i].elem_length);
    }
}

static void test_measured_spans(void)
{
    celg_grid *grid = make_grid(20, 20);
    celg_group_desc group_desc = celg_group_desc_default();
    celg_group_id group;
    celg_cursor c;
    celg_chunk_id id;
    celg_chunk_info info;
    text_measure m = {0};

    group_desc.bounds = (celg_rect_i32){1, 1, 5, 9};
    group_desc.wrap_mode = CELG_WRAP_CELL;
    CHECK_OK(celg_group_create(grid, &group_desc, &group));
    CHECK_OK(celg_cursor_init_in_group(grid, group, 1, &c));

    /* The tail of the first row, a full one, and the rest. */
    put(grid, &c, group, 3, 1, 1, 1);
    celg_chunk_desc desc = text_desc("abcdefgh!!");
    desc.group = group;
    desc.elem_offset = 1;
    desc.elem_length = 8;
    desc.tag = 7;
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_text, &m, &id));
    const celg_span text[] = {
        {.cell_rect = {4, 1, 2, 1}, .elem_offset = 1, .elem_length = 2},
        {.cell_rect = {1, 2, 5, 1}, .elem_offset = 3, .elem_length = 5},
        {.cell_rect = {1, 3, 1, 1}, .elem_offset = 8, .elem_length = 1}
    };
    check_spans(grid, id, text, 3);
    CELG_CHECK(m.calls == 3 && m.last_available == 80.0f);
    CELG_CHECK(c.pos.x == 2 && c.pos.y == 3 && c.current_line_height == 1);
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CHECK_RECT(info.cell_rect, 1, 1, 5, 3);
    CELG_CHECK(info.tag == 7 && info.user_data_size == 10 && celg_group_id_eq(info.group, group));
    CELG_CHECK(celg_chunk_user_data(grid, id, NULL) != desc.user_data);

    /* A tall glyph pushes the next row down by its height. 'W' needs 3 cells;
       the second one has only 2 of 5 left, so the callback stops there. */
    desc = text_desc("aWWb");
    desc.group = group;
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_text, &m, &id));
    const celg_span tall[] = {
        {.cell_rect = {2, 3, 4, 2}, .elem_offset = 0, .elem_length = 2},
        {.cell_rect = {1, 5, 4, 2}, .elem_offset = 2, .elem_length = 2}
    };
    check_spans(grid, id, tall, 2);
    CELG_CHECK(c.pos.x == 5 && c.pos.y == 5 && c.current_line_height == 2);

    /* Mid-row, nothing fits: wrap once and measure again. */
    m.calls = 0;
    desc = text_desc("W");
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_text, &m, &id));
    const celg_span moved = {.cell_rect = {1, 7, 3, 2}, .elem_length = 1};
    check_spans(grid, id, &moved, 1);
    CELG_CHECK_EQ(m.calls, 2);

    /* A run may end early: the rest starts a new row although it would fit. */
    CHECK_OK(celg_cursor_init_in_group(grid, group, 1, &c));
    desc = text_desc("a|b");
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_text, &m, &id));
    const celg_span early[] = {
        {.cell_rect = {1, 1, 2, 1}, .elem_offset = 0, .elem_length = 2},
        {.cell_rect = {1, 2, 1, 1}, .elem_offset = 2, .elem_length = 1}
    };
    check_spans(grid, id, early, 2);

    /* Without wrapping there is no limit, and FIXED rows ignore heights. */
    CHECK_OK(celg_cursor_init(&c, 18, 0, 1));
    desc = text_desc("WWWW");
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_text, &m, NULL));
    CELG_CHECK(isinf(m.last_available) && c.pos.x == 28 && c.current_line_height == 2);
    CHECK_OK(celg_cursor_init(&c, 17, 0, 1));
    CHECK_OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    CHECK_OK(celg_cursor_set_line_advance_mode(&c, CELG_LINE_ADVANCE_FIXED));
    desc = text_desc("WW");
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_text, &m, &id));
    const celg_span fixed[] = {
        {.cell_rect = {17, 0, 3, 2}, .elem_offset = 0, .elem_length = 1},
        {.cell_rect = {17, 1, 3, 2}, .elem_offset = 1, .elem_length = 1}
    };
    check_spans(grid, id, fixed, 2);
    celg_grid_destroy(grid);
}

/* Returns a fixed result for every call. */
typedef struct fixed_measure {
    celg_measure_result result;
    int calls;
    float available[4];
} fixed_measure;

static celg_status measure_fixed(
    const void *user_data, size_t user_data_size, size_t elem_offset, size_t elem_count,
    float available_width_px, celg_measure_result *out_result, void *ctx)
{
    fixed_measure *m = ctx;
    (void)user_data;
    (void)user_data_size;
    (void)elem_offset;
    (void)elem_count;
    CELG_CHECK(m->calls < 4);
    m->available[m->calls++] = available_width_px;
    *out_result = m->result;
    return CELG_OK;
}

/* Takes as many columns as were offered. */
static celg_status measure_all_available(
    const void *user_data, size_t user_data_size, size_t elem_offset, size_t elem_count,
    float available_width_px, celg_measure_result *out_result, void *ctx)
{
    (void)user_data;
    (void)user_data_size;
    (void)elem_offset;
    (void)elem_count;
    (void)ctx;
    *out_result = (celg_measure_result){available_width_px, 1.0f, 0.0f, 1};
    return CELG_OK;
}

static void test_measured_edges(void)
{
    celg_grid *grid = make_grid(10, 10);
    celg_chunk_desc desc = celg_chunk_desc_default();
    celg_chunk_info info;
    celg_chunk_id id;
    celg_cursor c;

    /* A callback that ignores the limit: retried on a new row, then kept. */
    fixed_measure wide = {.result = {200.0f, 0.0f, 0.0f, 1}};
    desc.elem_length = 1;
    CHECK_OK(celg_cursor_init_in_group(grid, CELG_GROUP_NONE, 1, &c));
    CHECK_OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    put(grid, &c, CELG_GROUP_NONE, 1, 1, 0, 0);
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &wide, &id));
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CHECK_RECT(info.cell_rect, 0, 1, 13, 1);
    CELG_CHECK(wide.calls == 2 && wide.available[0] == 144.0f && wide.available[1] == 160.0f);
    /* Past the edge: a new row before measuring at all. */
    wide.calls = 0;
    wide.result.width_px = 0.0f;
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &wide, &id));
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CHECK_RECT(info.cell_rect, 0, 2, 1, 1);
    CELG_CHECK_EQ(wide.calls, 1);

    /* Partial consumption without wrapping stays on the row. */
    fixed_measure half = {.result = {20.0f, 5.0f, 0.0f, 2}};
    desc.elem_offset = 3;
    desc.elem_length = 4;
    CHECK_OK(celg_cursor_init(&c, 8, 0, 1));
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &half, &id));
    const celg_span row[] = {
        {.cell_rect = {8, 0, 2, 1}, .elem_offset = 3, .elem_length = 2},
        {.cell_rect = {10, 0, 2, 1}, .elem_offset = 5, .elem_length = 2}
    };
    check_spans(grid, id, row, 2);

    /* A huge row width is limited to FLT_MAX. */
    desc.elem_length = 1;
    CHECK_OK(celg_grid_resize(grid, 10, 10, FLT_MAX, 1.0f));
    CHECK_OK(celg_cursor_init(&c, 0, 0, 1));
    CHECK_OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    half = (fixed_measure){.result = {1.0f, 1.0f, 0.0f, 1}};
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &half, NULL));
    CELG_CHECK_EQ(half.available[0], FLT_MAX);

    /* Filling the offered width exactly never overhangs, whichever way the
       width was rounded to a float. */
    CHECK_OK(celg_grid_resize(grid, 50, 10, 1.1f, 1.0f));
    for (int32_t cols = 1; cols <= 50; ++cols) {
        CHECK_OK(celg_cursor_init(&c, 50 - cols, 0, 1));
        CHECK_OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
        CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_all_available, NULL, &id));
        CHECK_OK(celg_chunk_get_info(grid, id, &info));
        CHECK_RECT(info.cell_rect, 50 - cols, 0, cols, 1);
    }
    celg_grid_destroy(grid);
}

static void test_measured_failures(void)
{
    tracker t = {0};
    celg_grid_config config = tracked_config(&t);
    celg_grid *grid = NULL;
    celg_cursor c;
    celg_chunk_id id;
    text_measure m = {0};
    celg_chunk_desc desc = text_desc("abcdefgh");

    config.cols = 3;
    config.rows = 3;
    CHECK_OK(celg_grid_create(&config, &grid));
    CHECK_OK(celg_cursor_init(&c, 0, 0, 1));
    CHECK_OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    put(grid, &c, CELG_GROUP_NONE, 1, 1, 0, 0);
    const celg_cursor before = c;
    const size_t bytes = t.bytes;

#define CHECK_REJECTED(expected, grid_, cursor_, desc_, fn_)                                   \
    do {                                                                                       \
        id = (celg_chunk_id){1u, 1u};                                                          \
        CELG_CHECK_EQ(celg_cursor_put_measured(grid_, cursor_, desc_, fn_, &m, &id), expected);\
        CELG_CHECK(celg_chunk_id_is_none(id));                                                 \
        CELG_CHECK_EQ(memcmp(&before, &c, sizeof c), 0);                                       \
        CELG_CHECK(celg_grid_chunk_count(grid) == 1 && t.bytes == bytes);                      \
    } while (0)

    CHECK_REJECTED(CELG_ERR_INVALID_ARG, NULL, &c, &desc, measure_text);
    CHECK_REJECTED(CELG_ERR_INVALID_ARG, grid, NULL, &desc, measure_text);
    CHECK_REJECTED(CELG_ERR_INVALID_ARG, grid, &c, NULL, measure_text);
    CHECK_REJECTED(CELG_ERR_INVALID_ARG, grid, &c, &desc, NULL);
    celg_chunk_desc bad = desc;
    bad.elem_length = 0;
    CHECK_REJECTED(CELG_ERR_INVALID_ARG, grid, &c, &bad, measure_text);
    bad.elem_length = SIZE_MAX;
    bad.elem_offset = 1;
    CHECK_REJECTED(CELG_ERR_INVALID_ARG, grid, &c, &bad, measure_text);
    bad = desc;
    bad.user_data = NULL;
    CHECK_REJECTED(CELG_ERR_INVALID_ARG, grid, &c, &bad, measure_text);
    bad = desc;
    bad.group = (celg_group_id){2u, 2u};
    CHECK_REJECTED(CELG_ERR_INVALID_HANDLE, grid, &c, &bad, measure_text);
    celg_cursor broken = c;
    broken.wrap_mode = (celg_wrap_mode)7;
    CHECK_REJECTED(CELG_ERR_INVALID_ARG, grid, &broken, &desc, measure_text);
    broken = c;
    broken.advance_mode = (celg_line_advance_mode)7;
    CHECK_REJECTED(CELG_ERR_INVALID_ARG, grid, &broken, &desc, measure_text);
    broken = c;
    broken.bounds.w = 1;
    CHECK_REJECTED(CELG_ERR_INVALID_ARG, grid, &broken, &desc, measure_text);
    CELG_CHECK_EQ(m.calls, 0);

    /* Callback errors and bad metrics after two spans were collected. */
    m = (text_measure){.fail_call = 3, .status = CELG_ERR_UNSUPPORTED};
    CHECK_REJECTED(CELG_ERR_UNSUPPORTED, grid, &c, &desc, measure_text);
    CELG_CHECK_EQ(m.calls, 3);
    const struct { celg_measure_result result; celg_status expected; } metrics[] = {
        {{NAN, 1.0f, 0.0f, 1}, CELG_ERR_INVALID_ARG},
        {{-1.0f, 1.0f, 0.0f, 1}, CELG_ERR_INVALID_ARG},
        {{INFINITY, 1.0f, 0.0f, 1}, CELG_ERR_INVALID_ARG},
        {{1.0f, NAN, 0.0f, 1}, CELG_ERR_INVALID_ARG},
        {{1.0f, -1.0f, 0.0f, 1}, CELG_ERR_INVALID_ARG},
        {{1.0f, INFINITY, 0.0f, 1}, CELG_ERR_INVALID_ARG},
        {{1.0f, 1.0f, 0.0f, 4}, CELG_ERR_INVALID_ARG}, /* Only 3 are left. */
        {{1.0f, 1.0f, 0.0f, SIZE_MAX}, CELG_ERR_INVALID_ARG},
        {{1.0f, 1.0f, 0.0f, 0}, CELG_ERR_OUT_OF_BOUNDS}, /* At a row start. */
        {{1e30f, 1.0f, 0.0f, 1}, CELG_ERR_OUT_OF_BOUNDS},
        {{1.0f, 1e30f, 0.0f, 1}, CELG_ERR_OUT_OF_BOUNDS}
    };
    for (size_t i = 0; i < sizeof metrics / sizeof metrics[0]; ++i) {
        m = (text_measure){.fail_call = 3, .bad = metrics[i].result};
        CHECK_REJECTED(metrics[i].expected, grid, &c, &desc, measure_text);
        CELG_CHECK_EQ(m.calls, 3);
    }

    /* Nothing fits anywhere: one retry on a new row, then give up. */
    bad = text_desc("W");
    CHECK_OK(celg_grid_resize(grid, 2, 3, 16.0f, 16.0f));
    m = (text_measure){0};
    CHECK_REJECTED(CELG_ERR_OUT_OF_BOUNDS, grid, &c, &bad, measure_text);
    CELG_CHECK_EQ(m.calls, 2);
    CHECK_OK(celg_grid_resize(grid, 3, 3, 16.0f, 16.0f));

    /* Rows that start right of the edge have no room at all. */
    broken = c;
    broken.bounds = (celg_rect_i32){-5, 0, 5, 1};
    broken.line_height = 0; /* Newlines alone would go on forever. */
    m = (text_measure){0};
    CHECK_REJECTED(CELG_ERR_OUT_OF_BOUNDS, grid, &broken, &desc, measure_text);
    CELG_CHECK_EQ(m.calls, 0);

    /* Coordinate overflow while wrapping and while advancing. */
    broken = c;
    broken.pos.y = INT32_MAX - 1;
    CHECK_REJECTED(CELG_ERR_OUT_OF_BOUNDS, grid, &broken, &desc, measure_text);
    CELG_CHECK(broken.pos.x == 1 && broken.pos.y == INT32_MAX - 1);
    CHECK_OK(celg_cursor_init(&broken, INT32_MAX - 7, 0, 1));
    CHECK_REJECTED(CELG_ERR_OUT_OF_BOUNDS, grid, &broken, &desc, measure_text);
    CELG_CHECK_EQ(broken.pos.x, INT32_MAX - 7);
#undef CHECK_REJECTED
    celg_grid_destroy(grid);
    CELG_CHECK(t.live == 0 && t.bytes == 0);
}

/* Fails each allocation in turn. 40 rows make the temporary buffer grow. */
static void test_measured_allocation_failures(void)
{
    char text[40];
    memset(text, 'x', sizeof text);
    size_t k = 1;
    for (;; ++k) {
        tracker t = {0};
        celg_grid_config config = tracked_config(&t);
        celg_grid *grid = NULL;
        celg_chunk_desc desc = celg_chunk_desc_default();
        celg_chunk_id id = {1u, 1u};
        celg_cursor c;
        text_measure m = {0};

        config.cols = 1;
        CHECK_OK(celg_grid_create(&config, &grid));
        CHECK_OK(celg_cursor_init(&c, 0, 0, 1));
        CHECK_OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
        const celg_cursor before = c;
        desc.user_data = text;
        desc.user_data_size = sizeof text;
        desc.elem_length = sizeof text;
        t.fail_at = t.calls + k;
        const celg_status status =
            celg_cursor_put_measured(grid, &c, &desc, measure_text, &m, &id);
        if (status == CELG_OK) {
            celg_chunk_info info;
            CHECK_OK(celg_chunk_get_info(grid, id, &info));
            CELG_CHECK(info.span_count == 40 && info.cell_rect.h == 40);
            CELG_CHECK(c.pos.x == 1 && c.pos.y == 39);
            /* Grid, slots, user data and spans: the scratch buffer is gone. */
            CELG_CHECK_EQ(t.live, 4);
        } else {
            CELG_CHECK_EQ(status, CELG_ERR_OUT_OF_MEMORY);
            CELG_CHECK(celg_chunk_id_is_none(id) && celg_grid_chunk_count(grid) == 0);
            CELG_CHECK_EQ(memcmp(&before, &c, sizeof c), 0);
            CELG_CHECK(t.live <= 2); /* The grid and perhaps its slot array. */
        }
        celg_grid_destroy(grid);
        CELG_CHECK(t.live == 0 && t.bytes == 0);
        if (status == CELG_OK) {
            break;
        }
    }
    CELG_CHECK_EQ(k, 7); /* Buffer x3, slots, user data, spans. */
}

static void test_span_hits(void)
{
    celg_grid *grid = make_grid(10, 10);
    celg_hit_result hits[8];
    size_t total = 0;
    const celg_rect_i32 rects[] = {{2, 0, 3, 1}, {0, 1, 5, 1}, {1, 0, 2, 3}};
    const celg_group_id group = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, true);
    const celg_chunk_id low = add_chunk(grid, group, 0, 0, 10, 10);
    const celg_chunk_id id = add_spans(grid, group, rects, 3);

    check_span_hit(grid, 4, 0, id, 0);
    check_span_hit(grid, 0, 1, id, 1);
    check_span_hit(grid, 1, 2, id, 2);
    check_chunk_hit(grid, 0, 0, low); /* In the bounding box, in no span. */
    check_chunk_hit(grid, 4, 2, low);
    check_span_hit(grid, 2, 0, id, 2);
    check_span_hit(grid, 2, 1, id, 2);
    CHECK_OK(celg_hit_test_pixel(grid, 20.0f, 20.0f, &hits[0]));
    CELG_CHECK_EQ(hits[0].span_index, 2);

    /* All spans on a cell, by policy, above the older chunk. */
    for (int earlier = 0; earlier < 2; ++earlier) {
        CHECK_OK(celg_grid_set_overlap_policy(
            grid, earlier ? CELG_OVERLAP_EARLIER_WINS : CELG_OVERLAP_LATER_WINS));
        CHECK_OK(celg_hit_test_cell_all(grid, 2, 1, hits, 8, &total));
        CELG_CHECK_EQ(total, 4);
        const size_t first = earlier ? 1 : 0;
        CELG_CHECK(celg_chunk_id_eq(hits[earlier ? 0 : 2].chunk, low));
        CELG_CHECK(celg_chunk_id_eq(hits[first].chunk, id));
        CELG_CHECK(celg_chunk_id_eq(hits[first + 1].chunk, id));
        CELG_CHECK_EQ(hits[first].span_index, earlier ? 1 : 2);
        CELG_CHECK_EQ(hits[first + 1].span_index, earlier ? 2 : 1);
        CELG_CHECK_EQ(hits[first].elem_offset, 10 * hits[first].span_index);
        CELG_CHECK_EQ(hits[3].kind, CELG_HIT_GROUP_BACKGROUND);
        CELG_CHECK_EQ(hits[3].span_index, 0);
        celg_hit_result few[3];
        CELG_CHECK_EQ(celg_hit_test_cell_all(grid, 2, 1, few, 2, &total),
                      CELG_ERR_BUFFER_TOO_SMALL);
        for (size_t i = 0; i < 2; ++i) {
            CELG_CHECK(celg_chunk_id_eq(few[i].chunk, hits[i].chunk));
            CELG_CHECK_EQ(few[i].span_index, hits[i].span_index);
        }
    }
    CHECK_OK(celg_chunk_set_visible(grid, low, false));
    check_span_hit(grid, 2, 0, id, 0);
    check_span_hit(grid, 2, 1, id, 1);

    celg_nav_result r;
    CHECK_OK(celg_nav_step_cell(grid, (celg_cell_pos){0, 2}, CELG_DIR_E, NULL, &r));
    check_moved_to_span(&r, id, 2, 1, 2);
    CHECK_OK(celg_nav_step_cell(grid, (celg_cell_pos){5, 5}, CELG_DIR_E, NULL, &r));
    CELG_CHECK(r.hit == CELG_HIT_GROUP_BACKGROUND && r.span_index == 0);
    celg_grid_destroy(grid);
}

static void test_span_occlusion(void)
{
    celg_grid *grid = make_grid(10, 10);
    celg_nav_options options = celg_nav_options_default();
    celg_nav_result r;
    const celg_cell_pos west = {0, 5};
    const celg_rect_i32 target[] = {{2, 1, 2, 1}, {2, 3, 4, 2}, {20, 20, 1, 1}};
    const celg_rect_i32 covers[] = {{1, 1, 4, 1}, {2, 3, 1, 2}, {3, 3, 3, 1}, {3, 4, 3, 1}};
    const celg_group_id group = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 0, false);
    const celg_chunk_id id = add_spans(grid, group, target, 3);

    options.scope = CELG_NAV_SCOPE_GROUP;
    options.group = group;

    /* The cover spans hide the target exactly; off-grid spans do not count. */
    celg_chunk_id cover = add_spans(grid, CELG_GROUP_NONE, covers, 4);
    CHECK_OK(celg_nav_move_from_cell(grid, west, CELG_DIR_E, &options, &r));
    check_not_found(&r);

    /* Any missing cover span exposes a cell, even though the bounding box of
       the cover still contains the target. */
    for (size_t skip = 0; skip < 4; ++skip) {
        celg_rect_i32 some[4];
        for (size_t i = 0; i < 4; ++i) {
            some[i] = covers[i == skip ? (i + 1) % 4 : i];
        }
        CHECK_OK(celg_chunk_destroy(grid, cover));
        cover = add_spans(grid, CELG_GROUP_NONE, some, 4);
        CHECK_OK(celg_nav_move_from_cell(grid, west, CELG_DIR_E, &options, &r));
        check_moved(&r, id, false);
    }

    /* A chunk does not occlude itself. */
    CHECK_OK(celg_chunk_destroy(grid, cover));
    const celg_rect_i32 stacked[] = {{2, 2, 1, 1}, {2, 2, 1, 1}, {1, 1, 3, 3}};
    CHECK_OK(celg_chunk_destroy(grid, id));
    const celg_chunk_id self = add_spans(grid, group, stacked, 3);
    CHECK_OK(celg_nav_move_from_cell(grid, west, CELG_DIR_E, &options, &r));
    check_moved(&r, self, false);
    celg_grid_destroy(grid);
}

static void test_span_navigation(void)
{
    celg_grid *grid = make_grid(20, 20);
    celg_nav_options options = celg_nav_options_default();
    celg_nav_result r;

    /* A link that wraps from the end of row 5 to the start of row 6. */
    const celg_rect_i32 link_rects[] = {{15, 5, 5, 1}, {0, 6, 4, 1}};
    const celg_chunk_id link = add_spans(grid, CELG_GROUP_NONE, link_rects, 2);
    const celg_chunk_id right = add_chunk(grid, CELG_GROUP_NONE, 10, 6, 2, 1);
    const celg_chunk_id left = add_chunk(grid, CELG_GROUP_NONE, 8, 5, 2, 1);

    /* Each candidate is reached from the nearest origin span, and never the
       origin itself although its other span lies ahead. */
    CHECK_OK(celg_nav_move_chunk(grid, link, CELG_DIR_E, NULL, &r));
    check_moved_to_span(&r, right, 0, 10, 6);
    CHECK_OK(celg_nav_move_chunk(grid, link, CELG_DIR_W, NULL, &r));
    check_moved_to_span(&r, left, 0, 8, 5);
    /* In the other direction, the span in the same row is selected. */
    CHECK_OK(celg_nav_move_chunk(grid, right, CELG_DIR_W, NULL, &r));
    check_moved_to_span(&r, link, 1, 0, 6);
    CHECK_OK(celg_nav_move_chunk(grid, left, CELG_DIR_E, NULL, &r));
    check_moved_to_span(&r, link, 0, 15, 5);
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){2, 0}, CELG_DIR_S, NULL, &r));
    check_moved_to_span(&r, link, 1, 0, 6);
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){17, 0}, CELG_DIR_S, NULL, &r));
    check_moved_to_span(&r, link, 0, 15, 5);
    /* The chunk under the cell is excluded with all its spans. */
    CHECK_OK(celg_chunk_set_visible(grid, right, false));
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){1, 6}, CELG_DIR_E, NULL, &r));
    check_moved_to_span(&r, left, 0, 8, 5);

    /* Wrapping shifts every origin span and keeps its own rows. */
    CHECK_OK(celg_chunk_set_visible(grid, right, true));
    CHECK_OK(celg_chunk_set_cell_rect(grid, left, (celg_rect_i32){0, 5, 1, 1}));
    CHECK_OK(celg_chunk_set_cell_rect(grid, right, (celg_rect_i32){0, 4, 1, 1}));
    CHECK_OK(celg_chunk_destroy(grid, link));
    const celg_rect_i32 edge_rects[] = {{18, 9, 2, 1}, {18, 5, 2, 1}};
    const celg_chunk_id edge = add_spans(grid, CELG_GROUP_NONE, edge_rects, 2);
    CHECK_OK(celg_nav_move_chunk(grid, edge, CELG_DIR_E, &options, &r));
    check_not_found(&r);
    options.wrap = true;
    CHECK_OK(celg_nav_move_chunk(grid, edge, CELG_DIR_E, &options, &r));
    check_moved(&r, left, true);
    CHECK_OK(celg_nav_move_chunk(grid, left, CELG_DIR_W, &options, &r));
    check_moved(&r, edge, true);
    check_moved_to_span(&r, edge, 1, 18, 5);
    celg_grid_clear(grid);

    /* Equal pairs: the lowest span index, whatever the overlap policy. */
    const celg_rect_i32 tied[] = {{5, 12, 1, 1}, {5, 8, 1, 1}, {5, 12, 1, 1}};
    const celg_chunk_id a = add_spans(grid, CELG_GROUP_NONE, tied, 3);
    for (int earlier = 0; earlier < 2; ++earlier) {
        CHECK_OK(celg_grid_set_overlap_policy(
            grid, earlier ? CELG_OVERLAP_EARLIER_WINS : CELG_OVERLAP_LATER_WINS));
        CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){0, 10}, CELG_DIR_E, NULL, &r));
        check_moved_to_span(&r, a, 0, 5, 12);
    }
    /* Across chunks, the order comes before the span index. */
    const celg_rect_i32 later[] = {{15, 0, 1, 1}, {5, 8, 1, 1}};
    const celg_chunk_id b = add_spans(grid, CELG_GROUP_NONE, later, 2);
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){0, 10}, CELG_DIR_E, NULL, &r));
    check_moved_to_span(&r, a, 0, 5, 12);
    CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_LATER_WINS));
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){0, 10}, CELG_DIR_E, NULL, &r));
    check_moved_to_span(&r, b, 1, 5, 8);
    celg_grid_destroy(grid);
}

/* --- Phase 3: pixel-continuous chunks ------------------------------------------ */

static celg_grid *make_pixel_grid(tracker *t, float cell_w, float cell_h)
{
    celg_grid_config config = t != NULL ? tracked_config(t) : celg_grid_config_default();
    celg_grid *grid = NULL;
    config.cols = 20;
    config.rows = 10;
    config.cell_w = cell_w;
    config.cell_h = cell_h;
    CHECK_OK(celg_grid_create(&config, &grid));
    return grid;
}

static celg_chunk_id add_pixels(celg_grid *grid, celg_group_id group, celg_rect_f32 rect)
{
    celg_chunk_desc desc = celg_chunk_desc_default();
    celg_chunk_id id;
    desc.group = group;
    CHECK_OK(celg_chunk_create_pixel_rect(grid, &desc, rect, &id));
    return id;
}

static celg_hit_result pixel_hit(const celg_grid *grid, float px, float py)
{
    celg_hit_result hit;
    CHECK_OK(celg_hit_test_pixel(grid, px, py, &hit));
    return hit;
}

static celg_chunk_id pixel_chunk(const celg_grid *grid, float px, float py)
{
    return pixel_hit(grid, px, py).chunk;
}

static void test_pixel_rect_to_cells(void)
{
    celg_grid *grid = make_pixel_grid(NULL, 10.0f, 20.0f);
    const struct {
        celg_rect_f32 in;
        celg_rect_i32 out;
    } good[] = {
        {{0, 0, 10, 20}, {0, 0, 1, 1}},
        {{9.5f, 19.5f, 1, 1}, {0, 0, 2, 2}},
        {{10, 20, 10.001f, 20}, {1, 1, 2, 1}},
        {{-0.5f, -20, 0.5f, 20}, {-1, -1, 1, 1}},
        {{20, 40, 0, 0}, {2, 2, 1, 1}}, /* Empty: the cell of its corner. */
        {{25, 45, 0, 0}, {2, 2, 1, 1}},
        {{1e9f, 0, 1e-30f, 1}, {100000000, 0, 1, 1}}, /* The width vanishes in the sum. */
        {{-2147483648.0f * 10.0f, 0, 1, 1}, {INT32_MIN, 0, 1, 1}}
    };
    const celg_rect_f32 bad[] = {
        {NAN, 0, 1, 1}, {0, INFINITY, 1, 1}, {0, 0, NAN, 1}, {0, 0, 1, INFINITY},
        {0, 0, -1, 1}, {0, 0, 1, -0.5f}
    };
    const celg_rect_f32 outside[] = {
        {2147483648.0f * 10.0f, 0, 0, 1}, {-2147484000.0f * 10.0f, 0, 1, 1},
        {0, 0, 2147483648.0f * 10.0f, 1}, {0, FLT_MAX, 1, FLT_MAX}, {0, 0, 1, FLT_MAX}
    };
    celg_rect_i32 cells = {7, 7, 7, 7};
    celg_chunk_id id = {1u, 1u};
    const celg_chunk_desc desc = celg_chunk_desc_default();

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        CELG_CHECK_EQ(celg_pixel_rect_to_cells(grid, bad[i], &cells), CELG_ERR_INVALID_ARG);
        CELG_CHECK_EQ(celg_chunk_create_pixel_rect(grid, &desc, bad[i], &id),
                      CELG_ERR_INVALID_ARG);
        CELG_CHECK(celg_chunk_id_is_none(id));
    }
    for (size_t i = 0; i < sizeof outside / sizeof outside[0]; ++i) {
        CELG_CHECK_EQ(celg_pixel_rect_to_cells(grid, outside[i], &cells), CELG_ERR_OUT_OF_BOUNDS);
        CELG_CHECK_EQ(celg_chunk_create_pixel_rect(grid, &desc, outside[i], NULL),
                      CELG_ERR_OUT_OF_BOUNDS);
    }
    CELG_CHECK_EQ(celg_pixel_rect_to_cells(NULL, good[0].in, &cells), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_pixel_rect_to_cells(grid, good[0].in, NULL), CELG_ERR_INVALID_ARG);
    CHECK_RECT(cells, 7, 7, 7, 7);
    for (size_t i = 0; i < sizeof good / sizeof good[0]; ++i) {
        CHECK_OK(celg_pixel_rect_to_cells(grid, good[i].in, &cells));
        CHECK_RECT(cells, good[i].out.x, good[i].out.y, good[i].out.w, good[i].out.h);
    }
    celg_grid_destroy(grid);

    /* Cell sizes that are not exact: the right edge is always covered, and by
       no more than one cell. */
    grid = make_pixel_grid(NULL, 0.1f, 1.1f);
    for (int i = 0; i < 2000; ++i) {
        const celg_rect_f32 rect = {(float)i * 0.1f, 0.0f, (float)(i % 7 + 1) * 0.1f, 1.1f};
        CHECK_OK(celg_pixel_rect_to_cells(grid, rect, &cells));
        const double right = (double)rect.x + (double)rect.w;
        CELG_CHECK((double)cells.x * (double)0.1f <= (double)rect.x);
        CELG_CHECK((double)(cells.x + cells.w) * (double)0.1f >= right);
        CELG_CHECK((double)(cells.x + cells.w - 1) * (double)0.1f < right);
        CELG_CHECK(cells.y == 0 && cells.h == 1);
    }
    celg_grid_destroy(grid);
}

static void test_pixel_chunks(void)
{
    celg_grid *grid = make_pixel_grid(NULL, 10.0f, 20.0f);
    celg_chunk_desc desc = celg_chunk_desc_default();
    celg_chunk_info info;
    celg_chunk_id id;
    celg_span out[2];
    /* The bogus cell rectangles must be ignored. */
    const celg_span spans[] = {
        {{0, 0, -1, 0}, {12.5f, 3.0f, 20.0f, 9.5f}, 4, 5},
        {{9, 9, 9, 9}, {5.25f, 15.0f, 1.5f, 12.0f}, 9, 2}
    };

    desc.cell_rect = (celg_rect_i32){0, 0, 0, 0};
    desc.z_order = -3;
    CHECK_OK(celg_chunk_create_pixel_spans(grid, &desc, spans, 2, &id));
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CELG_CHECK_EQ(info.layout_mode, CELG_LAYOUT_PIXEL_CONTINUOUS);
    CELG_CHECK(info.span_count == 2 && info.z_order == -3);
    CHECK_RECT(info.cell_rect, 0, 0, 4, 2);
    CHECK_RECT(info.pixel_rect, 5.25f, 3.0f, 27.25f, 24.0f);
    CHECK_OK(celg_chunk_get_spans(grid, id, out, 2, NULL));
    CHECK_RECT(out[0].cell_rect, 1, 0, 3, 1);
    CHECK_RECT(out[1].cell_rect, 0, 0, 1, 2);
    CHECK_RECT(out[1].pixel_rect, 5.25f, 15.0f, 1.5f, 12.0f);
    CELG_CHECK(out[1].elem_offset == 9 && out[1].elem_length == 2);

    /* The setters switch the mode and keep the first element range. */
    CHECK_OK(celg_chunk_set_pixel_rect(grid, id, (celg_rect_f32){31.0f, 41.0f, 0.1f, 0.3f}));
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CHECK_RECT(info.cell_rect, 3, 2, 1, 1);
    CHECK_RECT(info.pixel_rect, 31.0f, 41.0f, 0.1f, 0.3f); /* Exact for one span. */
    CELG_CHECK_EQ(info.span_count, 1);
    CHECK_OK(celg_chunk_set_cell_rect(grid, id, (celg_rect_i32){2, 1, 2, 1}));
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CELG_CHECK_EQ(info.layout_mode, CELG_LAYOUT_CELL_SNAP);
    CHECK_RECT(info.pixel_rect, 20.0f, 20.0f, 20.0f, 20.0f);

    /* Failures leave the chunk alone. */
    const celg_rect_f32 far_away = {FLT_MAX, 0, 1, 1};
    CELG_CHECK_EQ(celg_chunk_set_pixel_rect(grid, id, far_away), CELG_ERR_OUT_OF_BOUNDS);
    CELG_CHECK_EQ(celg_chunk_set_pixel_rect(grid, id, (celg_rect_f32){0, 0, NAN, 1}),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_chunk_set_pixel_rect(NULL, id, spans[0].pixel_rect), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_chunk_set_pixel_rect(grid, CELG_CHUNK_NONE, spans[0].pixel_rect),
                  CELG_ERR_INVALID_HANDLE);
    CHECK_OK(celg_chunk_get_spans(grid, id, out, 1, NULL));
    CHECK_RECT(out[0].cell_rect, 2, 1, 2, 1);
    CELG_CHECK(out[0].elem_offset == 4 && out[0].elem_length == 5);
    CHECK_OK(celg_chunk_set_z_order(grid, id, INT32_MAX));
    CELG_CHECK_EQ(celg_chunk_set_z_order(grid, CELG_CHUNK_NONE, 0), CELG_ERR_INVALID_HANDLE);
    CELG_CHECK_EQ(celg_chunk_set_z_order(NULL, id, 0), CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CELG_CHECK_EQ(info.z_order, INT32_MAX);

    /* Each span fits, but the bounding box does not. Bad spans come first. */
    celg_span wide[] = {
        {.pixel_rect = {-2e10f, 0, 1, 1}}, {.pixel_rect = {2e10f, 0, 1, 1}},
        {{0, 0, 0, 0}, {0.0f, 0.0f, 0.0f, 0.0f}, 0, 0}
    };
    CELG_CHECK_EQ(celg_chunk_create_pixel_spans(grid, &desc, wide, 2, &id), CELG_ERR_OUT_OF_BOUNDS);
    CELG_CHECK(celg_chunk_id_is_none(id));
    wide[2].pixel_rect.w = -1.0f;
    CELG_CHECK_EQ(celg_chunk_create_pixel_spans(grid, &desc, wide, 3, &id), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_chunk_create_pixel_spans(grid, &desc, spans, 0, &id), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_chunk_create_pixel_spans(grid, &desc, NULL, 1, &id), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_chunk_create_pixel_spans(
                      grid, &desc, spans, SIZE_MAX / sizeof(celg_span) + 1u, &id),
                  CELG_ERR_OUT_OF_MEMORY);
    CELG_CHECK_EQ(celg_chunk_create_pixel_rect(grid, NULL, spans[0].pixel_rect, &id),
                  CELG_ERR_INVALID_ARG);
    desc.group = (celg_group_id){9u, 9u};
    CELG_CHECK_EQ(celg_chunk_create_pixel_rect(grid, &desc, spans[0].pixel_rect, &id),
                  CELG_ERR_INVALID_HANDLE);
    CELG_CHECK_EQ(celg_grid_chunk_count(grid), 1);
    celg_grid_destroy(grid);
}

static void test_pixel_chunk_memory(void)
{
    const celg_span spans[] = {{.pixel_rect = {0, 0, 5, 5}}, {.pixel_rect = {9, 9, 5, 5}}};
    celg_chunk_desc desc = celg_chunk_desc_default();
    desc.user_data = "data";
    desc.user_data_size = 5;

    /* User data, spans, slots: any failure restores the exact footprint. */
    for (size_t fail = 1; fail <= 3; ++fail) {
        tracker t = {0};
        celg_grid *grid = make_pixel_grid(&t, 10.0f, 20.0f);
        const size_t bytes = t.bytes;
        t.fail_at = t.calls + fail;
        CELG_CHECK_EQ(celg_chunk_create_pixel_spans(grid, &desc, spans, 2, NULL),
                      CELG_ERR_OUT_OF_MEMORY);
        CELG_CHECK(t.live == 1 && t.bytes == bytes);
        CELG_CHECK(grid->chunk_capacity == 0u && grid->chunk_used == 0u && grid->next_seq == 1u);
        celg_grid_destroy(grid);
        CELG_CHECK_EQ(t.live, 0);
    }

    tracker t = {0};
    celg_grid *grid = make_pixel_grid(&t, 10.0f, 20.0f);
    celg_chunk_id id;
    desc.user_data_size = 0;
    CHECK_OK(celg_chunk_create_pixel_spans(grid, &desc, spans, 2, &id));
    const size_t bytes = t.bytes;
    const size_t calls = t.calls;
    (void)add_pixels(grid, CELG_GROUP_NONE, spans[0].pixel_rect);
    CELG_CHECK_EQ(t.calls, calls); /* A single span is stored inline. */
    CHECK_OK(celg_chunk_set_pixel_rect(grid, id, spans[1].pixel_rect));
    CELG_CHECK(t.calls == calls && t.bytes == bytes - sizeof spans);
    celg_grid_destroy(grid);
    CELG_CHECK_EQ(t.live, 0);
}

static void test_pixel_resize(void)
{
    celg_grid *grid = make_pixel_grid(NULL, 10.0f, 20.0f);
    const celg_chunk_id snapped = add_chunk(grid, CELG_GROUP_NONE, 1, 2, 3, 4);
    const celg_span spans[] = {
        {.pixel_rect = {15, 15, 20, 20}}, {.pixel_rect = {-1e6f, 0, 1, 1}}
    };
    const celg_chunk_desc desc = celg_chunk_desc_default();
    celg_chunk_info info;
    celg_chunk_id id;
    celg_span out[2];
    CHECK_OK(celg_chunk_create_pixel_spans(grid, &desc, spans, 2, &id));

    CHECK_OK(celg_grid_resize(grid, 30, 15, 5.0f, 5.0f));
    CHECK_OK(celg_chunk_get_info(grid, snapped, &info));
    CHECK_RECT(info.cell_rect, 1, 2, 3, 4);
    CHECK_RECT(info.pixel_rect, 5.0f, 10.0f, 15.0f, 20.0f);
    CHECK_OK(celg_chunk_get_spans(grid, id, out, 2, NULL));
    CHECK_RECT(out[0].cell_rect, 3, 3, 4, 4);
    CHECK_RECT(out[0].pixel_rect, 15.0f, 15.0f, 20.0f, 20.0f);
    CHECK_RECT(out[1].cell_rect, -200000, 0, 1, 1);
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CHECK_RECT(info.cell_rect, -200000, 0, 200007, 7);

    /* 1e-6: a span out of range. 4.6567e-4: only their bounding box. */
    const float too_small[] = {1e-6f, 4.6567e-4f};
    for (size_t i = 0; i < 2; ++i) {
        celg_rect_i32 cells;
        celg_grid *probe = make_pixel_grid(NULL, too_small[i], 5.0f);
        CELG_CHECK_EQ(celg_pixel_rect_to_cells(probe, spans[1].pixel_rect, &cells),
                      i == 0 ? CELG_ERR_OUT_OF_BOUNDS : CELG_OK);
        celg_grid_destroy(probe);

        CELG_CHECK_EQ(celg_grid_resize(grid, 9, 9, too_small[i], 7.0f), CELG_ERR_OUT_OF_BOUNDS);
        celg_grid_metrics metrics;
        CHECK_OK(celg_grid_get_metrics(grid, &metrics));
        CELG_CHECK(metrics.cols == 30 && metrics.rows == 15);
        CELG_CHECK(metrics.cell_w == 5.0f && metrics.cell_h == 5.0f);
        CHECK_OK(celg_chunk_get_info(grid, snapped, &info));
        CHECK_RECT(info.pixel_rect, 5.0f, 10.0f, 15.0f, 20.0f);
        CHECK_OK(celg_chunk_get_info(grid, id, &info));
        CHECK_RECT(info.cell_rect, -200000, 0, 200007, 7);
        CHECK_OK(celg_chunk_get_spans(grid, id, out, 2, NULL));
        CHECK_RECT(out[0].cell_rect, 3, 3, 4, 4);
        CHECK_RECT(out[1].cell_rect, -200000, 0, 1, 1);
    }
    /* Dead chunks do not count. */
    CHECK_OK(celg_chunk_destroy(grid, id));
    CHECK_OK(celg_grid_resize(grid, 9, 9, 1e-6f, 7.0f));
    celg_grid_destroy(grid);
}

static void test_pixel_hits(void)
{
    celg_grid *grid = make_pixel_grid(NULL, 10.0f, 20.0f);
    celg_hit_result hits[4];
    size_t total;

    /* [12.5, 27.5) x [5, 15): cells 1 and 2 of row 0. */
    const celg_chunk_id a = add_pixels(grid, CELG_GROUP_NONE, (celg_rect_f32){12.5f, 5, 15, 10});
    CELG_CHECK(celg_chunk_id_eq(pixel_chunk(grid, 12.5f, 5.0f), a));
    CELG_CHECK_EQ(pixel_hit(grid, nextafterf(12.5f, 0.0f), 5.0f).kind, CELG_HIT_EMPTY_CELL);
    CELG_CHECK_EQ(pixel_hit(grid, 12.5f, nextafterf(5.0f, 0.0f)).kind, CELG_HIT_EMPTY_CELL);
    CELG_CHECK(celg_chunk_id_eq(
        pixel_chunk(grid, nextafterf(27.5f, 0.0f), nextafterf(15.0f, 0.0f)), a));
    CELG_CHECK_EQ(pixel_hit(grid, 27.5f, 10.0f).kind, CELG_HIT_EMPTY_CELL);
    CELG_CHECK_EQ(pixel_hit(grid, 20.0f, 15.0f).kind, CELG_HIT_EMPTY_CELL);
    CELG_CHECK_EQ(pixel_hit(grid, 27.5f, 10.0f).cell.x, 2);
    check_chunk_hit(grid, 1, 0, a);
    check_chunk_hit(grid, 2, 0, a);
    CELG_CHECK_EQ(hit_at(grid, 3, 0).kind, CELG_HIT_EMPTY_CELL);

    /* Side by side within cell 2: the later one owns the cell, not the pixels. */
    const celg_chunk_id b = add_pixels(grid, CELG_GROUP_NONE, (celg_rect_f32){27.5f, 5, 1, 10});
    check_chunk_hit(grid, 2, 0, b);
    CELG_CHECK(celg_chunk_id_eq(pixel_chunk(grid, 27.0f, 10.0f), a));
    CELG_CHECK(celg_chunk_id_eq(pixel_chunk(grid, 27.5f, 10.0f), b));
    CHECK_OK(celg_hit_test_cell_all(grid, 2, 0, NULL, 0, &total));
    CELG_CHECK_EQ(total, 2);
    CHECK_OK(celg_hit_test_pixel_all(grid, 27.0f, 10.0f, hits, 4, &total));
    CELG_CHECK(total == 1 && celg_chunk_id_eq(hits[0].chunk, a) && hits[0].cell.x == 2);

    /* Empty rectangles occupy a cell, but no pixel. */
    const celg_chunk_id empty = add_pixels(grid, CELG_GROUP_NONE, (celg_rect_f32){55, 5, 0, 10});
    check_chunk_hit(grid, 5, 0, empty);
    CELG_CHECK_EQ(pixel_hit(grid, 55.0f, 5.0f).kind, CELG_HIT_EMPTY_CELL);

    /* CELL_SNAP chunks and backgrounds still fill whole cells. */
    const celg_group_id window = add_group(grid, (celg_rect_i32){2, 0, 2, 1}, 0, true);
    const celg_chunk_id snapped = add_chunk(grid, window, 3, 0, 1, 1);
    const celg_chunk_id inner = add_pixels(grid, window, (celg_rect_f32){22, 2, 3, 3});
    CELG_CHECK(celg_chunk_id_eq(pixel_chunk(grid, 39.9f, 19.9f), snapped));
    CHECK_OK(celg_hit_test_pixel_all(grid, 24.0f, 5.0f, hits, 4, &total));
    CELG_CHECK(total == 2 && hits[0].kind == CELG_HIT_GROUP_BACKGROUND);
    CELG_CHECK(celg_chunk_id_eq(hits[1].chunk, a));
    CHECK_OK(celg_hit_test_pixel_all(grid, 24.0f, 4.0f, hits, 4, &total));
    CELG_CHECK(total == 2 && celg_chunk_id_eq(hits[0].chunk, inner));
    CELG_CHECK_EQ(hits[1].kind, CELG_HIT_GROUP_BACKGROUND);

    /* The array rules, and points outside the grid. */
    CELG_CHECK_EQ(celg_hit_test_pixel_all(grid, 24.0f, 5.0f, hits, 1, &total),
                  CELG_ERR_BUFFER_TOO_SMALL);
    CELG_CHECK(total == 2 && hits[0].kind == CELG_HIT_GROUP_BACKGROUND);
    CELG_CHECK_EQ(celg_hit_test_pixel_all(grid, 0, 0, NULL, 1, &total), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_hit_test_pixel_all(NULL, 0, 0, hits, 4, &total), CELG_ERR_INVALID_ARG);
    (void)add_pixels(grid, CELG_GROUP_NONE, (celg_rect_f32){-5, -5, 1000, 1000});
    const float outside[][2] = {{-0.5f, 0}, {200, 0}, {0, 200}, {NAN, 0}, {0, INFINITY}};
    for (size_t i = 0; i < sizeof outside / sizeof outside[0]; ++i) {
        total = 9;
        CHECK_OK(celg_hit_test_pixel_all(grid, outside[i][0], outside[i][1], hits, 4, &total));
        CELG_CHECK_EQ(total, 0);
        CELG_CHECK_EQ(pixel_hit(grid, outside[i][0], outside[i][1]).kind, CELG_HIT_NONE);
    }
    celg_grid_clear(grid);

    /* Overlapping spans are told apart by pixel. */
    const celg_span spans[] = {
        {.pixel_rect = {0, 0, 6, 9}, .elem_offset = 3, .elem_length = 4},
        {.pixel_rect = {4, 0, 5, 9}, .elem_offset = 7, .elem_length = 1}
    };
    const celg_chunk_desc desc = celg_chunk_desc_default();
    CHECK_OK(celg_chunk_create_pixel_spans(grid, &desc, spans, 2, NULL));
    const celg_hit_result first = pixel_hit(grid, 3.5f, 0.0f);
    CELG_CHECK(first.span_index == 0 && first.elem_offset == 3 && first.elem_length == 4);
    CELG_CHECK_EQ(pixel_hit(grid, 4.0f, 0.0f).span_index, 1);
    CHECK_OK(celg_hit_test_pixel_all(grid, 5.0f, 0.0f, hits, 4, &total));
    CELG_CHECK(total == 2 && hits[0].span_index == 1 && hits[1].span_index == 0);
    celg_grid_destroy(grid);
}

/* --- Phase 3: pixel-continuous cursor --------------------------------------------- */

static void test_pixel_cursor_setup(void)
{
    celg_grid *grid = make_pixel_grid(NULL, 10.0f, 20.0f);
    const celg_vec2_f32 origin = {-5.5f, 41.0f};
    const celg_rect_f32 bounds = {1.0f, 2.0f, 30.0f, 40.0f};
    const celg_rect_f32 unlimited = {0, 0, 0, 0};
    celg_cursor c;

    CHECK_OK(celg_cursor_init_pixels(grid, origin, bounds, 2, CELG_WRAP_CELL, &c));
    CELG_CHECK_EQ(c.layout_mode, CELG_LAYOUT_PIXEL_CONTINUOUS);
    CELG_CHECK(c.wrap_mode == CELG_WRAP_CELL && c.advance_mode == CELG_LINE_ADVANCE_MAX_HEIGHT);
    CELG_CHECK(c.origin_px.x == -5.5f && c.origin_px.y == 41.0f);
    CELG_CHECK(c.pos_px.x == -5.5f && c.pos_px.y == 41.0f && c.current_line_height_px == 0.0f);
    CELG_CHECK(c.origin.x == -1 && c.origin.y == 2 && c.pos.x == -1 && c.pos.y == 2);
    CELG_CHECK(c.line_height == 2 && c.current_line_height == 0);
    CHECK_RECT(c.bounds, 0, 0, 0, 0);
    CHECK_RECT(c.bounds_px, 1.0f, 2.0f, 30.0f, 40.0f);
    CELG_CHECK(c.cell_w == 10.0f && c.cell_h == 20.0f);

    /* Failures do not write the cursor. */
    const celg_cursor before = c;
    const celg_rect_f32 bad[] = {
        {0, 0, -1, 1}, {0, 0, 1, -1}, {0, 0, 0, 1}, {0, 0, 1, 0}, {NAN, 0, 0, 0}, {0, 0, 1, INFINITY}
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        CELG_CHECK_EQ(celg_cursor_init_pixels(grid, origin, bad[i], 1, CELG_WRAP_NONE, &c),
                      CELG_ERR_INVALID_ARG);
        CELG_CHECK_EQ(celg_cursor_set_bounds_px(&c, bad[i]), CELG_ERR_INVALID_ARG);
    }
    const celg_vec2_f32 not_finite = {0, NAN};
    const celg_vec2_f32 far_away = {FLT_MAX, 0};
    CELG_CHECK_EQ(celg_cursor_init_pixels(grid, not_finite, bounds, 1, CELG_WRAP_NONE, &c),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_init_pixels(grid, far_away, bounds, 1, CELG_WRAP_NONE, &c),
                  CELG_ERR_OUT_OF_BOUNDS);
    CELG_CHECK_EQ(celg_cursor_init_pixels(grid, origin, bounds, 0, CELG_WRAP_NONE, &c),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_init_pixels(grid, origin, bounds, 1, (celg_wrap_mode)2, &c),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_init_pixels(NULL, origin, bounds, 1, CELG_WRAP_NONE, &c),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_init_pixels(grid, origin, bounds, 1, CELG_WRAP_NONE, NULL),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_set_layout_mode(&c, (celg_layout_mode)2), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_set_layout_mode(NULL, CELG_LAYOUT_CELL_SNAP), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_set_bounds_px(NULL, bounds), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(memcmp(&before, &c, sizeof c), 0);
    CHECK_OK(celg_cursor_set_bounds_px(&c, unlimited));

    /* A group passes on its layout mode, and its bounds in both units. */
    celg_group_desc desc = celg_group_desc_default();
    celg_group_id group;
    desc.bounds = (celg_rect_i32){2, 3, 5, 6};
    desc.layout_mode = CELG_LAYOUT_PIXEL_CONTINUOUS;
    CHECK_OK(celg_group_create(grid, &desc, &group));
    CHECK_OK(celg_cursor_init_in_group(grid, group, 1, &c));
    CELG_CHECK_EQ(c.layout_mode, CELG_LAYOUT_PIXEL_CONTINUOUS);
    CELG_CHECK(c.pos.x == 2 && c.pos.y == 3 && c.pos_px.x == 20.0f && c.pos_px.y == 60.0f);
    CELG_CHECK(c.origin_px.x == 20.0f && c.origin_px.y == 60.0f);
    CELG_CHECK(c.cell_w == 10.0f && c.cell_h == 20.0f && c.bounds_px.w == 0.0f);
    CHECK_OK(celg_cursor_init_in_group(grid, CELG_GROUP_NONE, 1, &c));
    CELG_CHECK_EQ(c.layout_mode, CELG_LAYOUT_CELL_SNAP);
    celg_grid_destroy(grid);
}

static void test_pixel_newline(void)
{
    celg_grid *grid = make_pixel_grid(NULL, 10.0f, 20.0f);
    const celg_rect_f32 unlimited = {0, 0, 0, 0};
    const struct {
        celg_line_advance_mode mode;
        float height; /* Of the row; it starts at y = 5. */
        float y;
    } cases[] = {
        {CELG_LINE_ADVANCE_MAX_HEIGHT, 7.5f, 25.0f},
        {CELG_LINE_ADVANCE_MAX_HEIGHT, 30.5f, 35.5f},
        {CELG_LINE_ADVANCE_FIXED, 30.5f, 25.0f},
        {CELG_LINE_ADVANCE_CELL_ROW_SNAP, 7.5f, 40.0f},
        {CELG_LINE_ADVANCE_CELL_ROW_SNAP, 35.0f, 40.0f}, /* Already on a boundary. */
        {CELG_LINE_ADVANCE_CELL_ROW_SNAP, 35.5f, 60.0f}
    };
    celg_cursor c;

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        CHECK_OK(celg_cursor_init_pixels(
            grid, (celg_vec2_f32){12.0f, 5.0f}, unlimited, 1, CELG_WRAP_NONE, &c));
        CHECK_OK(celg_cursor_set_line_advance_mode(&c, cases[i].mode));
        c.pos_px.x = 99.0f;
        c.current_line_height_px = cases[i].height;
        CHECK_OK(celg_cursor_newline(&c));
        CELG_CHECK(c.pos_px.x == 12.0f && c.pos_px.y == cases[i].y);
        CELG_CHECK_EQ(c.current_line_height_px, 0.0f);
        CELG_CHECK(c.pos.x == 1 && c.pos.y == (int32_t)(cases[i].y / 20.0f));
    }

    celg_cursor before = c;
    c.pos_px.y = before.pos_px.y = FLT_MAX;
    CELG_CHECK_EQ(celg_cursor_newline(&c), CELG_ERR_OUT_OF_BOUNDS);
    c.pos_px.y = before.pos_px.y = 20.0f * 2147483648.0f;
    CELG_CHECK_EQ(celg_cursor_newline(&c), CELG_ERR_OUT_OF_BOUNDS);
    c.cell_h = before.cell_h = 0.0f;
    CELG_CHECK_EQ(celg_cursor_newline(&c), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(memcmp(&before, &c, sizeof c), 0);

    /* In CELL_SNAP, CELL_ROW_SNAP is the same as MAX_HEIGHT. */
    CHECK_OK(celg_cursor_init(&c, 1, 2, 1));
    CHECK_OK(celg_cursor_set_line_advance_mode(&c, CELG_LINE_ADVANCE_CELL_ROW_SNAP));
    c.current_line_height = 3;
    CHECK_OK(celg_cursor_newline(&c));
    CELG_CHECK(c.pos.x == 1 && c.pos.y == 5 && c.current_line_height == 0);
    celg_grid_destroy(grid);
}

/* Most of these heights have row boundaries that no float can represent. */
static void test_pixel_row_snap(void)
{
    const float heights[] = {16.0f, 18.75f, 13.3f, 1.1f, 17.6f, 19.2f};
    const celg_rect_f32 unlimited = {0, 0, 0, 0};
    const celg_chunk_desc desc = text_desc("a");

    for (size_t i = 0; i < sizeof heights / sizeof heights[0]; ++i) {
        const float cell_h = heights[i];
        celg_grid *grid = make_pixel_grid(NULL, 10.0f, cell_h);
        celg_cursor c;

        /* No row is skipped or repeated, also from and through negative rows. */
        for (int32_t first = -500; first <= 0; first += 500) {
            const celg_vec2_f32 origin = {0.0f, (float)first * cell_h};
            CHECK_OK(celg_cursor_init_pixels(grid, origin, unlimited, 1, CELG_WRAP_NONE, &c));
            CHECK_OK(celg_cursor_set_line_advance_mode(&c, CELG_LINE_ADVANCE_CELL_ROW_SNAP));
            for (int32_t row = first + 1; row <= first + 1000; ++row) {
                const double boundary = (double)row * (double)cell_h;
                CHECK_OK(celg_cursor_newline(&c));
                CELG_CHECK_EQ(c.pos.y, row);
                CELG_CHECK_EQ(floor((double)c.pos_px.y / (double)cell_h), (double)row);
                CELG_CHECK((double)c.pos_px.y >= boundary);
                CELG_CHECK((double)nextafterf(c.pos_px.y, -INFINITY) < boundary);
            }
        }

        /* Items of mixed heights, in cells, and the rows they take. */
        const struct {
            float height;
            int32_t rows;
        } items[] = {{0.5f, 1}, {1.5f, 2}, {1.0f, 1}, {2.25f, 3}};
        CHECK_OK(celg_cursor_init_pixels(
            grid, (celg_vec2_f32){0, 0}, unlimited, 1, CELG_WRAP_NONE, &c));
        CHECK_OK(celg_cursor_set_line_advance_mode(&c, CELG_LINE_ADVANCE_CELL_ROW_SNAP));
        int32_t row = 0;
        for (size_t j = 0; j < 400; ++j) {
            const float height = items[j % 4].height;
            fixed_measure m = {.result = {5.0f, height * cell_h, 0.0f, 1}};
            celg_chunk_info info;
            celg_chunk_id id;
            CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &m, &id));
            CHECK_OK(celg_chunk_get_info(grid, id, &info));
            CELG_CHECK_EQ(info.cell_rect.y, row);
            if (height != 1.0f) { /* A full cell may overhang by the rounding of y. */
                CELG_CHECK_EQ(info.cell_rect.h, items[j % 4].rows);
            }
            CHECK_OK(celg_cursor_newline(&c));
            row += items[j % 4].rows;
            CELG_CHECK_EQ(c.pos.y, row);
        }

        /* A start between two boundaries still snaps down. */
        c.pos_px.y = 2.5f * cell_h;
        CHECK_OK(celg_cursor_newline(&c));
        CELG_CHECK_EQ(c.pos.y, 4);

        /* The largest rows fail without a change. */
        c.pos_px.y = 2147483648.0f * cell_h;
        const celg_cursor before = c;
        CELG_CHECK_EQ(celg_cursor_newline(&c), CELG_ERR_OUT_OF_BOUNDS);
        CELG_CHECK_EQ(memcmp(&before, &c, sizeof c), 0);
        celg_grid_destroy(grid);
    }
}

/* Proportional text: 'i' is 3 px wide, 'W' 12.5 px and others 7 px. Glyphs are
   12 px tall ('W': 24), and each is followed by 0.5 px of spacing that the
   width of the run does not include at its end. */
static celg_status measure_proportional(
    const void *user_data, size_t user_data_size, size_t elem_offset, size_t elem_count,
    float available_width_px, celg_measure_result *out_result, void *ctx)
{
    const char *text = user_data;
    int *calls = ctx;
    (void)user_data_size;
    ++*calls;
    for (size_t i = 0; i < elem_count; ++i) {
        const char glyph = text[elem_offset + i];
        const float w = glyph == 'i' ? 3.0f : glyph == 'W' ? 12.5f : 7.0f;
        const float h = glyph == 'W' ? 24.0f : 12.0f;
        if (out_result->advance_x_px + w > available_width_px) {
            break;
        }
        out_result->width_px = out_result->advance_x_px + w;
        out_result->advance_x_px += w + 0.5f;
        out_result->height_px = h > out_result->height_px ? h : out_result->height_px;
        ++out_result->elem_count;
    }
    return CELG_OK;
}

static void check_pixel_spans(
    const celg_grid *grid, celg_chunk_id id, const celg_span *expected, size_t count)
{
    celg_span spans[8];
    size_t total;
    CHECK_OK(celg_chunk_get_spans(grid, id, spans, 8, &total));
    CELG_CHECK_EQ(total, count);
    for (size_t i = 0; i < count; ++i) {
        const celg_rect_i32 q = expected[i].cell_rect;
        const celg_rect_f32 p = expected[i].pixel_rect;
        CHECK_RECT(spans[i].cell_rect, q.x, q.y, q.w, q.h);
        CHECK_RECT(spans[i].pixel_rect, p.x, p.y, p.w, p.h);
        CELG_CHECK_EQ(spans[i].elem_offset, expected[i].elem_offset);
        CELG_CHECK_EQ(spans[i].elem_length, expected[i].elem_length);
    }
}

static void test_pixel_measured(void)
{
    celg_grid *grid = make_pixel_grid(NULL, 10.0f, 20.0f);
    const celg_vec2_f32 origin = {5.0f, 4.0f};
    const celg_rect_f32 bounds = {5.0f, 4.0f, 30.0f, 90.0f};
    const celg_rect_f32 unlimited = {0, 0, 0, 0};
    celg_chunk_info info;
    celg_chunk_id id;
    celg_cursor c;
    int calls = 0;

    /* Without wrapping, consecutive chunks touch at the advance. */
    CHECK_OK(celg_cursor_init_pixels(grid, origin, bounds, 1, CELG_WRAP_NONE, &c));
    celg_chunk_desc desc = text_desc("iab");
    desc.z_order = 4;
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_proportional, &calls, &id));
    const celg_span word = {{0, 0, 3, 1}, {5, 4, 18, 12}, 0, 3};
    check_pixel_spans(grid, id, &word, 1);
    CELG_CHECK(c.pos_px.x == 23.5f && c.pos_px.y == 4.0f && c.current_line_height_px == 12.0f);
    CELG_CHECK(c.pos.x == 2 && c.pos.y == 0 && calls == 1);
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CELG_CHECK(info.layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS && info.z_order == 4);

    /* Mid-row start, a tall row in the middle, and all three row advances:
       34 | 64 wide rows from x = 5, edge at 35. */
    const struct {
        celg_line_advance_mode mode;
        float y1, y2;
        int32_t row1, rows1, row2, rows2;
    } modes[] = {
        {CELG_LINE_ADVANCE_MAX_HEIGHT, 24.0f, 48.0f, 1, 2, 2, 1},
        {CELG_LINE_ADVANCE_FIXED, 24.0f, 44.0f, 1, 2, 2, 1},
        {CELG_LINE_ADVANCE_CELL_ROW_SNAP, 40.0f, 80.0f, 2, 2, 4, 1}
    };
    desc = text_desc("aaWWii");
    for (size_t i = 0; i < sizeof modes / sizeof modes[0]; ++i) {
        CHECK_OK(celg_cursor_init_pixels(grid, origin, bounds, 1, CELG_WRAP_CELL, &c));
        CHECK_OK(celg_cursor_set_line_advance_mode(&c, modes[i].mode));
        c.pos_px.x = 20.0f;
        CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_proportional, &calls, &id));
        const celg_span rows[] = {
            {{2, 0, 2, 1}, {20, 4, 14.5f, 12}, 0, 2},
            {{0, modes[i].row1, 4, modes[i].rows1}, {5, modes[i].y1, 29, 24}, 2, 3},
            {{0, modes[i].row2, 1, modes[i].rows2}, {5, modes[i].y2, 3, 12}, 5, 1}
        };
        check_pixel_spans(grid, id, rows, 3);
        CELG_CHECK(c.pos_px.x == 8.5f && c.pos_px.y == modes[i].y2);
        CELG_CHECK_EQ(c.current_line_height_px, 12.0f);
    }

    /* Nothing fits mid-row: one newline, then measured again. An advance of 0
       means the width, and one past the edge alone does not wrap. */
    CHECK_OK(celg_cursor_init_pixels(grid, origin, bounds, 1, CELG_WRAP_CELL, &c));
    c.pos_px.x = 30.0f;
    calls = 0;
    desc = text_desc("W");
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_proportional, &calls, &id));
    CELG_CHECK(calls == 2 && c.pos_px.x == 18.0f && c.pos_px.y == 24.0f);
    fixed_measure m = {.result = {17.0f, 1.0f, 0.0f, 1}};
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &m, &id));
    CELG_CHECK(m.calls == 1 && m.available[0] == 17.0f && c.pos_px.x == 35.0f);
    c.pos_px.x = 20.0f;
    m = (fixed_measure){.result = {15.0f, 1.0f, 16.0f, 1}};
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &m, &id));
    CELG_CHECK(m.calls == 1 && c.pos_px.x == 36.0f && c.pos_px.y == 24.0f);
    /* A callback that ignores the limit: retried on a new row, then kept. */
    c.pos_px.x = 20.0f;
    m = (fixed_measure){.result = {31.0f, 1.0f, 0.0f, 1}};
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &m, &id));
    CELG_CHECK(m.calls == 2 && m.available[0] == 15.0f && m.available[1] == 30.0f);
    CELG_CHECK(c.pos_px.x == 36.0f && c.pos_px.y == 48.0f);

    /* Unlimited pixel bounds fall back to `bounds`, the group and the grid. */
    const celg_group_id group = add_group(grid, (celg_rect_i32){0, 0, 7, 5}, 0, false);
    desc.group = group;
    CHECK_OK(celg_cursor_init_pixels(grid, origin, unlimited, 1, CELG_WRAP_CELL, &c));
    m = (fixed_measure){.result = {0.0f, 0.0f, 0.0f, 1}}; /* Empty runs are fine. */
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &m, &id));
    desc.group = CELG_GROUP_NONE;
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &m, &id));
    CHECK_OK(celg_cursor_set_bounds(&c, (celg_rect_i32){1, 0, 2, 1}));
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &m, &id));
    CELG_CHECK(m.available[0] == 65.0f && m.available[1] == 195.0f && m.available[2] == 25.0f);
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CHECK_RECT(info.cell_rect, 0, 0, 1, 1);

    /* An offer that was rounded up may be taken in full. */
    CHECK_OK(celg_grid_resize(grid, 20, 10, 1.1f, 1.1f));
    CHECK_OK(celg_cursor_init_pixels(
        grid, (celg_vec2_f32){0, 0}, (celg_rect_f32){0, 0, 16777216.0f, 9}, 1, CELG_WRAP_CELL, &c));
    c.pos_px.x = 0.3f;
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_all_available, NULL, &id));
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CELG_CHECK(info.pixel_rect.x == 0.3f && info.pixel_rect.y == 0.0f);

    /* The cell size comes from the grid, even for a plain cursor. */
    CHECK_OK(celg_cursor_init(&c, 0, 0, 1));
    CHECK_OK(celg_cursor_set_layout_mode(&c, CELG_LAYOUT_PIXEL_CONTINUOUS));
    CELG_CHECK_EQ(celg_cursor_newline(&c), CELG_ERR_INVALID_ARG);
    m = (fixed_measure){.result = {2.0f, 1.0f, 0.0f, 1}};
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &m, &id));
    CELG_CHECK(c.cell_w == 1.1f && c.cell_h == 1.1f && c.pos.x == 1);
    CHECK_OK(celg_cursor_newline(&c));
    celg_grid_destroy(grid);
}

static void test_pixel_measured_failures(void)
{
    celg_grid *grid = make_pixel_grid(NULL, 10.0f, 20.0f);
    const celg_rect_f32 bounds = {0, 0, 50, 50};
    celg_chunk_desc desc = text_desc("abc");
    celg_cursor c;
    celg_chunk_id id;

    const struct {
        celg_measure_result result;
        celg_status status;
    } cases[] = {
        {{1, 1, NAN, 1}, CELG_ERR_INVALID_ARG},
        {{1, 1, INFINITY, 1}, CELG_ERR_INVALID_ARG},
        {{1, 1, -1, 1}, CELG_ERR_INVALID_ARG},
        {{NAN, 1, 1, 1}, CELG_ERR_INVALID_ARG},
        {{1, -1, 1, 1}, CELG_ERR_INVALID_ARG},
        {{1, 1, 1, 4}, CELG_ERR_INVALID_ARG},
        {{1, 1, 1, 0}, CELG_ERR_OUT_OF_BOUNDS}, /* Nothing fits into a whole row. */
        {{1, 1, FLT_MAX, 3}, CELG_ERR_OUT_OF_BOUNDS},
        {{1, FLT_MAX, 1, 3}, CELG_ERR_OUT_OF_BOUNDS}
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        for (int wrap = 0; wrap < 2; ++wrap) {
            CHECK_OK(celg_cursor_init_pixels(
                grid, (celg_vec2_f32){0, 0}, bounds, 1, (celg_wrap_mode)wrap, &c));
            c.pos_px.x = 10.0f;
            c.current_line_height_px = 3.0f;
            const celg_cursor before = c;
            fixed_measure m = {.result = cases[i].result};
            id = (celg_chunk_id){1u, 1u};
            CELG_CHECK_EQ(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &m, &id),
                          cases[i].status);
            CELG_CHECK_EQ(m.calls, cases[i].result.elem_count == 0 ? 2 : 1);
            CELG_CHECK(celg_chunk_id_is_none(id) && celg_grid_chunk_count(grid) == 0);
            CELG_CHECK_EQ(memcmp(&before, &c, sizeof c), 0);
        }
    }

    /* No row has any room; damaged settings; CELL_SNAP ignores the advance. */
    int calls = 0;
    CHECK_OK(celg_cursor_init_pixels(
        grid, (celg_vec2_f32){50, 0}, bounds, 1, CELG_WRAP_CELL, &c));
    CELG_CHECK_EQ(celg_cursor_put_measured(grid, &c, &desc, measure_proportional, &calls, &id),
                  CELG_ERR_OUT_OF_BOUNDS);
    celg_cursor broken = c;
    broken.bounds_px.w = NAN;
    CELG_CHECK_EQ(celg_cursor_put_measured(
                      grid, &broken, &desc, measure_proportional, &calls, &id),
                  CELG_ERR_INVALID_ARG);
    broken = c;
    broken.pos_px.y = INFINITY;
    CELG_CHECK_EQ(celg_cursor_put_measured(
                      grid, &broken, &desc, measure_proportional, &calls, &id),
                  CELG_ERR_INVALID_ARG);
    broken = c;
    broken.layout_mode = (celg_layout_mode)2;
    CELG_CHECK_EQ(celg_cursor_put_measured(
                      grid, &broken, &desc, measure_proportional, &calls, &id),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK(calls == 0 && celg_grid_chunk_count(grid) == 0);
    fixed_measure m = {.result = {1, 1, NAN, 3}};
    CHECK_OK(celg_cursor_init(&c, 0, 0, 1));
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_fixed, &m, &id));
    celg_grid_destroy(grid);
}

static void test_pixel_measured_allocations(void)
{
    const celg_rect_f32 bounds = {0, 0, 10, 50};
    const celg_vec2_f32 origin = {0, 0};
    celg_cursor c;
    celg_chunk_id id;
    int calls = 0;

    /* A single span needs no memory besides the slots. */
    tracker t = {0};
    celg_grid *grid = make_pixel_grid(&t, 10.0f, 20.0f);
    celg_chunk_desc desc = text_desc("a");
    desc.user_data_size = 0;
    (void)add_pixels(grid, CELG_GROUP_NONE, (celg_rect_f32){0, 0, 1, 1});
    const size_t calls_before = t.calls;
    for (int wrap = 0; wrap < 2; ++wrap) {
        CHECK_OK(celg_cursor_init_pixels(grid, origin, bounds, 1, (celg_wrap_mode)wrap, &c));
        CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_proportional, &calls, &id));
    }
    CELG_CHECK_EQ(t.calls, calls_before);
    celg_grid_destroy(grid);
    CELG_CHECK_EQ(t.live, 0);

    /* Three rows: temporary spans, user data, spans, slots. */
    desc = text_desc("abc");
    for (size_t fail = 1; fail <= 5; ++fail) {
        t = (tracker){0};
        grid = make_pixel_grid(&t, 10.0f, 20.0f);
        CHECK_OK(celg_cursor_init_pixels(grid, origin, bounds, 1, CELG_WRAP_CELL, &c));
        const celg_cursor before = c;
        const size_t bytes = t.bytes;
        t.fail_at = t.calls + fail;
        const celg_status status =
            celg_cursor_put_measured(grid, &c, &desc, measure_proportional, &calls, &id);
        if (fail == 5) {
            CHECK_OK(status);
            CELG_CHECK_EQ(t.live, 4); /* Grid, slots, user data, spans. */
        } else {
            CELG_CHECK_EQ(status, CELG_ERR_OUT_OF_MEMORY);
            CELG_CHECK(t.live == 1 && t.bytes == bytes && grid->chunk_capacity == 0u);
            CELG_CHECK(celg_chunk_id_is_none(id) && memcmp(&before, &c, sizeof c) == 0);
        }
        celg_grid_destroy(grid);
        CELG_CHECK_EQ(t.live, 0);
    }
}

/* P3-02: the pixel box of a multi-span chunk covers every span. */
static void test_pixel_bounding_box(void)
{
    const celg_chunk_desc desc = celg_chunk_desc_default();
    const float inside = 4.099999904632568359375f; /* Just inside 4 + 0.1f. */
    celg_chunk_info info;
    celg_chunk_id id;

    for (int axis = 0; axis < 2; ++axis) {
        celg_grid *grid = make_pixel_grid(NULL, 10.0f, 20.0f);
        const celg_span spans[] = {
            {.pixel_rect = {0, 0, 1, 1}},
            {.pixel_rect = axis == 0 ? (celg_rect_f32){4, 0, 0.1f, 1}
                                     : (celg_rect_f32){0, 4, 1, 0.1f}}
        };
        CHECK_OK(celg_chunk_create_pixel_spans(grid, &desc, spans, 2, &id));
        CHECK_OK(celg_chunk_get_info(grid, id, &info));
        const float start = axis == 0 ? info.pixel_rect.x : info.pixel_rect.y;
        const float extent = axis == 0 ? info.pixel_rect.w : info.pixel_rect.h;
        CELG_CHECK(isfinite(extent));
        CELG_CHECK((double)start + (double)extent >= 4.0 + (double)0.1f);
        CELG_CHECK((double)start + (double)nextafterf(extent, 0.0f) < 4.0 + (double)0.1f);
        CELG_CHECK((double)inside >= (double)start &&
                   (double)inside < (double)start + (double)extent);
        const celg_hit_result hit =
            pixel_hit(grid, axis == 0 ? inside : 0.0f, axis == 0 ? 0.0f : inside);
        CELG_CHECK(hit.kind == CELG_HIT_CHUNK && hit.span_index == 1u);
        celg_grid_destroy(grid);
    }

    /* A single span is kept verbatim. */
    celg_grid *grid = make_pixel_grid(NULL, 10.0f, 20.0f);
    const celg_span single = {.pixel_rect = {4.0f, 0.3f, 0.1f, 1.1f}};
    CHECK_OK(celg_chunk_create_pixel_spans(grid, &desc, &single, 1, &id));
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CHECK_RECT(info.pixel_rect, 4.0f, 0.3f, 0.1f, 1.1f);
    celg_grid_destroy(grid);

    /* An extent beyond FLT_MAX becomes infinite. */
    grid = make_pixel_grid(NULL, FLT_MAX, 20.0f);
    const celg_span apart[] = {
        {.pixel_rect = {-FLT_MAX / 2.0f, 0, 1, 1}},
        {.pixel_rect = {FLT_MAX / 2.0f, 0, FLT_MAX / 2.0f, 1}}
    };
    CHECK_OK(celg_chunk_create_pixel_spans(grid, &desc, apart, 2, &id));
    CHECK_OK(celg_chunk_get_info(grid, id, &info));
    CELG_CHECK(info.pixel_rect.x == -FLT_MAX / 2.0f && info.pixel_rect.w == INFINITY);
    CELG_CHECK(info.pixel_rect.y == 0.0f && info.pixel_rect.h == 1.0f);
    celg_grid_destroy(grid);
}

static celg_status measure_one(
    const void *user_data, size_t user_data_size, size_t elem_offset, size_t elem_count,
    float available_width_px, celg_measure_result *out_result, void *ctx)
{
    (void)user_data;
    (void)user_data_size;
    (void)elem_offset;
    (void)elem_count;
    (void)available_width_px;
    (void)ctx;
    *out_result = (celg_measure_result){1.0f, 1.0f, 0.0f, 1};
    return CELG_OK;
}

/* P3-01: the temporary span list grows past its first allocation (16, 32, 64). */
static void test_pixel_measured_growth(void)
{
    enum { SPANS = 40 };
    tracker t = {0};
    celg_grid *grid = make_pixel_grid(&t, 10.0f, 20.0f);
    celg_chunk_desc desc = celg_chunk_desc_default();
    desc.elem_length = SPANS;
    celg_span spans[SPANS];
    celg_cursor c;
    celg_chunk_id id;
    size_t total;

    CHECK_OK(celg_cursor_init_pixels(
        grid, (celg_vec2_f32){0, 0}, (celg_rect_f32){0, 0, 0, 0}, 1, CELG_WRAP_NONE, &c));
    CHECK_OK(celg_cursor_put_measured(grid, &c, &desc, measure_one, NULL, &id));
    CHECK_OK(celg_chunk_get_spans(grid, id, spans, SPANS, &total));
    CELG_CHECK_EQ(total, SPANS);
    for (size_t i = 0; i < SPANS; ++i) {
        CHECK_RECT(spans[i].pixel_rect, (float)i, 0.0f, 1.0f, 1.0f);
        CELG_CHECK(spans[i].elem_offset == i && spans[i].elem_length == 1u);
    }
    celg_grid_destroy(grid);
    CELG_CHECK_EQ(t.live, 0);
}

/* --- Phase 3: priorities ------------------------------------------------------------ */

static void test_group_modes(void)
{
    celg_grid *grid = make_grid(20, 10);
    celg_group_desc desc = celg_group_desc_default();
    celg_group_info info;
    celg_group_id id;

    CELG_CHECK_EQ(desc.overlap_policy, CELG_GROUP_OVERLAP_INHERIT);
    desc.overlap_policy = (celg_group_overlap_policy)3;
    CELG_CHECK_EQ(celg_group_create(grid, &desc, &id), CELG_ERR_INVALID_ARG);
    desc.overlap_policy = CELG_GROUP_OVERLAP_EARLIER_WINS;
    CHECK_OK(celg_group_create(grid, &desc, &id));
    CHECK_OK(celg_group_get_info(grid, id, &info));
    CELG_CHECK_EQ(info.overlap_policy, CELG_GROUP_OVERLAP_EARLIER_WINS);
    CHECK_OK(celg_group_set_overlap_policy(grid, id, CELG_GROUP_OVERLAP_LATER_WINS));
    CHECK_OK(celg_group_set_layout_mode(grid, id, CELG_LAYOUT_PIXEL_CONTINUOUS));
    CELG_CHECK_EQ(celg_group_set_overlap_policy(grid, id, (celg_group_overlap_policy)3),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_group_set_layout_mode(grid, id, (celg_layout_mode)2), CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_group_get_info(grid, id, &info));
    CELG_CHECK_EQ(info.overlap_policy, CELG_GROUP_OVERLAP_LATER_WINS);
    CELG_CHECK_EQ(info.layout_mode, CELG_LAYOUT_PIXEL_CONTINUOUS);
    CELG_CHECK_EQ(celg_group_set_overlap_policy(NULL, id, CELG_GROUP_OVERLAP_INHERIT),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_group_set_layout_mode(NULL, id, CELG_LAYOUT_CELL_SNAP),
                  CELG_ERR_INVALID_ARG);
    CHECK_OK(celg_group_destroy(grid, id));
    CELG_CHECK_EQ(celg_group_set_overlap_policy(grid, id, CELG_GROUP_OVERLAP_INHERIT),
                  CELG_ERR_INVALID_HANDLE);
    CELG_CHECK_EQ(celg_group_set_layout_mode(grid, id, CELG_LAYOUT_CELL_SNAP),
                  CELG_ERR_INVALID_HANDLE);
    celg_grid_destroy(grid);
}

static void test_inner_priority(void)
{
    celg_grid *grid = make_grid(20, 10);
    const celg_group_id back = add_group(grid, (celg_rect_i32){0, 0, 4, 1}, 0, true);
    const celg_group_id front = add_group(grid, (celg_rect_i32){2, 0, 4, 1}, 0, true);
    const celg_chunk_id first = add_chunk(grid, back, 0, 0, 1, 1);
    const celg_chunk_id second = add_chunk(grid, back, 0, 0, 1, 1);
    const celg_rect_i32 rects[] = {{1, 0, 1, 1}, {1, 0, 1, 1}};
    const celg_chunk_id twice = add_spans(grid, back, rects, 2);
    const celg_chunk_id covered = add_chunk(grid, back, 2, 0, 1, 1);

    /* Both grid policies against all group policies. The group policy orders
       chunks and spans of the group, but never the groups themselves. */
    for (int grid_policy = 0; grid_policy < 2; ++grid_policy) {
        CHECK_OK(celg_grid_set_overlap_policy(grid, (celg_overlap_policy)grid_policy));
        for (int group_policy = 0; group_policy < 3; ++group_policy) {
            CHECK_OK(celg_group_set_overlap_policy(
                grid, back, (celg_group_overlap_policy)group_policy));
            const bool earlier = group_policy == 0 ? grid_policy == 1 : group_policy == 2;
            celg_hit_result hits[4];
            size_t total;
            check_chunk_hit(grid, 0, 0, earlier ? first : second);
            check_span_hit(grid, 1, 0, twice, earlier ? 0 : 1);
            CHECK_OK(celg_hit_test_cell_all(grid, 0, 0, hits, 4, &total));
            CELG_CHECK_EQ(total, 3);
            CELG_CHECK(celg_chunk_id_eq(hits[1].chunk, earlier ? second : first));
            CELG_CHECK_EQ(hits[2].kind, CELG_HIT_GROUP_BACKGROUND);
            CHECK_OK(celg_hit_test_cell_all(grid, 1, 0, hits, 4, &total));
            CELG_CHECK(total == 3 && hits[0].span_index == (earlier ? 0u : 1u));
            if (grid_policy == 1) {
                check_chunk_hit(grid, 2, 0, covered);
            } else {
                check_background_hit(grid, 2, 0, front);
            }
        }
    }

    /* z_order beats the sequence under any policy, but not the layer, and does
       nothing between containers. */
    CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_LATER_WINS));
    CHECK_OK(celg_group_set_overlap_policy(grid, back, CELG_GROUP_OVERLAP_INHERIT));
    CHECK_OK(celg_chunk_set_z_order(grid, first, 1));
    check_chunk_hit(grid, 0, 0, first);
    CHECK_OK(celg_chunk_set_z_order(grid, second, INT32_MAX));
    check_chunk_hit(grid, 0, 0, second);
    CHECK_OK(celg_chunk_set_z_order(grid, second, INT32_MIN));
    check_chunk_hit(grid, 0, 0, first);
    CHECK_OK(celg_chunk_set_z_order(grid, covered, INT32_MAX));
    check_background_hit(grid, 2, 0, front);
    CHECK_OK(celg_chunk_set_z_order(grid, first, INT32_MIN)); /* Still above the background. */
    check_chunk_hit(grid, 0, 0, second);
    const celg_chunk_id loose = add_chunk(grid, CELG_GROUP_NONE, 9, 9, 1, 1);
    const celg_chunk_id later = add_chunk(grid, CELG_GROUP_NONE, 9, 9, 1, 1);
    CHECK_OK(celg_chunk_set_z_order(grid, loose, 5));
    check_chunk_hit(grid, 9, 9, later);

    /* Occlusion follows suit: only the winner can be reached. */
    celg_nav_result r;
    CHECK_OK(celg_chunk_set_z_order(grid, first, 7));
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){0, 5}, CELG_DIR_N, NULL, &r));
    check_moved(&r, first, false);
    CHECK_OK(celg_chunk_set_z_order(grid, second, 8));
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){0, 5}, CELG_DIR_N, NULL, &r));
    check_moved(&r, second, false);
    celg_grid_destroy(grid);
}

static void test_modal_group(void)
{
    celg_grid *grid = make_grid(20, 10);
    const celg_group_id back = add_group(grid, (celg_rect_i32){0, 0, 20, 10}, 2, true);
    const celg_group_id dialog = add_group(grid, (celg_rect_i32){5, 2, 5, 3}, 2, true);
    const celg_group_id sibling = add_group(grid, (celg_rect_i32){8, 2, 5, 3}, 2, true);
    const celg_group_id toast = add_group(grid, (celg_rect_i32){0, 9, 3, 1}, 3, false);
    const celg_chunk_id under = add_chunk(grid, back, 1, 2, 1, 1);
    const celg_chunk_id button = add_chunk(grid, dialog, 8, 2, 1, 1);
    const celg_chunk_id label = add_pixels(grid, dialog, (celg_rect_f32){82, 50, 5, 5});
    const celg_chunk_id loose = add_chunk(grid, CELG_GROUP_NONE, 12, 7, 1, 1);
    const celg_chunk_id note = add_chunk(grid, toast, 1, 9, 1, 1);
    celg_hit_result hits[4];
    celg_nav_result r;
    celg_group_id modal = back;
    size_t total;

    CHECK_OK(celg_grid_get_modal_group(grid, &modal));
    CELG_CHECK(celg_group_id_eq(modal, CELG_GROUP_NONE));
    CELG_CHECK_EQ(celg_grid_get_modal_group(grid, NULL), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_get_modal_group(NULL, &modal), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_set_modal_group(NULL, dialog), CELG_ERR_INVALID_ARG);
    check_background_hit(grid, 8, 2, sibling); /* Covers the button. */

    CHECK_OK(celg_grid_set_modal_group(grid, dialog));
    CELG_CHECK_EQ(celg_grid_set_modal_group(grid, (celg_group_id){9u, 9u}),
                  CELG_ERR_INVALID_HANDLE);
    CHECK_OK(celg_grid_get_modal_group(grid, &modal));
    CELG_CHECK(celg_group_id_eq(modal, dialog));

    /* Only the dialog and the higher layer are left, in every query. */
    check_chunk_hit(grid, 8, 2, button);
    check_background_hit(grid, 5, 2, dialog);
    check_chunk_hit(grid, 1, 9, note);
    CELG_CHECK_EQ(hit_at(grid, 1, 2).kind, CELG_HIT_EMPTY_CELL);
    CELG_CHECK_EQ(hit_at(grid, 12, 7).kind, CELG_HIT_EMPTY_CELL);
    CELG_CHECK_EQ(hit_at(grid, 12, 2).kind, CELG_HIT_EMPTY_CELL);
    CHECK_OK(celg_hit_test_cell_all(grid, 8, 2, hits, 4, &total));
    CELG_CHECK(total == 2 && celg_group_id_eq(hits[1].group, dialog));
    CELG_CHECK_EQ(pixel_hit(grid, 16.0f, 32.0f).kind, CELG_HIT_EMPTY_CELL);
    CELG_CHECK(celg_chunk_id_eq(pixel_chunk(grid, 84.0f, 52.0f), label));
    CHECK_OK(celg_hit_test_pixel_all(grid, 16.0f, 32.0f, hits, 4, &total));
    CELG_CHECK_EQ(total, 0);

    CHECK_OK(celg_nav_step_cell(grid, (celg_cell_pos){2, 2}, CELG_DIR_W, NULL, &r));
    CELG_CHECK(r.found && r.hit == CELG_HIT_EMPTY_CELL);
    CHECK_OK(celg_nav_move_chunk(grid, note, CELG_DIR_E, NULL, &r));
    CELG_CHECK(celg_group_id_eq(r.group, dialog)); /* Not the loose chunk. */
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){19, 2}, CELG_DIR_W, NULL, &r));
    check_moved(&r, button, false); /* Not occluded by the sibling any more. */
    CHECK_OK(celg_nav_move_chunk(grid, button, CELG_DIR_W, NULL, &r));
    CELG_CHECK(!celg_chunk_id_eq(r.chunk, under));
    celg_nav_options options = celg_nav_options_default();
    options.respect_occlusion = false;
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){19, 7}, CELG_DIR_W, &options, &r));
    CELG_CHECK(r.found && !celg_chunk_id_eq(r.chunk, loose));
    options.scope = CELG_NAV_SCOPE_GROUP;
    options.group = back;
    CHECK_OK(celg_nav_move_from_cell(grid, (celg_cell_pos){19, 2}, CELG_DIR_W, &options, &r));
    check_not_found(&r);

    /* Ungrouped chunks are on layer 0. */
    CHECK_OK(celg_group_set_layer(grid, dialog, -1));
    CHECK_OK(celg_group_set_visible(grid, back, false));
    check_chunk_hit(grid, 12, 7, loose);
    CHECK_OK(celg_group_set_layer(grid, dialog, 0));
    CELG_CHECK_EQ(hit_at(grid, 12, 7).kind, CELG_HIT_EMPTY_CELL);

    /* A hidden modal group blocks nothing, but stays modal. */
    CHECK_OK(celg_group_set_visible(grid, dialog, false));
    check_chunk_hit(grid, 12, 7, loose);
    check_background_hit(grid, 8, 2, sibling);
    CHECK_OK(celg_group_set_visible(grid, dialog, true));
    CELG_CHECK_EQ(hit_at(grid, 12, 7).kind, CELG_HIT_EMPTY_CELL);

    CHECK_OK(celg_grid_set_modal_group(grid, CELG_GROUP_NONE));
    check_chunk_hit(grid, 12, 7, loose);

    /* Destroying another group changes nothing; destroying this one ends it,
       also for a new group in the same slot. */
    CHECK_OK(celg_grid_set_modal_group(grid, dialog));
    CHECK_OK(celg_group_destroy(grid, sibling));
    CHECK_OK(celg_grid_get_modal_group(grid, &modal));
    CELG_CHECK(celg_group_id_eq(modal, dialog));
    CHECK_OK(celg_group_destroy(grid, dialog));
    CHECK_OK(celg_grid_get_modal_group(grid, &modal));
    CELG_CHECK(celg_group_id_eq(modal, CELG_GROUP_NONE));
    CELG_CHECK_EQ(celg_grid_set_modal_group(grid, dialog), CELG_ERR_INVALID_HANDLE);
    check_chunk_hit(grid, 12, 7, loose);
    CHECK_OK(celg_grid_set_modal_group(grid, toast));
    celg_grid_clear(grid);
    CHECK_OK(celg_grid_get_modal_group(grid, &modal));
    CELG_CHECK(celg_group_id_eq(modal, CELG_GROUP_NONE));
    celg_grid_destroy(grid);
}

/* One hit as the specification ranks it, computed from public data only. */
typedef struct ref_pixel_hit {
    celg_group_id group;
    celg_chunk_id chunk;
    size_t span_index;
    int64_t rank[7]; /* Descending, most significant first. */
} ref_pixel_hit;

static int compare_ref_hits(const void *a, const void *b)
{
    const ref_pixel_hit *x = a;
    const ref_pixel_hit *y = b;
    for (size_t i = 0; i < 7; ++i) {
        if (x->rank[i] != y->rank[i]) {
            return x->rank[i] > y->rank[i] ? -1 : 1;
        }
    }
    return 0;
}

static bool ref_policy_earlier(const celg_grid *grid, const celg_group_info *group)
{
    celg_overlap_policy policy;
    CHECK_OK(celg_grid_get_overlap_policy(grid, &policy));
    return group == NULL || group->overlap_policy == CELG_GROUP_OVERLAP_INHERIT
        ? policy == CELG_OVERLAP_EARLIER_WINS
        : group->overlap_policy == CELG_GROUP_OVERLAP_EARLIER_WINS;
}

/* All hits on a pixel, or on the cell that contains it. */
static size_t ref_hits(
    const celg_grid *grid, float px, float py, bool exact, ref_pixel_hit *out, size_t capacity)
{
    celg_group_id groups[8];
    celg_chunk_id chunks[32];
    celg_group_id modal;
    celg_group_info m = {.visible = false};
    celg_cell_pos cell;
    size_t group_count;
    size_t chunk_count;
    size_t count = 0;

    CHECK_OK(celg_pixel_to_cell(grid, px, py, &cell));
    CHECK_OK(celg_grid_get_modal_group(grid, &modal));
    if (!celg_group_id_is_none(modal)) {
        CHECK_OK(celg_group_get_info(grid, modal, &m));
    }
    const int64_t outer = ref_policy_earlier(grid, NULL) ? -1 : 1;
    CHECK_OK(celg_grid_get_groups(grid, groups, 8, &group_count));
    for (size_t i = 0; i < group_count; ++i) {
        celg_group_info g;
        CHECK_OK(celg_group_get_info(grid, groups[i], &g));
        if (g.visible && g.opaque && ref_contains(g.effective_bounds, cell.x, cell.y) &&
            (!m.visible || celg_group_id_eq(g.id, modal) || g.layer > m.layer)) {
            CELG_CHECK(count < capacity);
            out[count++] = (ref_pixel_hit){
                .group = g.id, .rank = {g.layer, outer * (int64_t)g.order_seq}};
        }
    }
    CHECK_OK(celg_grid_get_chunks(grid, chunks, 32, &chunk_count));
    for (size_t i = 0; i < chunk_count; ++i) {
        celg_chunk_info c;
        celg_group_info g = {.visible = true};
        celg_span spans[4];
        CHECK_OK(celg_chunk_get_info(grid, chunks[i], &c));
        CHECK_OK(celg_chunk_get_spans(grid, chunks[i], spans, 4, NULL));
        const bool in_group = !celg_group_id_is_none(c.group);
        if (in_group) {
            CHECK_OK(celg_group_get_info(grid, c.group, &g));
        }
        if (!g.visible || !c.visible || !c.interactive ||
            (m.visible && !celg_group_id_eq(c.group, modal) && g.layer <= m.layer)) {
            continue;
        }
        const int64_t inner = ref_policy_earlier(grid, in_group ? &g : NULL) ? -1 : 1;
        for (size_t j = 0; j < c.span_count; ++j) {
            const celg_rect_f32 p = spans[j].pixel_rect;
            const bool hit = exact && c.layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS
                ? px >= p.x && px < p.x + p.w && py >= p.y && py < p.y + p.h
                : ref_contains(spans[j].cell_rect, cell.x, cell.y);
            if (hit) {
                CELG_CHECK(count < capacity);
                out[count++] = (ref_pixel_hit){
                    .group = c.group,
                    .chunk = c.id,
                    .span_index = j,
                    .rank = {
                        g.layer, outer * (int64_t)(in_group ? g.order_seq : c.order_seq), 1,
                        in_group ? c.z_order : 0, inner * (int64_t)c.order_seq,
                        inner * (int64_t)j, c.id.index}
                };
            }
        }
    }
    qsort(out, count, sizeof *out, compare_ref_hits);
    return count;
}

static void check_ref_hits(
    const celg_hit_result *hits, size_t total, const ref_pixel_hit *expected, size_t count)
{
    CELG_CHECK_INT(total, count);
    for (size_t i = 0; i < count; ++i) {
        CELG_CHECK_INT(hits[i].kind, celg_chunk_id_is_none(expected[i].chunk)
                                     ? CELG_HIT_GROUP_BACKGROUND : CELG_HIT_CHUNK);
        CELG_CHECK_INT(hits[i].group.index, expected[i].group.index);
        CELG_CHECK_INT(hits[i].group.generation, expected[i].group.generation);
        CELG_CHECK_INT(hits[i].chunk.index, expected[i].chunk.index);
        CELG_CHECK_INT(hits[i].chunk.generation, expected[i].chunk.generation);
        CELG_CHECK_INT(hits[i].span_index, expected[i].span_index);
    }
}

/* Mixed layout modes, policies, z-orders and modal groups against a plain sort.
   Coordinates are multiples of 0.5 px, so the reference needs no rounding. */
static void test_random_pixel_hits(void)
{
    const uint32_t seed = 0xCE110304u;
    uint32_t state = seed;
    for (int round = 0; round < 150; ++round) {
        current_case = (test_case_context){__func__, seed, round, 0};
        celg_grid *grid = make_pixel_grid(NULL, 2.5f, 4.0f);
        celg_group_id groups[4] = {{0u, 0u}};
        CHECK_OK(celg_grid_set_overlap_policy(grid, (celg_overlap_policy)random_int(&state, 0, 1)));
        for (size_t i = 1; i < 4; ++i) {
            ++current_case.operation;
            const int32_t x = random_int(&state, 0, 5);
            const int32_t y = random_int(&state, 0, 5);
            const int32_t layer = random_int(&state, -1, 1);
            const bool opaque = random_int(&state, 0, 1) == 0;
            groups[i] = add_group(grid, (celg_rect_i32){x, y, 8, 5}, layer, opaque);
            CHECK_OK(celg_group_set_overlap_policy(
                grid, groups[i], (celg_group_overlap_policy)random_int(&state, 0, 2)));
            CHECK_OK(celg_group_set_visible(grid, groups[i], random_int(&state, 0, 7) != 0));
        }
        for (int i = 0; i < 20; ++i) {
            celg_chunk_desc desc = celg_chunk_desc_default();
            ++current_case.operation;
            celg_span spans[3] = {0};
            for (size_t j = 0; j < 3; ++j) {
                spans[j].cell_rect.x = random_int(&state, -1, 9);
                spans[j].cell_rect.y = random_int(&state, -1, 5);
                spans[j].cell_rect.w = random_int(&state, 1, 4);
                spans[j].cell_rect.h = random_int(&state, 1, 3);
                spans[j].pixel_rect.x = (float)random_int(&state, -4, 50) * 0.5f;
                spans[j].pixel_rect.y = (float)random_int(&state, -4, 50) * 0.5f;
                spans[j].pixel_rect.w = (float)random_int(&state, 0, 20) * 0.5f;
                spans[j].pixel_rect.h = (float)random_int(&state, 0, 20) * 0.5f;
            }
            desc.group = groups[random_int(&state, 0, 3)];
            desc.z_order = random_int(&state, -1, 1);
            desc.visible = random_int(&state, 0, 9) != 0;
            const size_t count = (size_t)random_int(&state, 1, 3);
            CHECK_OK((random_int(&state, 0, 2) == 0 ? celg_chunk_create_spans
                                            : celg_chunk_create_pixel_spans)(
                grid, &desc, spans, count, NULL));
        }
        CHECK_OK(celg_grid_set_modal_group(grid, groups[random_int(&state, 0, 3)]));

        for (int i = 0; i < 400; ++i) {
            ++current_case.operation;
            const float px = (float)random_int(&state, 0, 60) * 0.5f;
            const float py = (float)random_int(&state, 0, 60) * 0.5f;
            ref_pixel_hit expected[64];
            celg_hit_result hits[64];
            celg_cell_pos cell;
            size_t total;

            size_t count = ref_hits(grid, px, py, true, expected, 64);
            CHECK_OK(celg_hit_test_pixel_all(grid, px, py, hits, 64, &total));
            check_ref_hits(hits, total, expected, count);
            celg_hit_result top = pixel_hit(grid, px, py);
            check_ref_hits(&top, top.kind != CELG_HIT_EMPTY_CELL, expected, count > 0);

            count = ref_hits(grid, px, py, false, expected, 64);
            CHECK_OK(celg_pixel_to_cell(grid, px, py, &cell));
            CHECK_OK(celg_hit_test_cell_all(grid, cell.x, cell.y, hits, 64, &total));
            check_ref_hits(hits, total, expected, count);
            top = hit_at(grid, cell.x, cell.y);
            check_ref_hits(&top, top.kind != CELG_HIT_EMPTY_CELL, expected, count > 0);
        }
        celg_grid_destroy(grid);
    }
    current_case = (test_case_context){0};
}

/* --- Stack ------------------------------------------------------------------ */

static void check_entry(
    const celg_stack_entry *entry, celg_group_id group, celg_chunk_id chunk, size_t span_index)
{
    CELG_CHECK_EQ(entry->kind, celg_chunk_id_is_none(chunk) ? CELG_HIT_GROUP_BACKGROUND
                                                            : CELG_HIT_CHUNK);
    CELG_CHECK(celg_group_id_eq(entry->group, group));
    CELG_CHECK(celg_chunk_id_eq(entry->chunk, chunk));
    CELG_CHECK_EQ(entry->span_index, span_index);
}

static void test_stack_arguments(void)
{
    celg_grid *grid = make_grid(10, 10);
    celg_stack_entry entries[4];
    size_t total = 99;

    /* Empty: nothing to report, so no buffer is too small. */
    CHECK_OK(celg_grid_get_stack(grid, NULL, 0, &total));
    CELG_CHECK_EQ(total, 0);
    total = 99;
    CHECK_OK(celg_grid_get_stack(grid, entries, 0, &total));
    CELG_CHECK_EQ(total, 0);
    total = 99;
    CHECK_OK(celg_grid_get_stack(grid, entries, 4, &total));
    CELG_CHECK_EQ(total, 0);
    CHECK_OK(celg_grid_get_stack(grid, NULL, 0, NULL));
    CELG_CHECK_EQ(check_stack(grid, entries, 4), 0);

    add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);
    add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);
    total = 99;
    CELG_CHECK_EQ(celg_grid_get_stack(NULL, entries, 4, &total), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_get_stack(NULL, NULL, 0, &total), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_get_stack(grid, NULL, 1, &total), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(total, 99);
    CELG_CHECK_EQ(check_stack(grid, entries, 4), 2);

    celg_grid_clear(grid);
    CELG_CHECK_EQ(check_stack(grid, entries, 4), 0);
    celg_grid_destroy(grid);
}

static void test_stack_contents(void)
{
    tracker t = {0};
    celg_grid *grid = make_pixel_grid(&t, 10.5f, 20.0f);
    celg_grid_metrics metrics;
    CHECK_OK(celg_grid_get_metrics(grid, &metrics));

    /* Left out: hidden groups with all they contain, hidden chunks, backgrounds
       of groups that are not opaque, and destroyed elements. */
    const celg_group_id hidden = add_group(grid, (celg_rect_i32){0, 0, 4, 4}, 9, true);
    add_chunk(grid, hidden, 0, 0, 1, 1);
    CHECK_OK(celg_group_set_visible(grid, hidden, false));
    const celg_group_id clear = add_group(grid, (celg_rect_i32){0, 0, 4, 4}, 3, false);
    CHECK_OK(celg_chunk_set_visible(grid, add_chunk(grid, clear, 0, 0, 1, 1), false));
    CHECK_OK(celg_chunk_destroy(grid, add_chunk(grid, clear, 0, 0, 1, 1)));
    const celg_group_id gone = add_group(grid, (celg_rect_i32){0, 0, 4, 4}, 3, true);
    add_chunk(grid, gone, 0, 0, 1, 1);
    CHECK_OK(celg_group_destroy(grid, gone));

    /* Included although nothing can hit them: a chunk that is not interactive,
       chunks outside the grid, and a span without an area. */
    const celg_chunk_id label = add_chunk(grid, clear, 1, 1, 2, 1);
    CHECK_OK(celg_chunk_set_interactive(grid, label, false));
    const celg_chunk_id outside = add_chunk(grid, clear, -50, 1000, 2, 1);
    const celg_chunk_id empty = add_pixels(grid, clear, (celg_rect_f32){3.25f, 4.5f, 0.0f, 0.0f});
    /* Backgrounds are not clipped, and unlimited bounds are resolved. */
    const celg_group_id wide = add_group(grid, (celg_rect_i32){-3, -2, 500, 400}, 2, true);
    const celg_group_id whole = add_group(grid, (celg_rect_i32){0, 0, 0, 0}, 1, true);

    celg_stack_entry entries[8];
    const size_t calls = t.calls;
    t.fail_at = calls + 1; /* Any allocation would fail, and be counted. */
    CELG_CHECK_EQ(check_stack(grid, entries, 8), 5);
    CELG_CHECK_EQ(t.calls, calls); /* Counts reallocations as well. */
    t.fail_at = 0;

    check_entry(&entries[0], clear, empty, 0);
    check_entry(&entries[1], clear, outside, 0);
    check_entry(&entries[2], clear, label, 0);
    for (size_t i = 0; i < 3; ++i) {
        celg_stack_entry expected = entries[i];
        CHECK_OK(celg_chunk_get_spans(grid, entries[i].chunk, &expected.span, 1, NULL));
        CELG_CHECK(same_stack_entry(&entries[i], &expected));
    }
    CHECK_RECT(entries[0].span.pixel_rect, 3.25f, 4.5f, 0.0f, 0.0f);
    CHECK_RECT(entries[1].span.cell_rect, -50, 1000, 2, 1);

    check_entry(&entries[3], wide, CELG_CHUNK_NONE, 0);
    CHECK_RECT(entries[3].span.cell_rect, -3, -2, 500, 400);
    CHECK_RECT(entries[3].span.pixel_rect, -31.5f, -40.0f, 5250.0f, 8000.0f);
    check_entry(&entries[4], whole, CELG_CHUNK_NONE, 0);
    CHECK_RECT(entries[4].span.cell_rect, 0, 0, metrics.cols, metrics.rows);
    CHECK_RECT(entries[4].span.pixel_rect, 0.0f, 0.0f,
               metrics.total_width_px, metrics.total_height_px);
    for (size_t i = 3; i < 5; ++i) {
        CELG_CHECK(entries[i].span.elem_offset == 0 && entries[i].span.elem_length == 0);
    }
    celg_grid_destroy(grid);
    CELG_CHECK(t.live == 0 && t.bytes == 0);
}

/* Each comparison of the priority order decides at least one neighbouring pair. */
static void test_stack_priority(void)
{
    celg_grid *grid = make_grid(20, 10);
    const celg_rect_i32 area = {0, 0, 5, 5};
    const celg_rect_i32 rects[] = {{0, 0, 1, 1}, {9, 9, 1, 1}, {0, 0, 1, 1}};
    const celg_group_id top = add_group(grid, area, 3, false);
    const celg_group_id low = add_group(grid, area, -1, true);
    const celg_group_id a = add_group(grid, area, 0, true);
    const celg_chunk_id loose = add_chunk(grid, CELG_GROUP_NONE, 0, 0, 1, 1);
    const celg_group_id b = add_group(grid, area, 0, true);
    const celg_chunk_id pinned = add_chunk(grid, a, 0, 0, 1, 1);
    const celg_chunk_id plain = add_chunk(grid, a, 0, 0, 1, 1);
    const celg_chunk_id parts = add_spans(grid, a, rects, 3);
    const celg_chunk_id sunk = add_chunk(grid, a, 0, 0, 1, 1);
    const celg_chunk_id in_b = add_chunk(grid, b, 0, 0, 1, 1);
    const celg_chunk_id in_top = add_chunk(grid, top, 0, 0, 1, 1);
    CHECK_OK(celg_chunk_set_z_order(grid, pinned, 5));
    CHECK_OK(celg_chunk_set_z_order(grid, sunk, INT32_MIN));
    CHECK_OK(celg_chunk_set_z_order(grid, loose, INT32_MAX)); /* No effect without a group. */

    for (int grid_policy = 0; grid_policy < 2; ++grid_policy) {
        CHECK_OK(celg_grid_set_overlap_policy(grid, (celg_overlap_policy)grid_policy));
        for (int group_policy = 0; group_policy < 3; ++group_policy) {
            CHECK_OK(celg_group_set_overlap_policy(
                grid, a, (celg_group_overlap_policy)group_policy));
            const bool earlier = group_policy == 0 ? grid_policy == 1 : group_policy == 2;
            celg_stack_entry entries[16];
            CELG_CHECK_EQ(check_stack(grid, entries, 16), 12);

            check_entry(&entries[0], top, in_top, 0);
            const size_t at_a = grid_policy == 1 ? 1 : 4;
            const size_t at_loose = grid_policy == 1 ? 8 : 3;
            const size_t at_b = grid_policy == 1 ? 9 : 1;
            check_entry(&entries[at_a], a, pinned, 0);
            check_entry(&entries[at_a + (earlier ? 1 : 4)], a, plain, 0);
            for (size_t i = 0; i < 3; ++i) {
                check_entry(&entries[at_a + (earlier ? 2 + i : 3 - i)], a, parts, i);
            }
            check_entry(&entries[at_a + 5], a, sunk, 0);
            check_entry(&entries[at_a + 6], a, CELG_CHUNK_NONE, 0);
            check_entry(&entries[at_loose], CELG_GROUP_NONE, loose, 0);
            check_entry(&entries[at_b], b, in_b, 0);
            check_entry(&entries[at_b + 1], b, CELG_CHUNK_NONE, 0);
            check_entry(&entries[11], low, CELG_CHUNK_NONE, 0);
        }
    }

    /* The order follows later changes. */
    celg_stack_entry entries[16];
    CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_LATER_WINS));
    CHECK_OK(celg_group_set_layer(grid, low, 4));
    CHECK_OK(celg_group_bring_to_front(grid, a));
    CELG_CHECK_EQ(check_stack(grid, entries, 16), 12);
    check_entry(&entries[0], low, CELG_CHUNK_NONE, 0);
    check_entry(&entries[1], top, in_top, 0);
    check_entry(&entries[2], a, pinned, 0);
    celg_grid_destroy(grid);
}

static void test_stack_modal(void)
{
    celg_grid *grid = make_grid(20, 10);
    const celg_group_id below = add_group(grid, (celg_rect_i32){0, 0, 5, 5}, -1, true);
    const celg_group_id modal = add_group(grid, (celg_rect_i32){0, 0, 5, 5}, 0, true);
    const celg_group_id beside = add_group(grid, (celg_rect_i32){0, 0, 5, 5}, 0, true);
    const celg_chunk_id in_modal = add_chunk(grid, modal, 0, 0, 1, 1);
    const celg_chunk_id in_beside = add_chunk(grid, beside, 0, 0, 1, 1);
    celg_stack_entry entries[8];

    /* The modal state does not change the stack. Blocked elements stay, even
       in front of the modal group if they are on its layer. */
    for (int blocked = 0; blocked < 2; ++blocked) {
        CHECK_OK(celg_grid_set_modal_group(grid, blocked == 1 ? modal : CELG_GROUP_NONE));
        CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_LATER_WINS));
        CELG_CHECK_EQ(check_stack(grid, entries, 8), 5);
        check_entry(&entries[0], beside, in_beside, 0);
        check_entry(&entries[1], beside, CELG_CHUNK_NONE, 0);
        check_entry(&entries[2], modal, in_modal, 0);
        check_entry(&entries[3], modal, CELG_CHUNK_NONE, 0);
        check_entry(&entries[4], below, CELG_CHUNK_NONE, 0);
        check_chunk_hit(grid, 0, 0, blocked == 1 ? in_modal : in_beside);

        CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_EARLIER_WINS));
        CELG_CHECK_EQ(check_stack(grid, entries, 8), 5);
        check_entry(&entries[0], modal, in_modal, 0);
        check_entry(&entries[1], modal, CELG_CHUNK_NONE, 0);
        check_entry(&entries[2], beside, in_beside, 0);
        check_entry(&entries[4], below, CELG_CHUNK_NONE, 0);
    }
    celg_grid_destroy(grid);
}

int main(void)
{
    test_status_name();
    test_grid_create_validation();
    test_grid_resize_and_metrics();
    test_group_validation();
    test_group_lifecycle();
    test_chunk_lifecycle();
    test_user_data();
    test_create_from_pixels();
    test_cursor();
    test_generation_rollover();
    test_order_compaction();
    test_array_getters();
    test_allocator_accounting();
    test_pixel_to_cell();
    test_hit_priority();
    test_hit_all();
    test_nav_basics();
    test_nav_step_cell();
    test_nav_move_chunk();
    test_nav_groups_and_occlusion();
    test_nav_occlusion_gaps();
    test_nav_extremes();
    test_random_against_reference();
    test_create_spans();
    test_span_memory();
    test_cursor_settings();
    test_cursor_set_origin();
    test_cursor_wrap_cells();
    test_measured_spans();
    test_measured_edges();
    test_measured_failures();
    test_measured_allocation_failures();
    test_span_hits();
    test_span_occlusion();
    test_span_navigation();
    test_pixel_rect_to_cells();
    test_pixel_chunks();
    test_pixel_chunk_memory();
    test_pixel_resize();
    test_pixel_hits();
    test_pixel_cursor_setup();
    test_pixel_newline();
    test_pixel_row_snap();
    test_pixel_measured();
    test_pixel_measured_failures();
    test_pixel_measured_allocations();
    test_pixel_bounding_box();
    test_pixel_measured_growth();
    test_group_modes();
    test_inner_priority();
    test_modal_group();
    test_random_pixel_hits();
    test_stack_arguments();
    test_stack_contents();
    test_stack_priority();
    test_stack_modal();
    return EXIT_SUCCESS;
}
