/* Boundary cases. The private header is used for otherwise
   unreachable counters, equal sequence numbers and slot capacity checks. */
#include "celg_internal.h"
#include "test_allocator.h"
#include "test_harness.h"

#include <float.h>
#include <math.h>

#define OK(expr) CELG_CHECK_EQ((expr), CELG_OK)
#define INVALID(expr) CELG_CHECK_EQ((expr), CELG_ERR_INVALID_ARG)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static celg_grid *make_grid(int32_t cols, int32_t rows)
{
    celg_grid_config config = celg_grid_config_default();
    celg_grid *grid = NULL;
    config.cols = cols;
    config.rows = rows;
    OK(celg_grid_create(&config, &grid));
    return grid;
}

static celg_group_id group_at(celg_grid *grid, celg_rect_i32 bounds, int32_t layer, bool opaque)
{
    celg_group_desc desc = celg_group_desc_default();
    celg_group_id id;
    desc.bounds = bounds;
    desc.layer = layer;
    desc.opaque = opaque;
    OK(celg_group_create(grid, &desc, &id));
    return id;
}

static celg_chunk_id place(celg_grid *grid, celg_group_id group, celg_rect_i32 rect)
{
    celg_chunk_desc desc = celg_chunk_desc_default();
    celg_chunk_id id;
    desc.cell_rect = rect;
    desc.group = group;
    OK(celg_chunk_create(grid, &desc, &id));
    return id;
}

static void test_arguments(void)
{
    celg_grid *grid = make_grid(4, 4);
    celg_group_desc gd = celg_group_desc_default();
    celg_chunk_desc cd = celg_chunk_desc_default();
    celg_cursor cursor;
    for (int layout = 0; layout <= 2; ++layout) {
        for (int wrap = 0; wrap <= 2; ++wrap) {
            gd.layout_mode = (celg_layout_mode)layout;
            gd.wrap_mode = (celg_wrap_mode)wrap;
            if (layout == 0 && wrap < 2) {
                OK(celg_group_create(grid, &gd, NULL));
                continue;
            }
            celg_group_id out = {1, 1};
            const celg_status expected = layout == 2 || wrap == 2
                ? CELG_ERR_INVALID_ARG : CELG_ERR_UNSUPPORTED;
            CELG_CHECK_EQ(celg_group_create(grid, &gd, &out), expected);
            CELG_CHECK(celg_group_id_eq(out, CELG_GROUP_NONE));
        }
    }
    CELG_CHECK_EQ(celg_grid_group_count(grid), 2);
    CELG_CHECK_EQ(celg_grid_get_groups(grid, &cd.group, 1, NULL), CELG_ERR_BUFFER_TOO_SMALL);
    OK(celg_chunk_create(grid, &cd, NULL));
    OK(celg_chunk_create_from_pixels(grid, &cd, 0, 0, NULL));
    OK(celg_cursor_init(&cursor, INT32_MIN, INT32_MIN, 1));
    INVALID(celg_cursor_put_cells(grid, &cursor, &cd, 1, 1, NULL));
    CELG_CHECK_EQ(cursor.pos.x, INT32_MIN);
    CELG_CHECK_EQ(celg_group_chunk_count(grid, cd.group), 2);
    INVALID(celg_group_set_bounds(NULL, cd.group, gd.bounds));
    INVALID(celg_group_set_visible(NULL, cd.group, true));
    INVALID(celg_group_set_opaque(NULL, cd.group, true));
    INVALID(celg_group_bring_to_front(NULL, cd.group));
    celg_chunk_id ids[2];
    OK(celg_group_get_chunks(grid, cd.group, ids, 2, NULL));
    INVALID(celg_chunk_set_cell_rect(NULL, ids[0], cd.cell_rect));
    INVALID(celg_chunk_set_visible(NULL, ids[0], true));
    INVALID(celg_chunk_set_interactive(NULL, ids[0], true));
    INVALID(celg_chunk_bring_to_front(NULL, ids[0]));
    size_t size = 99;
    CELG_CHECK(celg_chunk_user_data_mut(NULL, ids[0], &size) == NULL && size == 0);
    OK(celg_group_destroy(grid, cd.group));
    celg_chunk_id out = ids[0];
    CELG_CHECK_EQ(celg_chunk_create_from_pixels(grid, &cd, 1, 1, &out), CELG_ERR_INVALID_HANDLE);
    CELG_CHECK(celg_chunk_id_eq(out, CELG_CHUNK_NONE));
    celg_nav_result result;
    CELG_CHECK_EQ(celg_nav_move_chunk(grid, ids[1], CELG_DIR_E, NULL, &result),
                  CELG_ERR_INVALID_HANDLE);
    celg_grid_destroy(grid);
}

static void test_slot_order_and_rollover(void)
{
    celg_grid *grid = make_grid(4, 4);
    const celg_rect_i32 unit = {0, 0, 1, 1};
    celg_group_id a = group_at(grid, unit, 0, false);
    const celg_group_id b = group_at(grid, unit, 0, false);
    grid->groups[a.index - 1u].generation = UINT32_MAX;
    a.generation = UINT32_MAX;
    celg_chunk_id first = place(grid, a, unit);
    const celg_chunk_id other = place(grid, b, unit);
    const celg_chunk_id last = place(grid, a, unit);
    grid->chunks[first.index - 1u].generation = UINT32_MAX;
    first.generation = UINT32_MAX;
    OK(celg_chunk_destroy(grid, first));
    celg_chunk_id reused = place(grid, a, unit);
    CELG_CHECK(reused.index == first.index && reused.generation == 1u);
    CELG_CHECK_EQ(celg_chunk_destroy(grid, first), CELG_ERR_INVALID_HANDLE);

    celg_chunk_id chunks[4] = {0};
    size_t total = 0;
    OK(celg_grid_get_chunks(grid, NULL, 0, &total));
    CELG_CHECK_EQ(total, 3);
    INVALID(celg_grid_get_chunks(grid, NULL, 1, NULL));
    CELG_CHECK_EQ(celg_grid_get_chunks(grid, chunks, 2, NULL), CELG_ERR_BUFFER_TOO_SMALL);
    CELG_CHECK(celg_chunk_id_eq(chunks[0], reused) && celg_chunk_id_eq(chunks[1], other));
    CELG_CHECK(celg_chunk_id_is_none(chunks[2]));
    OK(celg_grid_get_chunks(grid, chunks, 4, NULL));
    CELG_CHECK(celg_chunk_id_eq(chunks[2], last) && celg_chunk_id_is_none(chunks[3]));
    INVALID(celg_group_get_chunks(grid, a, NULL, 1, NULL));
    OK(celg_group_get_chunks(grid, a, NULL, 0, NULL));
    CELG_CHECK_EQ(celg_group_get_chunks(grid, a, chunks, 1, &total), CELG_ERR_BUFFER_TOO_SMALL);
    CELG_CHECK(total == 2 && celg_chunk_id_eq(chunks[1], other));
    OK(celg_group_get_chunks(grid, a, chunks, 2, NULL));
    CELG_CHECK(celg_chunk_id_eq(chunks[0], reused) && celg_chunk_id_eq(chunks[1], last));
    celg_span span = {.elem_length = 99};
    OK(celg_chunk_get_spans(grid, reused, NULL, 0, NULL));
    INVALID(celg_chunk_get_spans(grid, reused, NULL, 1, NULL));
    CELG_CHECK_EQ(celg_chunk_get_spans(grid, reused, &span, 0, NULL), CELG_ERR_BUFFER_TOO_SMALL);
    CELG_CHECK_EQ(span.elem_length, 99);
    OK(celg_chunk_get_spans(grid, reused, &span, 1, &total));
    CELG_CHECK(total == 1 && span.elem_length == 0 && span.cell_rect.w == 1);

    grid->chunks[reused.index - 1u].generation = UINT32_MAX;
    reused.generation = UINT32_MAX;
    OK(celg_group_clear_chunks(grid, a));
    CELG_CHECK(celg_group_is_valid(grid, a) && celg_chunk_is_valid(grid, other));
    CELG_CHECK(!celg_chunk_is_valid(grid, last) && !celg_chunk_is_valid(grid, reused));
    celg_chunk_id fresh = place(grid, a, unit);
    CELG_CHECK(fresh.index == reused.index && fresh.generation == 1u);
    grid->chunks[fresh.index - 1u].generation = UINT32_MAX;
    fresh.generation = UINT32_MAX;
    celg_grid_clear(grid);
    const celg_group_id again = group_at(grid, unit, 0, false);
    CELG_CHECK(again.index == a.index && again.generation == 1u);
    const celg_chunk_id child = place(grid, again, unit);
    CELG_CHECK(child.index == fresh.index && child.generation == 1u);
    CELG_CHECK(!celg_group_is_valid(grid, a) && !celg_chunk_is_valid(grid, fresh));
    CELG_CHECK_EQ(celg_group_destroy(grid, a), CELG_ERR_INVALID_HANDLE);
    OK(celg_group_destroy(grid, again));
    CELG_CHECK(!celg_chunk_is_valid(grid, child));

    celg_group_id old = group_at(grid, unit, 0, false);
    const celg_group_id second = group_at(grid, unit, 0, false);
    OK(celg_group_destroy(grid, old));
    const celg_group_id replacement = group_at(grid, unit, 0, false);
    celg_group_id groups[3] = {0};
    INVALID(celg_grid_get_groups(grid, NULL, 1, NULL));
    OK(celg_grid_get_groups(grid, NULL, 0, &total));
    CELG_CHECK_EQ(total, 2);
    CELG_CHECK_EQ(celg_grid_get_groups(grid, groups, 1, NULL), CELG_ERR_BUFFER_TOO_SMALL);
    CELG_CHECK(celg_group_id_eq(groups[0], replacement) && celg_group_id_is_none(groups[1]));
    OK(celg_grid_get_groups(grid, groups, 3, NULL));
    CELG_CHECK(celg_group_id_eq(groups[1], second) && celg_group_id_is_none(groups[2]));
    celg_grid_destroy(grid);
}

/* Replay the same sequence once per allocation site. Each pair of growing
   arrays is exercised with both chunk creation APIs. */
enum { BATCH = 40 };

static void check_saved(const celg_grid *grid, const celg_group_id *groups,
                        const celg_chunk_id *ids, size_t ng, size_t nc, size_t changed)
{
    CELG_CHECK_EQ(celg_grid_group_count(grid), ng);
    CELG_CHECK_EQ(celg_grid_chunk_count(grid), nc);
    for (size_t i = 0; i < ng; ++i) {
        CELG_CHECK(celg_group_is_valid(grid, groups[i]));
        CELG_CHECK_EQ(celg_group_chunk_count(grid, groups[i]), i < nc ? 1u : 0u);
    }
    for (size_t i = 0; i < nc; ++i) {
        celg_chunk_info info;
        OK(celg_chunk_get_info(grid, ids[i], &info));
        CELG_CHECK(celg_group_id_eq(info.group, groups[i]));
        size_t size = 0;
        const void *p = celg_chunk_user_data(grid, ids[i], &size);
        CELG_CHECK(p != NULL && size == sizeof i);
        CELG_CHECK_EQ(*(const size_t *)p, i < changed ? i + BATCH : i);
    }
}

static size_t exercise_allocations(bool pixels, size_t fail_at)
{
    tracker t = {.fail_at = fail_at};
    const celg_grid_config config = tracked_config(&t);
    celg_grid dummy = {0};
    celg_grid *grid = &dummy;
    celg_group_id groups[BATCH];
    celg_chunk_id ids[BATCH];
    const celg_group_desc gd = celg_group_desc_default();
    celg_chunk_desc cd = celg_chunk_desc_default();
    celg_status status = celg_grid_create(&config, &grid);
    if (status != CELG_OK) {
        CELG_CHECK(grid == NULL);
    } else {
        for (size_t i = 0; i < BATCH; ++i) {
            groups[i] = (celg_group_id){1, 1};
            status = celg_group_create(grid, &gd, &groups[i]);
            if (status != CELG_OK) {
                CELG_CHECK(celg_group_id_eq(groups[i], CELG_GROUP_NONE));
                check_saved(grid, groups, ids, i, i, i);
                break;
            }
            cd.group = groups[i];
            cd.user_data = &i;
            cd.user_data_size = sizeof i;
            ids[i] = (celg_chunk_id){1, 1};
            status = pixels ? celg_chunk_create_from_pixels(grid, &cd, 17, 7, &ids[i])
                            : celg_chunk_create(grid, &cd, &ids[i]);
            if (status != CELG_OK) {
                CELG_CHECK(celg_chunk_id_eq(ids[i], CELG_CHUNK_NONE));
                check_saved(grid, groups, ids, i + 1, i, i);
                break;
            }
            const size_t next = i + BATCH;
            const void *old = celg_chunk_user_data(grid, ids[i], NULL);
            const size_t before = t.bytes;
            status = celg_chunk_set_user_data(grid, ids[i], &next, sizeof next);
            if (status != CELG_OK) {
                CELG_CHECK_EQ(t.bytes, before);
                CELG_CHECK(celg_chunk_user_data(grid, ids[i], NULL) == old);
                check_saved(grid, groups, ids, i + 1, i + 1, i);
                break;
            }
        }
    }
    if (fail_at == 0) {
        OK(status);
        CELG_CHECK(t.reallocs >= 4);
        check_saved(grid, groups, ids, BATCH, BATCH, BATCH);
    } else {
        CELG_CHECK_EQ(status, CELG_ERR_OUT_OF_MEMORY);
        CELG_CHECK_EQ(t.calls, fail_at);
    }
    celg_grid_destroy(grid);
    CELG_CHECK(t.live == 0 && t.bytes == 0);
    return t.calls;
}

static void test_allocation_failures(void)
{
    for (int mode = 0; mode < 2; ++mode) {
        const size_t calls = exercise_allocations(mode != 0, 0);
        for (size_t k = 1; k <= calls; ++k) {
            (void)exercise_allocations(mode != 0, k);
        }
    }
}

static void test_memory_cycles(void)
{
    typedef struct payload { long double scale; int32_t code; char label[17]; } payload;
    const payload source = {1.25L, 123, "sample"};
    const size_t sizes[] = {1, 3, 7, 13, 17, sizeof source};
    tracker t = {0};
    const celg_grid_config config = tracked_config(&t);
    for (int cycle = 0; cycle < 8; ++cycle) {
        celg_grid *grid;
        OK(celg_grid_create(&config, &grid));
        size_t retained = 0;
        for (int pass = 0; pass < 12; ++pass) {
            celg_chunk_desc cd = celg_chunk_desc_default();
            cd.user_data = &source;
            for (size_t i = 0; i < BATCH; ++i) {
                cd.group = group_at(grid, cd.cell_rect, 0, false);
                cd.user_data_size = sizes[i % COUNT(sizes)];
                celg_chunk_id id;
                OK(celg_chunk_create(grid, &cd, &id));
                size_t size;
                const void *p = celg_chunk_user_data(grid, id, &size);
                CELG_CHECK(p != NULL && p != &source && size == cd.user_data_size);
                CELG_CHECK_EQ((uintptr_t)p % _Alignof(max_align_t), 0);
                CELG_CHECK_EQ(memcmp(p, &source, size), 0);
                OK(celg_chunk_set_user_data(grid, id, &source, sizeof source));
                payload *copy = celg_chunk_user_data_mut(grid, id, &size);
                CELG_CHECK(copy != NULL && size == sizeof source);
                CELG_CHECK_EQ((uintptr_t)copy % _Alignof(max_align_t), 0);
                CELG_CHECK(copy->scale == source.scale && copy->code == source.code);
            }
            celg_grid_clear(grid);
            if (pass == 0) {
                retained = t.bytes;
            }
            CELG_CHECK(t.live == 3 && t.bytes == retained);
        }
        for (int i = 0; i < 100; ++i) {
            celg_chunk_desc cd = celg_chunk_desc_default();
            cd.group = group_at(grid, cd.cell_rect, 0, false);
            cd.user_data = &source;
            cd.user_data_size = sizeof source;
            OK(celg_chunk_create(grid, &cd, NULL));
            OK(celg_group_destroy(grid, cd.group));
            CELG_CHECK(t.live == 3 && t.bytes == retained);
        }
        celg_grid_destroy(grid);
        CELG_CHECK(t.live == 0 && t.bytes == 0);
    }
}

static void test_impossible_sizes(void)
{
    tracker t = {0};
    const celg_grid_config config = tracked_config(&t);
    celg_grid *grid;
    OK(celg_grid_create(&config, &grid));
    celg_chunk_desc cd = celg_chunk_desc_default();
    cd.user_data = "abc";
    cd.user_data_size = 3;
    celg_chunk_id id;
    OK(celg_chunk_create(grid, &cd, &id));
    const size_t before = t.bytes;
    const size_t huge[] = {SIZE_MAX, SIZE_MAX - 1u, SIZE_MAX - 16u};
    for (size_t i = 0; i < COUNT(huge); ++i) {
        cd.user_data_size = huge[i];
        celg_chunk_id out = id;
        CELG_CHECK_EQ(celg_chunk_create(grid, &cd, &out), CELG_ERR_OUT_OF_MEMORY);
        CELG_CHECK_EQ(t.last_size, huge[i]);
        CELG_CHECK(celg_chunk_id_eq(out, CELG_CHUNK_NONE));
        CELG_CHECK_EQ(celg_chunk_set_user_data(grid, id, cd.user_data, huge[i]),
                      CELG_ERR_OUT_OF_MEMORY);
        CELG_CHECK_EQ(t.last_size, huge[i]);
        size_t size;
        const void *p = celg_chunk_user_data(grid, id, &size);
        CELG_CHECK(size == 3 && p != NULL && memcmp(p, "abc", 3) == 0);
        CELG_CHECK(t.bytes == before && celg_grid_chunk_count(grid) == 1);
    }
    celg_grid_destroy(grid);
    CELG_CHECK(t.live == 0 && t.bytes == 0);
}

static void check_blank(celg_hit_result hit, celg_hit_kind kind, int32_t x, int32_t y)
{
    CELG_CHECK(hit.kind == kind && hit.cell.x == x && hit.cell.y == y);
    CELG_CHECK(celg_group_id_eq(hit.group, CELG_GROUP_NONE));
    CELG_CHECK(celg_chunk_id_eq(hit.chunk, CELG_CHUNK_NONE));
    CELG_CHECK(hit.span_index == 0 && hit.elem_offset == 0 && hit.elem_length == 0);
}

static void test_float_limits(void)
{
    celg_grid *grid = make_grid(5, 3);
    const float tiny = nextafterf(0.0f, 1.0f);
    const float invalid[] = {-0.0f, -tiny, NAN, INFINITY, -INFINITY};
    celg_chunk_desc cd = celg_chunk_desc_default();
    celg_chunk_id id;
    celg_cell_pos cell;
    celg_hit_result hit;
    for (size_t i = 0; i < COUNT(invalid); ++i) {
        for (int axis = 0; axis < 2; ++axis) {
            celg_grid_config cfg = celg_grid_config_default();
            cfg.cell_w = axis == 0 ? invalid[i] : 1;
            cfg.cell_h = axis == 1 ? invalid[i] : 1;
            celg_grid *out = grid;
            INVALID(celg_grid_create(&cfg, &out));
            CELG_CHECK(out == NULL);
            INVALID(celg_grid_resize(grid, 1, 1, cfg.cell_w, cfg.cell_h));
            if (i == 0) {
                continue;
            }
            INVALID(celg_chunk_create_from_pixels(grid, &cd, cfg.cell_w, cfg.cell_h, &id));
            CELG_CHECK_EQ(celg_pixel_to_cell(grid, cfg.cell_w, cfg.cell_h, &cell),
                          CELG_ERR_OUT_OF_BOUNDS);
            OK(celg_hit_test_pixel(grid, cfg.cell_w, cfg.cell_h, &hit));
            check_blank(hit, CELG_HIT_NONE, 0, 0);
        }
    }
    const float limits[] = {tiny, FLT_MAX};
    for (size_t i = 0; i < COUNT(limits); ++i) {
        celg_grid_config cfg = celg_grid_config_default();
        cfg.cols = cfg.rows = 1;
        cfg.cell_w = cfg.cell_h = limits[i];
        celg_grid *other;
        OK(celg_grid_create(&cfg, &other));
        OK(celg_grid_resize(grid, 1, 1, limits[i], limits[i]));
        OK(celg_chunk_create_from_pixels(grid, &cd, limits[i], limits[i], &id));
        celg_chunk_info info;
        OK(celg_chunk_get_info(grid, id, &info));
        CELG_CHECK(info.cell_rect.w == 1 && info.cell_rect.h == 1);
        CELG_CHECK(info.pixel_rect.w == limits[i] && info.pixel_rect.h == limits[i]);
        OK(celg_pixel_to_cell(grid, -0.0f, -0.0f, &cell));
        CELG_CHECK(cell.x == 0 && cell.y == 0);
        OK(celg_hit_test_pixel(grid, -0.0f, -0.0f, &hit));
        CELG_CHECK(celg_chunk_id_eq(hit.chunk, id));
        CELG_CHECK_EQ(celg_pixel_to_cell(grid, limits[i], 0, &cell), CELG_ERR_OUT_OF_BOUNDS);
        OK(celg_hit_test_pixel(grid, 0, limits[i], &hit));
        check_blank(hit, CELG_HIT_NONE, 0, 0);
        celg_grid_destroy(other);
        celg_grid_clear(grid);
    }
    OK(celg_grid_resize(grid, 5, 3, 8, 4));
    const float x = nextafterf(40, 0);
    const float y = nextafterf(12, 0);
    OK(celg_pixel_to_cell(grid, x, y, &cell));
    CELG_CHECK(cell.x == 4 && cell.y == 2);
    OK(celg_hit_test_pixel(grid, x, y, &hit));
    check_blank(hit, CELG_HIT_EMPTY_CELL, 4, 2);
    const float outside[][2] = {
        {40, y}, {x, 12}, {nextafterf(40, INFINITY), y}, {x, nextafterf(12, INFINITY)},
        {FLT_MAX, 0}, {0, FLT_MAX}
    };
    for (size_t i = 0; i < COUNT(outside); ++i) {
        CELG_CHECK_EQ(celg_pixel_to_cell(grid, outside[i][0], outside[i][1], &cell),
                      CELG_ERR_OUT_OF_BOUNDS);
        OK(celg_hit_test_pixel(grid, outside[i][0], outside[i][1], &hit));
        check_blank(hit, CELG_HIT_NONE, 0, 0);
    }
    const struct { float w, h; int32_t cols, rows; } sizes[] = {
        {-0.0f, tiny, 1, 1}, {x, y, 5, 3}, {40, 12, 5, 3},
        {nextafterf(40, INFINITY), nextafterf(12, INFINITY), 6, 4}
    };
    for (size_t i = 0; i < COUNT(sizes); ++i) {
        celg_chunk_info info;
        OK(celg_chunk_create_from_pixels(grid, &cd, sizes[i].w, sizes[i].h, &id));
        OK(celg_chunk_get_info(grid, id, &info));
        CELG_CHECK(info.cell_rect.w == sizes[i].cols && info.cell_rect.h == sizes[i].rows);
    }
    CELG_CHECK_EQ(celg_chunk_create_from_pixels(grid, &cd, FLT_MAX, 0, &id),
                  CELG_ERR_OUT_OF_BOUNDS);
    CELG_CHECK(celg_chunk_id_eq(id, CELG_CHUNK_NONE));
    /* Sections 3.2 and 4.1 do not specify how an unrepresentable product
       should be reported. Record the observation without prescribing a policy. */
    celg_grid_clear(grid);
    OK(celg_grid_resize(grid, 2, 2, FLT_MAX, FLT_MAX));
    celg_grid_metrics metrics;
    OK(celg_grid_get_metrics(grid, &metrics));
    id = place(grid, CELG_GROUP_NONE, (celg_rect_i32){0,0,2,2});
    celg_span span;
    OK(celg_chunk_get_spans(grid, id, &span, 1, NULL));
    fprintf(stderr, "%s: FLT_MAX x 2: grid width %g, span width %g\n", __func__,
            (double)metrics.total_width_px, (double)span.pixel_rect.w);
    celg_grid_destroy(grid);
}

typedef struct expected_hit {
    celg_group_id group;
    celg_chunk_id chunk;
} expected_hit;

static void check_stack(const celg_grid *grid, const expected_hit *stack, size_t count)
{
    size_t total = SIZE_MAX;
    OK(celg_hit_test_cell_all(grid, 1, 1, NULL, 0, &total));
    CELG_CHECK_EQ(total, count);
    INVALID(celg_hit_test_cell_all(grid, 1, 1, NULL, 1, NULL));
    for (size_t cap = 0; cap <= count + 1; ++cap) {
        celg_hit_result hits[10] = {0};
        CELG_CHECK(cap < COUNT(hits));
        const celg_status expected = cap < count ? CELG_ERR_BUFFER_TOO_SMALL : CELG_OK;
        CELG_CHECK_EQ(celg_hit_test_cell_all(grid, 1, 1, hits, cap, NULL), expected);
        for (size_t i = 0; i < cap && i < count; ++i) {
            CELG_CHECK_EQ(hits[i].kind, stack[i].chunk.index == 0
                          ? CELG_HIT_GROUP_BACKGROUND : CELG_HIT_CHUNK);
            CELG_CHECK(celg_group_id_eq(hits[i].group, stack[i].group));
            CELG_CHECK(celg_chunk_id_eq(hits[i].chunk, stack[i].chunk));
        }
        CELG_CHECK_EQ(hits[cap < count ? cap : count].kind, CELG_HIT_NONE);
    }
}

static void test_stacks(void)
{
    celg_grid *grid = make_grid(5, 5);
    const celg_rect_i32 r = {1, 1, INT32_MAX, INT32_MAX};
    const celg_group_id none = CELG_GROUP_NONE;
    const celg_chunk_id bg = CELG_CHUNK_NONE;
    const celg_group_id high = group_at(grid, r, INT32_MAX, true);
    const celg_chunk_id loose = place(grid, none, r);
    const celg_group_id mid = group_at(grid, r, 0, true);
    const celg_group_id low = group_at(grid, r, INT32_MIN, true);
    const celg_chunk_id a = place(grid, mid, r);
    const celg_chunk_id b = place(grid, mid, r);
    const celg_chunk_id c = place(grid, high, r);
    const expected_hit later[] = {
        {high,c}, {high,bg}, {mid,b}, {mid,a}, {mid,bg}, {none,loose}, {low,bg}
    };
    const expected_hit earlier[] = {
        {high,c}, {high,bg}, {none,loose}, {mid,a}, {mid,b}, {mid,bg}, {low,bg}
    };
    check_stack(grid, later, COUNT(later));
    OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_EARLIER_WINS));
    check_stack(grid, earlier, COUNT(earlier));
    OK(celg_chunk_bring_to_front(grid, a));
    OK(celg_chunk_bring_to_front(grid, loose));
    check_stack(grid, later, COUNT(later));
    OK(celg_group_bring_to_front(grid, mid));
    OK(celg_group_set_visible(grid, high, false));
    OK(celg_chunk_set_interactive(grid, b, false));
    OK(celg_chunk_set_visible(grid, a, false));
    const expected_hit rest[] = {{none,loose}, {mid,bg}, {low,bg}};
    check_stack(grid, rest, COUNT(rest));
    celg_hit_result hit;
    OK(celg_hit_test_cell(grid, 1, 1, &hit));
    CELG_CHECK(celg_chunk_id_eq(hit.chunk, loose));
    OK(celg_hit_test_cell(grid, INT32_MIN, INT32_MAX, &hit));
    check_blank(hit, CELG_HIT_NONE, INT32_MIN, INT32_MAX);
    OK(celg_hit_test_cell(grid, 0, 0, &hit));
    check_blank(hit, CELG_HIT_EMPTY_CELL, 0, 0);
    celg_grid_destroy(grid);
}

static void check_move(celg_nav_result result, celg_chunk_id target, bool wrapped)
{
    CELG_CHECK(result.found && result.hit == CELG_HIT_CHUNK && result.wrapped == wrapped);
    CELG_CHECK(celg_chunk_id_eq(result.chunk, target));
}

static void check_miss(celg_nav_result result)
{
    CELG_CHECK(!result.found && !result.wrapped && result.hit == CELG_HIT_NONE);
    CELG_CHECK(result.cell.x == 0 && result.cell.y == 0);
    CELG_CHECK(celg_group_id_eq(result.group, CELG_GROUP_NONE));
    CELG_CHECK(celg_chunk_id_eq(result.chunk, CELG_CHUNK_NONE));
}

static void test_navigation(void)
{
    const celg_cell_pos delta[] = {
        {0,-1}, {1,-1}, {1,0}, {1,1}, {0,1}, {-1,1}, {-1,0}, {-1,-1}
    };
    celg_grid *grid = make_grid(9, 7);
    celg_nav_options opt = celg_nav_options_default();
    opt.scope = CELG_NAV_SCOPE_GROUP;
    opt.wrap = true;
    celg_nav_result r;
    const celg_group_id group = group_at(grid, (celg_rect_i32){-2, 4, 6, 8}, 0, true);
    opt.group = group;
    for (int i = 0; i < 8; ++i) {
        int32_t dx, dy;
        OK(celg_dir_delta((celg_dir)i, &dx, &dy));
        CELG_CHECK(dx == delta[i].x && dy == delta[i].y);
        const celg_cell_pos from = {-12, -8};
        OK(celg_nav_step_cell(grid, from, (celg_dir)i, &opt, &r));
        CELG_CHECK(r.found && r.wrapped && r.hit == CELG_HIT_GROUP_BACKGROUND);
        CELG_CHECK(r.cell.x == (4 + dx) % 4 && r.cell.y == 4 + (3 + dy) % 3);
    }
    OK(celg_group_set_bounds(grid, group, (celg_rect_i32){INT32_MAX, 0, INT32_MAX, 1}));
    OK(celg_nav_step_cell(grid, (celg_cell_pos){0,0}, CELG_DIR_W, &opt, &r));
    check_miss(r);
    OK(celg_group_set_bounds(grid, group, (celg_rect_i32){5, 3, 50, 50}));
    const celg_chunk_id start = place(grid, group, (celg_rect_i32){8,6,1,1});
    const celg_chunk_id corner = place(grid, group, (celg_rect_i32){5,3,1,1});
    /* The clipped 4x4 scope shifts the virtual SE origin to (4,2).
       The nearer candidate is on its axis, hence only Tier 1. */
    (void)place(grid, group, (celg_rect_i32){4,3,1,1});
    const celg_chunk_id loose = place(grid, CELG_GROUP_NONE, (celg_rect_i32){7,6,1,1});
    opt.group = CELG_GROUP_NONE;
    OK(celg_nav_move_chunk(grid, start, CELG_DIR_SE, &opt, &r));
    check_move(r, corner, true);
    OK(celg_nav_move_chunk(grid, loose, CELG_DIR_E, &opt, &r));
    check_move(r, start, false);
    opt.group = group;
    OK(celg_nav_move_from_cell(grid, (celg_cell_pos){8,6}, CELG_DIR_SE, &opt, &r));
    check_move(r, corner, true);

    celg_grid_clear(grid);
    const celg_cell_pos origin = {0, 3};
    const celg_chunk_id above = place(grid, CELG_GROUP_NONE, (celg_rect_i32){1,2,1,1});
    const celg_chunk_id below = place(grid, CELG_GROUP_NONE, (celg_rect_i32){1,4,1,1});
    const celg_chunk_id aligned = place(grid, CELG_GROUP_NONE, (celg_rect_i32){8,3,1,1});
    OK(celg_nav_move_from_cell(grid, origin, CELG_DIR_E, NULL, &r));
    check_move(r, aligned, false);
    OK(celg_chunk_destroy(grid, aligned));
    OK(celg_nav_move_from_cell(grid, origin, CELG_DIR_E, NULL, &r));
    check_move(r, below, false);
    OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_EARLIER_WINS));
    OK(celg_nav_move_from_cell(grid, origin, CELG_DIR_E, NULL, &r));
    check_move(r, above, false);
    OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_LATER_WINS));
    CELG_CHECK(above.index < below.index);
    grid->chunks[below.index - 1u].order_seq = grid->chunks[above.index - 1u].order_seq;
    OK(celg_nav_move_from_cell(grid, origin, CELG_DIR_E, NULL, &r));
    check_move(r, above, false);
    celg_grid_clear(grid);

    /* The diagonal projection exceeds 32 bits. The farther candidate
       has a smaller low score word: compare high words first. */
    opt = celg_nav_options_default();
    opt.respect_occlusion = false;
    const celg_cell_pos far = {INT32_MIN, INT32_MIN};
    const celg_chunk_id near = place(grid, CELG_GROUP_NONE, (celg_rect_i32){-1,-1,1,1});
    (void)place(grid, CELG_GROUP_NONE, (celg_rect_i32){0,0,1,1});
    OK(celg_nav_move_from_cell(grid, far, CELG_DIR_SE, &opt, &r));
    check_move(r, near, false);
    /* A perpendicular displacement alone crosses the 64-bit score boundary. */
    celg_grid_clear(grid);
    const celg_chunk_id closer = place(grid, CELG_GROUP_NONE, (celg_rect_i32){1,1073741823,1,1});
    (void)place(grid, CELG_GROUP_NONE, (celg_rect_i32){1,1073741824,1,1});
    OK(celg_nav_move_from_cell(grid, (celg_cell_pos){0,0}, CELG_DIR_E, &opt, &r));
    check_move(r, closer, false);
    celg_grid_destroy(grid);
}

static bool only_target(const celg_grid *grid, celg_chunk_id id, void *ctx)
{
    (void)grid;
    return celg_chunk_id_eq(id, *(const celg_chunk_id *)ctx);
}

/* A filter limits selection, never hit priority. Only the candidate can
   be returned, so even a non-winning candidate's exposure is observable. */
static void check_exposure(const celg_grid *grid, celg_chunk_id target, bool exposed)
{
    celg_nav_options opt = celg_nav_options_default();
    opt.filter = only_target;
    opt.filter_ctx = &target;
    celg_nav_result result;
    const celg_cell_pos west = {-20, 0};
    OK(celg_nav_move_from_cell(grid, west, CELG_DIR_E, &opt, &result));
    if (exposed) {
        check_move(result, target, false);
    } else {
        check_miss(result);
    }
    opt.respect_occlusion = false;
    OK(celg_nav_move_from_cell(grid, west, CELG_DIR_E, &opt, &result));
    check_move(result, target, false);
}

static void test_occlusion_unions(void)
{
    const celg_rect_i32 target = {0,0,4,4};
    const struct {
        celg_rect_i32 covers[5];
        size_t count;
        bool exposed;
    } cases[] = {
        {{{0,0,2,2}, {2,0,2,2}, {0,2,2,2}, {2,2,2,2}}, 4, false},
        {{{-3,-2,6,8}, {1,0,9,4}}, 2, false},
        {{{0,0,3,1}, {2,0,2,3}, {0,1,2,3}, {1,3,3,1}}, 4, false},
        /* Staggered rows leave only (2,2) exposed. */
        {{{0,0,3,1}, {2,0,2,2}, {0,1,2,3}, {1,3,3,1}, {3,2,1,1}}, 5, true},
        /* L-shaped cover, one cell left in the bottom right. */
        {{{0,0,3,4}, {3,0,1,3}}, 2, true},
        /* Diagonally offset edges leave just (1,1). */
        {{{0,0,2,1}, {0,1,1,3}, {2,0,2,2}, {1,2,3,2}}, 4, true}
    };
    celg_grid *grid = make_grid(4, 4);
    for (size_t i = 0; i < COUNT(cases); ++i) {
        for (int reverse = 0; reverse < 2; ++reverse) {
            celg_grid_clear(grid);
            celg_chunk_id id = CELG_CHUNK_NONE;
            if (!reverse) {
                id = place(grid, CELG_GROUP_NONE, target);
            }
            for (size_t j = 0; j < cases[i].count; ++j) {
                const size_t k = reverse ? cases[i].count - j - 1 : j;
                (void)place(grid, CELG_GROUP_NONE, cases[i].covers[k]);
            }
            if (reverse) {
                id = place(grid, CELG_GROUP_NONE, target);
            }
            OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_LATER_WINS));
            check_exposure(grid, id, reverse || cases[i].exposed);
            OK(celg_grid_set_overlap_policy(grid, CELG_OVERLAP_EARLIER_WINS));
            check_exposure(grid, id, !reverse || cases[i].exposed);
        }
    }
    celg_grid_clear(grid);
    const celg_chunk_id id = place(grid, CELG_GROUP_NONE, (celg_rect_i32){-2,-2,6,6});
    const celg_group_id mask = group_at(grid, (celg_rect_i32){-1,-1,5,5}, 1, true);
    check_exposure(grid, id, false);
    OK(celg_group_set_bounds(grid, mask, (celg_rect_i32){-1,-1,5,4}));
    check_exposure(grid, id, true);
    const celg_chunk_id row = place(grid, mask, (celg_rect_i32){-1,3,INT32_MAX,INT32_MAX});
    check_exposure(grid, id, false);
    OK(celg_chunk_set_interactive(grid, row, false));
    check_exposure(grid, id, true);
    OK(celg_chunk_set_interactive(grid, row, true));
    OK(celg_chunk_set_visible(grid, row, false));
    check_exposure(grid, id, true);
    OK(celg_chunk_set_visible(grid, row, true));
    OK(celg_group_set_visible(grid, mask, false));
    check_exposure(grid, id, true);
    celg_grid_destroy(grid);
}

enum { COLS = 7, ROWS = 6, OBJECTS = 18 };

typedef struct object {
    celg_rect_i32 rect;
    int32_t layer;
    bool background;
    bool visible;
    bool interactive;
    celg_chunk_id id;
} object;

/* Spec 7.1/7.2 and 8.3, specialized to a stack of independent containers.
   Each is one opaque group or one loose chunk, so creation order alone
   resolves equal layers. No library query or internal key is used here. */
static void reference_exposure(const object *scene, bool later, bool *exposed)
{
    for (int32_t y = 0; y < ROWS; ++y) {
        for (int32_t x = 0; x < COLS; ++x) {
            int winner = -1;
            for (int i = 0; i < OBJECTS; ++i) {
                const object o = scene[i];
                const celg_rect_i32 b = o.rect;
                if (!o.visible || !o.interactive || x < b.x || y < b.y ||
                    x >= b.x + b.w || y >= b.y + b.h) {
                    continue;
                }
                if (winner < 0 || o.layer > scene[winner].layer ||
                    (later && o.layer == scene[winner].layer)) {
                    winner = i;
                }
            }
            if (winner >= 0 && !scene[winner].background) {
                exposed[winner] = true;
            }
        }
    }
}

static int32_t draw(uint32_t *state, uint32_t range)
{
    *state = *state * 1664525u + 1013904223u;
    return (int32_t)((*state >> 8) % range);
}

static void test_random_exposure(void)
{
    uint32_t state = 0xCE110001u;
    celg_grid *grid = make_grid(COLS, ROWS);
    for (int round = 0; round < 300; ++round) {
        object scene[OBJECTS] = {0};
        celg_grid_clear(grid);
        for (int i = 0; i < OBJECTS; ++i) {
            object *o = &scene[i];
            o->rect.x = draw(&state, COLS + 6) - 3;
            o->rect.y = draw(&state, ROWS + 6) - 3;
            o->rect.w = draw(&state, 8) + 1;
            o->rect.h = draw(&state, 8) + 1;
            o->visible = draw(&state, 8) != 0;
            o->background = draw(&state, 4) == 0;
            o->interactive = o->background || draw(&state, 8) != 0;
            if (o->background) {
                o->layer = draw(&state, 3) - 1;
                const celg_group_id g = group_at(grid, o->rect, o->layer, true);
                OK(celg_group_set_visible(grid, g, o->visible));
            } else {
                o->id = place(grid, CELG_GROUP_NONE, o->rect);
                OK(celg_chunk_set_visible(grid, o->id, o->visible));
                OK(celg_chunk_set_interactive(grid, o->id, o->interactive));
            }
        }
        for (int later = 0; later < 2; ++later) {
            bool exposed[OBJECTS] = {false};
            reference_exposure(scene, later != 0, exposed);
            OK(celg_grid_set_overlap_policy(grid, later ? CELG_OVERLAP_LATER_WINS
                                                        : CELG_OVERLAP_EARLIER_WINS));
            for (int i = 0; i < OBJECTS; ++i) {
                if (!scene[i].background && scene[i].visible && scene[i].interactive) {
                    check_exposure(grid, scene[i].id, exposed[i]);
                }
            }
        }
    }
    celg_grid_destroy(grid);
}

/* Evaluate the independent regression checks before returning failure, so
   CTest reports every discrepancy even with the fail-fast test harness. */
static bool test_pixel_extent(void)
{
    celg_grid *grid = make_grid(1, 1);
    OK(celg_grid_resize(grid, 1, 1, 3, 3));
    const celg_chunk_desc cd = celg_chunk_desc_default();
    celg_chunk_id id;
    celg_chunk_info info;
    /* Exact integer division has remainder 1. */
    OK(celg_chunk_create_from_pixels(grid, &cd, 33554428.0f, 33554428.0f, &id));
    OK(celg_chunk_get_info(grid, id, &info));
    celg_grid_destroy(grid);
    if (info.cell_rect.w != 11184810 || info.cell_rect.h != 11184810) {
        fprintf(stderr, "%s: expected 11184810 x 11184810, got %ld x %ld\n", __func__,
                (long)info.cell_rect.w, (long)info.cell_rect.h);
        return false;
    }
    return true;
}

static bool test_fractional_edge(void)
{
    celg_grid *grid = make_grid(3, 3);
    OK(celg_grid_resize(grid, 3, 3, 1.1f, 1.1f));
    celg_grid_metrics m;
    OK(celg_grid_get_metrics(grid, &m));
    const float p = nextafterf(m.total_width_px, 0);
    CELG_CHECK((double)p < 3.0 * (double)m.cell_w);
    const celg_chunk_id id = place(grid, CELG_GROUP_NONE, (celg_rect_i32){2,2,1,1});
    celg_cell_pos cell;
    celg_hit_result hit;
    const celg_status status = celg_pixel_to_cell(grid, p, p, &cell);
    OK(celg_hit_test_pixel(grid, p, p, &hit));
    celg_grid_destroy(grid);
    if (status != CELG_OK || cell.x != 2 || cell.y != 2 ||
        hit.kind != CELG_HIT_CHUNK || !celg_chunk_id_eq(hit.chunk, id)) {
        fprintf(stderr, "%s: %.9g is inside (2,2), got status %d, hit %d\n",
                __func__, (double)p, (int)status, (int)hit.kind);
        return false;
    }
    return true;
}

static bool test_order_rollover(void)
{
    celg_grid *grid = make_grid(1, 1);
    const celg_rect_i32 unit = {0,0,1,1};
    const celg_chunk_id id = place(grid, CELG_GROUP_NONE, unit);
    const celg_group_id group = group_at(grid, unit, 0, true);
    grid->next_seq = UINT64_MAX;
    OK(celg_group_bring_to_front(grid, group));
    OK(celg_chunk_bring_to_front(grid, id));
    celg_hit_result hit;
    OK(celg_hit_test_cell(grid, 0, 0, &hit));
    celg_group_info g;
    celg_chunk_info c;
    OK(celg_group_get_info(grid, group, &g));
    OK(celg_chunk_get_info(grid, id, &c));
    celg_grid_destroy(grid);
    if (c.order_seq <= g.order_seq || !celg_chunk_id_eq(hit.chunk, id)) {
        fprintf(stderr, "%s: latest chunk should precede the opaque group, got hit %d\n",
                __func__, (int)hit.kind);
        return false;
    }
    return true;
}

/* Probe the capacity proposed for the last growth, without allocating a
   multi-hundred-GiB array. Reject it before touching any slot. */
static void *probe_growth(void *ptr, size_t old_size, size_t new_size, void *ctx)
{
    CELG_CHECK(ptr != NULL && new_size > old_size);
    *(size_t *)ctx = new_size;
    return NULL;
}

static bool test_slot_limit(void)
{
    size_t request = 0;
    const celg_allocator allocator = {.realloc = probe_growth, .user_ctx = &request};
    uint32_t capacity = UINT32_MAX / 2u + 1u;
    celg_group_slot dummy = {0};
    CELG_CHECK(celg_internal_grow(&allocator, &dummy, &capacity, sizeof dummy) == NULL);
    CELG_CHECK_EQ(capacity, UINT32_MAX / 2u + 1u);
    /* Invariant for the current one-based, inclusive uint32_t scans:
       one past the largest issued index must be representable. */
    if (request / sizeof dummy == UINT32_MAX) {
        fprintf(stderr, "%s: growth permits UINT32_MAX slots, scan successor wraps to 0\n",
                __func__);
        return false;
    }
    return true;
}

int main(void)
{
    test_arguments();
    test_slot_order_and_rollover();
    test_allocation_failures();
    test_memory_cycles();
    test_impossible_sizes();
    test_float_limits();
    test_stacks();
    test_navigation();
    test_occlusion_unions();
    test_random_exposure();

    const bool extent = test_pixel_extent();
    const bool edge = test_fractional_edge();
    const bool order = test_order_rollover();
    const bool limit = test_slot_limit();
    return extent && edge && order && limit ? EXIT_SUCCESS : EXIT_FAILURE;
}
