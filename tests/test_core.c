#include <celg/celg.h>

#include <float.h>
#include <math.h>
#include <stdalign.h>
#include <stdint.h>
#include <string.h>

#include "celg_internal.h" /* Only for forcing slot generations. */
#include "test_harness.h"
#include "test_allocator.h"

#define CHECK_OK(expr) CELG_CHECK_EQ((expr), CELG_OK)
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

static void test_grid_create_validation(void)
{
    const celg_grid_config good = celg_grid_config_default();
    max_align_t dummy;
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

    /* Reserved for later phases versus plain garbage. */
    celg_group_desc d = good;
    d.layout_mode = CELG_LAYOUT_PIXEL_CONTINUOUS;
    id = valid;
    CELG_CHECK_EQ(celg_group_create(grid, &d, &id), CELG_ERR_UNSUPPORTED);
    CELG_CHECK(celg_group_id_is_none(id));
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
    CELG_CHECK_EQ((uintptr_t)data % alignof(max_align_t), 0);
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
    CELG_CHECK_EQ((uintptr_t)data % alignof(max_align_t), 0);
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
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &cursor, &desc, 1, 1, NULL), CELG_ERR_INVALID_ARG);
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

static uint32_t random_state = 20240229u;

static int32_t random_int(int32_t low, int32_t high)
{
    random_state = random_state * 1664525u + 1013904223u;
    return low + (int32_t)((random_state >> 8) % (uint32_t)(high - low + 1));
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

static void check_random_moves(const celg_grid *grid, const celg_group_id *groups)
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

        options.wrap = random_int(0, 1) != 0;
        options.respect_occlusion = random_int(0, 3) != 0;
        if (random_int(0, 1) != 0) {
            celg_group_info g;
            options.scope = CELG_NAV_SCOPE_GROUP;
            options.group = groups[random_int(0, RANDOM_GROUPS - 1)];
            CHECK_OK(celg_group_get_info(grid, options.group, &g));
            const celg_rect_i32 b = g.effective_bounds;
            const int32_t x1 = b.x + b.w < RANDOM_SIDE ? b.x + b.w : RANDOM_SIDE;
            const int32_t y1 = b.y + b.h < RANDOM_SIDE ? b.y + b.h : RANDOM_SIDE;
            scope_rect.x = b.x > 0 ? b.x : 0;
            scope_rect.y = b.y > 0 ? b.y : 0;
            scope_rect.w = x1 - scope_rect.x;
            scope_rect.h = y1 - scope_rect.y;
        }
        if (random_int(0, 1) != 0) {
            excluded = chunks[random_int(0, (int32_t)total - 1)];
            CHECK_OK(celg_chunk_get_spans(grid, excluded, origins, RANDOM_SPANS, &origin_count));
            CHECK_OK(celg_nav_move_chunk(grid, excluded, (celg_dir)d, &options, &r));
        } else {
            const int32_t x = random_int(0, RANDOM_SIDE - 1);
            const int32_t y = random_int(0, RANDOM_SIDE - 1);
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
        if (celg_chunk_id_is_none(expected)) {
            check_not_found(&r);
        } else {
            check_moved(&r, expected, wrapped);
            check_moved_to_span(
                &r, expected, best_index, best_span.cell_rect.x, best_span.cell_rect.y);
        }
    }
}

static void test_random_against_reference(void)
{
    for (int round = 0; round < 800; ++round) {
        celg_grid *grid = make_grid(RANDOM_SIDE, RANDOM_SIDE);
        celg_group_id groups[RANDOM_GROUPS];

        if (random_int(0, 1) != 0) {
            CHECK_OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_EARLIER_WINS));
        }
        for (int i = 0; i < RANDOM_GROUPS; ++i) {
            celg_rect_i32 bounds = {
                random_int(-3, 14), random_int(-3, 14), random_int(1, 9), random_int(1, 9)
            };
            if (random_int(0, 5) == 0) {
                bounds = (celg_rect_i32){0, 0, 0, 0};
            }
            groups[i] = add_group(grid, bounds, random_int(-1, 1), random_int(0, 1) != 0);
            CHECK_OK(celg_group_set_visible(grid, groups[i], random_int(0, 5) != 0));
        }
        for (int i = 0; i < RANDOM_CHUNKS; ++i) {
            const int32_t owner = random_int(-1, RANDOM_GROUPS - 1);
            celg_rect_i32 rects[RANDOM_SPANS];
            /* Single spans in the first rounds, small mixed ones later on. */
            const int32_t count = round < 200 ? 1 : random_int(1, RANDOM_SPANS);
            for (int32_t j = 0; j < count; ++j) {
                const int32_t side = count == 1 ? 6 : 4;
                rects[j].x = random_int(-3, 13);
                rects[j].y = random_int(-3, 13);
                rects[j].w = random_int(1, side);
                rects[j].h = random_int(1, side);
            }
            const celg_chunk_id id = add_spans(
                grid, owner < 0 ? CELG_GROUP_NONE : groups[owner], rects, (size_t)count);
            CHECK_OK(celg_chunk_set_visible(grid, id, random_int(0, 7) != 0));
            CHECK_OK(celg_chunk_set_interactive(grid, id, random_int(0, 7) != 0));
            if (random_int(0, 4) == 0) {
                CHECK_OK(celg_chunk_bring_to_front(grid, id));
            }
        }
        CHECK_OK(celg_group_bring_to_front(grid, groups[random_int(0, RANDOM_GROUPS - 1)]));

        for (int32_t y = 0; y < RANDOM_SIDE; ++y) {
            for (int32_t x = 0; x < RANDOM_SIDE; ++x) {
                const ref_hit expected = ref_hit_test(grid, x, y);
                const celg_hit_result hit = hit_at(grid, x, y);
                celg_hit_result all[RANDOM_CHUNKS * RANDOM_SPANS + RANDOM_GROUPS];
                size_t total;

                CHECK_OK(celg_hit_test_cell_all(
                    grid, x, y, all, sizeof all / sizeof all[0], &total));
                CELG_CHECK_EQ(expected.found, total > 0);
                if (!expected.found) {
                    CELG_CHECK_EQ(hit.kind, CELG_HIT_EMPTY_CELL);
                    continue;
                }
                CELG_CHECK_EQ(hit.kind, expected.is_chunk ? CELG_HIT_CHUNK : CELG_HIT_GROUP_BACKGROUND);
                CELG_CHECK(celg_chunk_id_eq(hit.chunk, expected.chunk));
                CELG_CHECK(celg_group_id_eq(hit.group, expected.group));
                CELG_CHECK_EQ(hit.span_index, expected.span_index);
                CELG_CHECK_EQ(all[0].span_index, hit.span_index);
                CELG_CHECK_EQ(all[0].kind, hit.kind);
                CELG_CHECK(celg_chunk_id_eq(all[0].chunk, hit.chunk));
                CELG_CHECK(celg_group_id_eq(all[0].group, hit.group));
            }
        }
        check_random_moves(grid, groups);
        celg_grid_destroy(grid);
    }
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
    CELG_CHECK_EQ(celg_cursor_set_line_advance_mode(&c, (celg_line_advance_mode)2),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_cursor_set_line_advance_mode(NULL, CELG_LINE_ADVANCE_FIXED),
                  CELG_ERR_INVALID_ARG);
    CELG_CHECK(c.wrap_mode == CELG_WRAP_CELL && c.advance_mode == CELG_LINE_ADVANCE_FIXED);
    celg_cursor broken = c;
    broken.wrap_mode = (celg_wrap_mode)2;
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &broken, &chunk, 1, 1, &id), CELG_ERR_INVALID_ARG);
    broken = c;
    broken.advance_mode = (celg_line_advance_mode)2;
    CELG_CHECK_EQ(celg_cursor_put_cells(grid, &broken, &chunk, 1, 1, &id), CELG_ERR_INVALID_ARG);
    CELG_CHECK_EQ(celg_grid_chunk_count(grid), 0);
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

int main(void)
{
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
    test_cursor_wrap_cells();
    test_measured_spans();
    test_measured_edges();
    test_measured_failures();
    test_measured_allocation_failures();
    test_span_hits();
    test_span_occlusion();
    test_span_navigation();
    return EXIT_SUCCESS;
}
