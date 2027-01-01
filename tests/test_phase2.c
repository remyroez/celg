/* Phase 2 contract tests. Private access is limited to rollback, capacity
   and forcing a sequence tie. The reference layout uses only its own inputs. */
#include "celg_internal.h"
#include "test_allocator.h"
#include "test_harness.h"

#include <float.h>
#include <math.h>
#include <string.h>

#define OK(expr) CELG_CHECK_EQ((expr), CELG_OK)
#define INVALID(expr) CELG_CHECK_EQ((expr), CELG_ERR_INVALID_ARG)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static celg_grid *make_grid(tracker *t)
{
    celg_grid_config cfg = t ? tracked_config(t) : celg_grid_config_default();
    celg_grid *grid;
    cfg.cols = 9;
    cfg.rows = 7;
    cfg.cell_w = 2;
    cfg.cell_h = 3;
    OK(celg_grid_create(&cfg, &grid));
    return grid;
}

static celg_group_id add_group(celg_grid *grid, celg_rect_i32 bounds)
{
    celg_group_desc gd = celg_group_desc_default();
    celg_group_id id;
    gd.bounds = bounds;
    OK(celg_group_create(grid, &gd, &id));
    return id;
}

static bool same_rect(celg_rect_i32 a, celg_rect_i32 b)
{
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static void check_cursor(celg_cursor c, celg_cursor before)
{
    CELG_CHECK(c.origin.x == before.origin.x && c.origin.y == before.origin.y);
    CELG_CHECK(c.pos.x == before.pos.x && c.pos.y == before.pos.y);
    CELG_CHECK(c.line_height == before.line_height);
    CELG_CHECK(c.current_line_height == before.current_line_height);
    CELG_CHECK(same_rect(c.bounds, before.bounds));
    CELG_CHECK(c.wrap_mode == before.wrap_mode && c.advance_mode == before.advance_mode);
}

static void check_pixels(celg_rect_f32 p, celg_rect_i32 r, float w, float h)
{
    CELG_CHECK(p.x == (float)r.x * w && p.y == (float)r.y * h);
    CELG_CHECK(p.w == (float)r.w * w && p.h == (float)r.h * h);
}

static void test_span_validation(void)
{
    celg_grid *g = make_grid(NULL);
    celg_chunk_desc d = celg_chunk_desc_default();
    celg_span s[] = {
        {.cell_rect = {1, 1, 2, 1}},
        {.cell_rect = {INT32_MAX, INT32_MAX, 1, 1}}
    };
    celg_chunk_id id = {1, 1};
    INVALID(celg_chunk_create_spans(NULL, &d, s, 1, &id));
    CELG_CHECK(celg_chunk_id_eq(id, CELG_CHUNK_NONE));
    INVALID(celg_chunk_create_spans(g, NULL, s, 1, &id));
    INVALID(celg_chunk_create_spans(g, &d, NULL, 1, &id));
    INVALID(celg_chunk_create_spans(g, &d, s, 0, &id));
    /* A one-past pointer is valid to pass, never valid to dereference. */
    CELG_CHECK_EQ(celg_chunk_create_spans(g, &d, s + COUNT(s), SIZE_MAX / sizeof *s + 1, &id),
                  CELG_ERR_OUT_OF_MEMORY);
    const celg_rect_i32 bad[] = {{0,0,0,1}, {0,0,1,0}, {0,0,-1,1}, {0,0,1,-1}};
    for (size_t i = 0; i < COUNT(bad); ++i) {
        celg_span pair[] = {s[0], {.cell_rect = bad[i]}};
        INVALID(celg_chunk_create_spans(g, &d, pair, 2, &id));
    }
    d.user_data_size = 1;
    INVALID(celg_chunk_create_spans(g, &d, s, 2, &id));
    d.user_data_size = 0;
    d.group = add_group(g, d.cell_rect);
    OK(celg_group_destroy(g, d.group));
    CELG_CHECK_EQ(celg_chunk_create_spans(g, &d, s, 2, &id), CELG_ERR_INVALID_HANDLE);
    d.group = CELG_GROUP_NONE;
    d.cell_rect = (celg_rect_i32){0}; /* Ignored. Both endpoints exceed INT32_MAX. */
    OK(celg_chunk_create_spans(g, &d, s, 2, &id));
    celg_chunk_info info;
    OK(celg_chunk_get_info(g, id, &info));
    CELG_CHECK(same_rect(info.cell_rect, (celg_rect_i32){1,1,INT32_MAX,INT32_MAX}));
    s[0].cell_rect.x = 0;
    CELG_CHECK_EQ(celg_chunk_create_spans(g, &d, s, 2, &id), CELG_ERR_OUT_OF_BOUNDS);
    CELG_CHECK(celg_chunk_id_eq(id, CELG_CHUNK_NONE));
    s[0].cell_rect = (celg_rect_i32){1, 0, 1, 1};
    CELG_CHECK_EQ(celg_chunk_create_spans(g, &d, s, 2, NULL), CELG_ERR_OUT_OF_BOUNDS);
    CELG_CHECK_EQ(celg_grid_chunk_count(g), 1);
    OK(celg_chunk_create_spans(g, &d, s, 1, NULL));
    CELG_CHECK_EQ(celg_grid_chunk_count(g), 2);
    celg_grid_destroy(g);
}

static void test_span_lifetime(void)
{
    tracker t = {0};
    celg_grid *g = make_grid(&t);
    celg_chunk_desc d = celg_chunk_desc_default();
    d.group = add_group(g, (celg_rect_i32){0});
    celg_chunk_id id;
    OK(celg_chunk_create(g, &d, &id));
    OK(celg_chunk_destroy(g, id));
    const size_t base = t.bytes;
    const celg_span input[] = {
        {{3,5,3,1}, {NAN,1,2,3}, 9, 7},
        {{-2,2,1,2}, {1,2,3,4}, 16, 1},
        {{2,-1,5,5}, {5,6,7,8}, 17, 3}
    };
    const celg_rect_i32 box = {-2,-1,9,7};
    d.user_data = "data";
    d.user_data_size = 5;
    OK(celg_chunk_create_spans(g, &d, input, COUNT(input), &id));
    CELG_CHECK(t.live == 5 && t.bytes == base + sizeof input + 5);
    for (int pass = 0; pass < 2; ++pass) {
        const float w = pass ? 0.5f : 2.0f;
        const float h = pass ? 4.5f : 3.0f;
        if (pass) {
            OK(celg_grid_resize(g, 2, 1, w, h));
        }
        celg_chunk_info info;
        celg_span out[COUNT(input)];
        size_t n;
        OK(celg_chunk_get_info(g, id, &info));
        CELG_CHECK(info.span_count == COUNT(input) && same_rect(info.cell_rect, box));
        check_pixels(info.pixel_rect, box, w, h);
        OK(celg_chunk_get_spans(g, id, out, COUNT(out), &n));
        CELG_CHECK_EQ(n, COUNT(input));
        for (size_t i = 0; i < n; ++i) {
            CELG_CHECK(same_rect(out[i].cell_rect, input[i].cell_rect));
            check_pixels(out[i].pixel_rect, input[i].cell_rect, w, h);
            CELG_CHECK_EQ(out[i].elem_offset, input[i].elem_offset);
            CELG_CHECK_EQ(out[i].elem_length, input[i].elem_length);
        }
    }
    const size_t calls = t.calls;
    OK(celg_chunk_set_cell_rect(g, id, box));
    CELG_CHECK(t.bytes == base + 5 && t.calls == calls);
    celg_span one;
    size_t n;
    OK(celg_chunk_get_spans(g, id, &one, 1, &n));
    CELG_CHECK(n == 1 && one.elem_offset == 9 && one.elem_length == 7);
    CELG_CHECK(same_rect(one.cell_rect, box));
    check_pixels(one.pixel_rect, box, 0.5f, 4.5f);
    OK(celg_chunk_destroy(g, id));
    for (int pass = 0; pass < 4; ++pass) {
        CELG_CHECK(t.live == 3 && t.bytes == base);
        OK(celg_chunk_create_spans(g, &d, input, COUNT(input), &id));
        CELG_CHECK(t.live == 5 && t.bytes == base + sizeof input + 5);
        switch (pass) {
        case 0: OK(celg_chunk_destroy(g, id)); break;
        case 1: OK(celg_group_clear_chunks(g, d.group)); break;
        case 2: celg_grid_clear(g); d.group = CELG_GROUP_NONE; break;
        default: celg_grid_destroy(g); break;
        }
        if (pass < 3) {
            CELG_CHECK(!celg_chunk_is_valid(g, id));
        }
    }
    CELG_CHECK(t.bytes == 0 && t.live == 0);
}

static void put(celg_grid *g, celg_cursor *c, const celg_chunk_desc *d, celg_rect_i32 r)
{
    celg_chunk_id id;
    celg_chunk_info info;
    OK(celg_cursor_put_cells(g, c, d, r.w, r.h, &id));
    OK(celg_chunk_get_info(g, id, &info));
    CELG_CHECK(same_rect(info.cell_rect, r));
    CELG_CHECK(c->pos.x == (int64_t)r.x + r.w && c->pos.y == r.y);
}

static void test_cursor_modes(void)
{
    celg_grid *g = make_grid(NULL);
    celg_chunk_desc d = celg_chunk_desc_default();
    const celg_rect_i32 bounds = {-1,2,5,1};
    d.group = add_group(g, bounds);
    celg_cursor c, original;
    OK(celg_cursor_init_in_group(g, d.group, 1, &original));
    INVALID(celg_group_set_wrap_mode(NULL, d.group, CELG_WRAP_CELL));
    OK(celg_group_set_wrap_mode(g, d.group, CELG_WRAP_CELL));
    INVALID(celg_group_set_wrap_mode(g, d.group, (celg_wrap_mode)3));
    INVALID(celg_cursor_init_in_group(NULL, d.group, 1, &c));
    INVALID(celg_cursor_init_in_group(g, d.group, 1, NULL));
    INVALID(celg_cursor_init_in_group(g, d.group, 0, &c));
    INVALID(celg_cursor_init_in_group(g, d.group, -1, &c));
    OK(celg_cursor_init_in_group(g, d.group, 1, &c));
    CELG_CHECK(c.wrap_mode == CELG_WRAP_CELL && original.wrap_mode == CELG_WRAP_NONE);
    CELG_CHECK(c.origin.x == -1 && c.origin.y == 2 && same_rect(c.bounds, bounds));
    CELG_CHECK(c.advance_mode == CELG_LINE_ADVANCE_MAX_HEIGHT);
    OK(celg_group_set_wrap_mode(g, d.group, CELG_WRAP_NONE));
    INVALID(celg_cursor_set_bounds(NULL, bounds));
    INVALID(celg_cursor_set_wrap_mode(NULL, CELG_WRAP_CELL));
    INVALID(celg_cursor_set_line_advance_mode(NULL, CELG_LINE_ADVANCE_FIXED));
    INVALID(celg_cursor_set_wrap_mode(&c, (celg_wrap_mode)9));
    INVALID(celg_cursor_set_line_advance_mode(&c, (celg_line_advance_mode)9));
    for (int fixed = 0; fixed <= 1; ++fixed) {
        celg_cursor row = c;
        const int32_t y = fixed ? 3 : 5;
        OK(celg_cursor_set_line_advance_mode(&row, fixed ? CELG_LINE_ADVANCE_FIXED
                                                        : CELG_LINE_ADVANCE_MAX_HEIGHT));
        OK(celg_cursor_set_bounds(&row, (celg_rect_i32){90,90,0,0}));
        put(g, &row, &d, (celg_rect_i32){-1,2,1,1});
        put(g, &row, &d, (celg_rect_i32){0,2,2,2});
        put(g, &row, &d, (celg_rect_i32){2,2,1,3});
        CELG_CHECK(row.current_line_height == 3 && row.line_height == 1);
        celg_cursor manual = row;
        OK(celg_cursor_newline(&manual));
        CELG_CHECK(manual.pos.x == -1 && manual.pos.y == y && manual.current_line_height == 0);
        put(g, &row, &d, (celg_rect_i32){-1,y,2,1});
        put(g, &row, &d, (celg_rect_i32){1,y,3,1});
        put(g, &row, &d, (celg_rect_i32){-1,y+1,8,1});
        put(g, &row, &d, (celg_rect_i32){-1,y+2,1,1});
        OK(celg_cursor_newline(&row));
        put(g, &row, &d, (celg_rect_i32){-1,y+3,8,1});
    }
    OK(celg_group_destroy(g, d.group));
    CELG_CHECK_EQ(celg_group_set_wrap_mode(g, d.group, CELG_WRAP_CELL), CELG_ERR_INVALID_HANDLE);
    CELG_CHECK_EQ(celg_cursor_init_in_group(g, d.group, 1, &c), CELG_ERR_INVALID_HANDLE);
    OK(celg_cursor_init_in_group(g, CELG_GROUP_NONE, 1, &c));
    CELG_CHECK(c.wrap_mode == CELG_WRAP_NONE && same_rect(c.bounds, (celg_rect_i32){0,0,9,7}));
    d.group = CELG_GROUP_NONE;
    celg_chunk_id id;
    for (int axis = 0; axis < 2; ++axis) {
        OK(celg_cursor_init(&c, axis ? 0 : INT32_MAX, INT32_MAX, 1));
        if (axis) {
            OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
            c.pos.x = 9;
        }
        const celg_cursor before = c;
        CELG_CHECK_EQ(celg_cursor_newline(&c), CELG_ERR_OUT_OF_BOUNDS);
        check_cursor(c, before);
        CELG_CHECK_EQ(celg_cursor_put_cells(g, &c, &d, 1, 1, &id), CELG_ERR_OUT_OF_BOUNDS);
        check_cursor(c, before);
        CELG_CHECK_EQ(celg_grid_chunk_count(g), 0);
    }
    celg_grid_destroy(g);
}

/* The callback observes the original cursor and descriptor on every retry.
   Each row specifies the exact arguments and the reply for one invocation. */
typedef struct reply {
    size_t offset, remaining;
    float available, width, height;
    size_t used;
    celg_status status;
} reply;

typedef struct script {
    const reply *rows;
    size_t count, calls;
    const celg_chunk_desc *desc;
    const celg_cursor *cursor;
    celg_cursor original;
} script;

static celg_status measure(const void *data, size_t size, size_t off, size_t remaining,
                           float available, celg_measure_result *out, void *ctx)
{
    script *s = ctx;
    CELG_CHECK(s->calls < s->count);
    const reply r = s->rows[s->calls++];
    check_cursor(*s->cursor, s->original);
    CELG_CHECK(data == s->desc->user_data && size == s->desc->user_data_size);
    if (size) {
        CELG_CHECK(size == 5 && memcmp(data, "abcd", 5) == 0);
    }
    CELG_CHECK(off == r.offset && remaining == r.remaining && available == r.available);
    CELG_CHECK(out->width_px == 0 && out->height_px == 0 &&
               out->advance_x_px == 0 && out->elem_count == 0);
    *out = (celg_measure_result){r.width, r.height, NAN, r.used};
    return r.status;
}

static void run_measure(celg_grid *g, celg_cursor *c, const celg_chunk_desc *d,
                        const reply *rows, size_t count, celg_status expected, celg_chunk_id *id)
{
    script s = {rows, count, 0, d, c, *c};
    const tracker *t = g->allocator.user_ctx;
    const size_t bytes = t ? t->bytes : 0;
    const size_t chunks = celg_grid_chunk_count(g);
    const uint64_t seq = g->next_seq;
    const uint32_t used = g->chunk_used, free_head = g->chunk_free, capacity = g->chunk_capacity;
    if (id) {
        *id = (celg_chunk_id){99,99};
    }
    CELG_CHECK_EQ(celg_cursor_put_measured(g, c, d, measure, &s, id), expected);
    CELG_CHECK_EQ(s.calls, count);
    if (expected == CELG_OK) {
        CELG_CHECK_EQ(celg_grid_chunk_count(g), chunks + 1);
        CELG_CHECK(!id || celg_chunk_is_valid(g, *id));
    } else {
        CELG_CHECK(!id || celg_chunk_id_eq(*id, CELG_CHUNK_NONE));
        check_cursor(*c, s.original);
        CELG_CHECK(celg_grid_chunk_count(g) == chunks && g->next_seq == seq);
        CELG_CHECK(g->chunk_used == used && g->chunk_free == free_head && g->chunk_capacity == capacity);
        CELG_CHECK(!t || t->bytes == bytes);
    }
}

static void test_measurement(void)
{
    celg_grid *g = make_grid(NULL);
    celg_cursor c;
    celg_chunk_desc d = celg_chunk_desc_default();
    celg_chunk_id id;
    d.group = add_group(g, (celg_rect_i32){1,2,4,1});
    d.cell_rect = (celg_rect_i32){0};
    d.elem_offset = 1;
    d.elem_length = 3;
    char payload[] = "abcd";
    d.user_data = payload;
    d.user_data_size = sizeof payload;
    OK(celg_cursor_init(&c, 1, 2, 1));
    OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    put(g, &c, &d, (celg_rect_i32){1,2,2,3});
    const reply mixed[] = {
        {1,3,4,4,0,1,CELG_OK}, {2,2,8,5,6,1,CELG_OK}, {3,1,8,0,7,1,CELG_OK}
    };
    run_measure(g, &c, &d, mixed, COUNT(mixed), CELG_OK, &id);
    const celg_rect_i32 expected[] = {{3,2,2,1}, {1,5,3,2}, {1,7,1,3}};
    celg_span spans[3];
    size_t n;
    OK(celg_chunk_get_spans(g, id, spans, 3, &n));
    CELG_CHECK_EQ(n, 3);
    for (size_t i = 0; i < n; ++i) {
        CELG_CHECK(same_rect(spans[i].cell_rect, expected[i]));
        CELG_CHECK(spans[i].elem_offset == i + 1 && spans[i].elem_length == 1);
    }
    CELG_CHECK(c.pos.x == 2 && c.pos.y == 7 && c.current_line_height == 3);
    payload[0] = '!';
    const void *copy = celg_chunk_user_data(g, id, &n);
    CELG_CHECK(copy && copy != payload && n == sizeof payload && memcmp(copy, "abcd", n) == 0);
    d = celg_chunk_desc_default();
    d.elem_length = 1;
    for (int wrap = 0; wrap < 2; ++wrap) {
        OK(celg_cursor_init(&c, 2, 0, 1));
        OK(celg_cursor_set_wrap_mode(&c, wrap ? CELG_WRAP_CELL : CELG_WRAP_NONE));
        const reply retry[] = {
            {0,1,wrap ? 2.0f : INFINITY,0,0,0,CELG_OK},
            {0,1,wrap ? 14.0f : INFINITY,4,2,1,CELG_OK}
        };
        reply zero = retry[1];
        zero.used = 0;
        run_measure(g, &c, &d, &zero, 1, CELG_ERR_OUT_OF_BOUNDS, &id);
        put(g, &c, &d, (celg_rect_i32){2,0,6,2});
        run_measure(g, &c, &d, retry, 2, CELG_OK, NULL);
        CELG_CHECK(c.pos.x == 4 && c.pos.y == 2 && c.current_line_height == 1);
    }
    const reply wide[] = {{0,1,10,16,6,1,CELG_OK}, {0,1,14,16,6,1,CELG_OK}};
    run_measure(g, &c, &d, wide, 2, CELG_OK, &id);
    CELG_CHECK(c.pos.x == 10 && c.pos.y == 3);
    run_measure(g, &c, &d, &wide[1], 1, CELG_OK, &id);
    CELG_CHECK(c.pos.x == 10 && c.pos.y == 5);

    /* 3 * 1.1f rounds upward. The rounded offer must still fit mid-row. */
    celg_grid_clear(g);
    OK(celg_grid_resize(g, 4, 2, 1.1f, 1));
    OK(celg_cursor_init(&c, 0, 0, 1));
    OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    c.pos.x = 1;
    const float offer = 3.0f * 1.1f;
    CELG_CHECK((double)offer > 3.0 * (double)1.1f);
    const reply fill = {0,1,offer,offer,1,1,CELG_OK};
    run_measure(g, &c, &d, &fill, 1, CELG_OK, &id);
    OK(celg_chunk_get_spans(g, id, spans, 1, NULL));
    CELG_CHECK(c.pos.x == 4 && c.pos.y == 0 && spans[0].cell_rect.w == 3);

    celg_grid_clear(g);
    OK(celg_grid_resize(g, 4, 2, FLT_MAX, 1));
    OK(celg_cursor_init(&c, 0, 0, 1));
    OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    const reply capped = {0,1,FLT_MAX,FLT_MAX,1,1,CELG_OK};
    run_measure(g, &c, &d, &capped, 1, CELG_OK, &id);
    CELG_CHECK_EQ(c.pos.x, 1);
    OK(celg_grid_resize(g, INT32_MAX, 2, 1, 1));
    OK(celg_cursor_init(&c, INT32_MIN, 0, 1));
    OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    d.elem_offset = SIZE_MAX - 1;
    const reply huge = {SIZE_MAX-1,1,(float)UINT32_MAX,1,1,1,CELG_OK};
    run_measure(g, &c, &d, &huge, 1, CELG_OK, &id);
    CELG_CHECK_EQ(c.pos.x, INT32_MIN + 1);
    celg_grid_destroy(g);
}

static void test_measure_errors(void)
{
    tracker t = {0};
    celg_grid *g = make_grid(&t);
    celg_cursor c;
    celg_chunk_desc d = celg_chunk_desc_default();
    celg_chunk_id id;
    OK(celg_cursor_init(&c, 0, 0, 1));
    d.elem_length = 2;
    const celg_cursor initial = c;
    INVALID(celg_cursor_put_measured(NULL, &c, &d, measure, NULL, &id));
    INVALID(celg_cursor_put_measured(g, NULL, &d, measure, NULL, &id));
    INVALID(celg_cursor_put_measured(g, &c, NULL, measure, NULL, &id));
    INVALID(celg_cursor_put_measured(g, &c, &d, NULL, NULL, &id));
    check_cursor(c, initial);
    const celg_rect_i32 bad[] = {{0,0,0,2}, {0,0,1,0}, {0,0,-1,2}, {0,0,1,-1}};
    for (size_t i = 0; i < COUNT(bad) + 2; ++i) {
        celg_cursor broken = c;
        if (i < COUNT(bad)) {
            INVALID(celg_cursor_set_bounds(&c, bad[i]));
            check_cursor(c, initial);
            broken.bounds = bad[i];
        } else if (i == COUNT(bad)) {
            broken.wrap_mode = (celg_wrap_mode)7;
        } else {
            broken.advance_mode = (celg_line_advance_mode)7;
        }
        const celg_cursor before = broken;
        INVALID(celg_cursor_put_cells(g, &broken, &d, 1, 1, &id));
        check_cursor(broken, before);
        run_measure(g, &broken, &d, NULL, 0, CELG_ERR_INVALID_ARG, &id);
    }
    d.elem_length = 0;
    run_measure(g, &c, &d, NULL, 0, CELG_ERR_INVALID_ARG, &id);
    d.elem_length = 2;
    d.elem_offset = SIZE_MAX - 1;
    run_measure(g, &c, &d, NULL, 0, CELG_ERR_INVALID_ARG, &id);
    d.elem_offset = 0;
    d.user_data_size = 1;
    run_measure(g, &c, &d, NULL, 0, CELG_ERR_INVALID_ARG, &id);
    d.user_data_size = 0;
    d.group = (celg_group_id){1,1};
    run_measure(g, &c, &d, NULL, 0, CELG_ERR_INVALID_HANDLE, &id);
    d.group = CELG_GROUP_NONE;
    OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    OK(celg_cursor_set_bounds(&c, (celg_rect_i32){-5,0,5,1}));
    run_measure(g, &c, &d, NULL, 0, CELG_ERR_OUT_OF_BOUNDS, &id);
    OK(celg_cursor_set_bounds(&c, (celg_rect_i32){0}));
    const reply errors[] = {
        {1,1,18,NAN,1,1,CELG_OK}, {1,1,18,1,NAN,1,CELG_OK},
        {1,1,18,INFINITY,1,1,CELG_OK}, {1,1,18,1,INFINITY,1,CELG_OK},
        {1,1,18,-1,1,1,CELG_OK}, {1,1,18,1,-1,1,CELG_OK},
        {1,1,18,1,1,2,CELG_OK}, {1,1,18,NAN,NAN,0,CELG_ERR_UNSUPPORTED}
    };
    reply rows[] = {{0,2,18,2,4,1,CELG_OK}, {0}};
    for (size_t i = 0; i < COUNT(errors); ++i) {
        rows[1] = errors[i];
        run_measure(g, &c, &d, rows, 2, errors[i].status == CELG_OK
                    ? CELG_ERR_INVALID_ARG : errors[i].status, &id);
    }
    rows[1] = (reply){1,1,18,FLT_MAX,0,1,CELG_OK};
    run_measure(g, &c, &d, rows, 2, CELG_ERR_OUT_OF_BOUNDS, &id);
    rows[1] = (reply){1,1,18,0,FLT_MAX,1,CELG_OK};
    run_measure(g, &c, &d, rows, 2, CELG_ERR_OUT_OF_BOUNDS, &id);
    c.pos.y = INT32_MAX - 1;
    run_measure(g, &c, &d, rows, 1, CELG_ERR_OUT_OF_BOUNDS, &id);
    /* Two representable positions but the resulting box is too tall. */
    c.pos.y = 0;
    c.line_height = INT32_MAX;
    rows[1] = (reply){1,1,18,2,1,1,CELG_OK};
    run_measure(g, &c, &d, rows, 2, CELG_ERR_OUT_OF_BOUNDS, &id);
    OK(celg_cursor_init(&c, INT32_MAX - 1, 0, 1));
    rows[0].available = rows[1].available = INFINITY;
    run_measure(g, &c, &d, rows, 2, CELG_ERR_OUT_OF_BOUNDS, &id);
    CELG_CHECK(t.live == 1 && celg_grid_chunk_count(g) == 0);
    celg_grid_destroy(g);
    CELG_CHECK(t.live == 0 && t.bytes == 0);
}

/* Collect independent contract failures so all allocation sites still run. */
static bool test_single_span_allocations(void)
{
    tracker t = {0};
    celg_grid *g = make_grid(&t);
    celg_chunk_desc d = celg_chunk_desc_default();
    celg_chunk_id id;
    celg_cursor c;
    const celg_span span = {.cell_rect = {1,1,1,1}};
    OK(celg_chunk_create(g, &d, &id));
    OK(celg_chunk_destroy(g, id)); /* Reserve the slot array first. */
    const size_t calls = t.calls;
    const size_t bytes = t.bytes;
    OK(celg_chunk_create(g, &d, NULL));
    CELG_CHECK_EQ(t.calls, calls);
    OK(celg_chunk_create_spans(g, &d, &span, 1, NULL));
    CELG_CHECK_EQ(t.calls, calls);
    OK(celg_cursor_init(&c, 0, 0, 1));
    d.elem_length = 1;
    const reply single = {0,1,INFINITY,1,1,1,CELG_OK};
    run_measure(g, &c, &d, &single, 1, CELG_OK, &id);
    CELG_CHECK_EQ(t.bytes, bytes);
    const bool passed = t.calls == calls;
    if (!passed) {
        fprintf(stderr, "%s: expected 0 measured allocations, got %zu (last %zu bytes)\n",
                __func__, t.calls - calls, t.last_size);
    }
    celg_grid_destroy(g);
    CELG_CHECK(t.live == 0 && t.bytes == 0);
    return passed;
}

static bool test_maximum_offer(void)
{
    celg_grid *g = make_grid(NULL);
    OK(celg_grid_resize(g, INT32_MAX, 1, 1, 1));
    celg_cursor c;
    OK(celg_cursor_init(&c, 0, 0, 1));
    OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    celg_chunk_desc d = celg_chunk_desc_default();
    d.elem_length = 1;
    /* The exact offer INT32_MAX rounds up to 2^31 in binary32. */
    const float offer = (float)INT32_MAX;
    const reply fill = {0,1,offer,offer,1,1,CELG_OK};
    script s = {&fill, 1, 0, &d, &c, c};
    celg_chunk_id id;
    const celg_status status = celg_cursor_put_measured(g, &c, &d, measure, &s, &id);
    CELG_CHECK_EQ(s.calls, 1);
    if (status == CELG_OK) {
        celg_chunk_info info;
        OK(celg_chunk_get_info(g, id, &info));
        CELG_CHECK(info.cell_rect.w == INT32_MAX && c.pos.x == INT32_MAX && c.pos.y == 0);
    } else {
        check_cursor(c, s.original);
        CELG_CHECK(celg_chunk_id_eq(id, CELG_CHUNK_NONE) && celg_grid_chunk_count(g) == 0);
        fprintf(stderr, "%s: expected clamp to INT32_MAX, got status %d\n", __func__, (int)status);
    }
    celg_grid_destroy(g);
    return status == CELG_OK;
}

enum { RUN_LENGTH = 40 };

static size_t allocation_run(bool measured, bool full, size_t fail, bool *passed)
{
    tracker t = {0};
    celg_grid *g = make_grid(&t);
    celg_chunk_desc d = celg_chunk_desc_default();
    d.group = add_group(g, (celg_rect_i32){0,0,1,7});
    d.user_data = "abcd";
    d.user_data_size = 5;
    d.elem_length = RUN_LENGTH;
    celg_span spans[RUN_LENGTH];
    reply rows[RUN_LENGTH];
    for (size_t i = 0; i < RUN_LENGTH; ++i) {
        spans[i] = (celg_span){{0,(int32_t)i,1,1}, {0.0f,0.0f,0.0f,0.0f}, i, 1};
        rows[i] = (reply){i,RUN_LENGTH-i,2,2,3,1,CELG_OK};
    }
    celg_chunk_id saved = CELG_CHUNK_NONE;
    if (full) {
        OK(celg_chunk_create_spans(g, &d, spans, 2, &saved));
        while (g->chunk_used < g->chunk_capacity) {
            OK(celg_chunk_create(g, &d, NULL));
        }
    }
    const void *old = celg_chunk_user_data(g, saved, NULL);
    const size_t chunks = celg_grid_chunk_count(g);
    const uint32_t capacity = g->chunk_capacity;
    const uint64_t seq = g->next_seq;
    const size_t bytes = t.bytes, calls = t.calls, live = t.live;
    celg_cursor c;
    OK(celg_cursor_init_in_group(g, d.group, 1, &c));
    OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
    script s = {rows, COUNT(rows), 0, &d, &c, c};
    celg_chunk_id id = {99,99};
    t.fail_at = fail ? calls + fail : 0;
    const celg_status status = measured
        ? celg_cursor_put_measured(g, &c, &d, measure, &s, &id)
        : celg_chunk_create_spans(g, &d, spans, COUNT(spans), &id);
    const size_t attempts = t.calls - calls;
    if (!fail) {
        OK(status);
        CELG_CHECK(attempts >= (measured ? 5u : 3u));
        CELG_CHECK_EQ(celg_group_chunk_count(g, d.group), chunks + 1);
        celg_span out[RUN_LENGTH];
        size_t n;
        OK(celg_chunk_get_spans(g, id, out, COUNT(out), &n));
        CELG_CHECK_EQ(n, COUNT(spans));
        for (size_t i = 0; i < n; ++i) {
            CELG_CHECK(same_rect(out[i].cell_rect, spans[i].cell_rect));
            CELG_CHECK(out[i].elem_offset == i && out[i].elem_length == 1);
        }
        if (measured) {
            CELG_CHECK(s.calls == RUN_LENGTH && c.pos.x == 1 && c.pos.y == RUN_LENGTH - 1);
        }
    } else {
        CELG_CHECK_EQ(status, CELG_ERR_OUT_OF_MEMORY);
        CELG_CHECK_EQ(attempts, fail);
        check_cursor(c, s.original);
        CELG_CHECK(celg_chunk_id_eq(id, CELG_CHUNK_NONE));
        CELG_CHECK_EQ(celg_grid_chunk_count(g), chunks);
        CELG_CHECK_EQ(celg_group_chunk_count(g, d.group), chunks);
        CELG_CHECK(g->next_seq == seq && g->chunk_used == chunks && g->chunk_free == 0);
        if (t.bytes != bytes || t.live != live || g->chunk_capacity != capacity) {
            fprintf(stderr, "%s: %s k=%zu: capacity %lu -> %lu, bytes %zu -> %zu\n",
                    __func__, measured ? "put_measured" : "create_spans", fail,
                    (unsigned long)capacity, (unsigned long)g->chunk_capacity, bytes, t.bytes);
            *passed = false;
        }
    }
    if (full) {
        celg_span out[2];
        size_t n;
        OK(celg_chunk_get_spans(g, saved, out, 2, &n));
        CELG_CHECK(n == 2 && same_rect(out[1].cell_rect, spans[1].cell_rect));
        CELG_CHECK(old && celg_chunk_user_data(g, saved, NULL) == old && memcmp(old, "abcd", 5) == 0);
    }
    celg_grid_destroy(g);
    CELG_CHECK(t.live == 0 && t.bytes == 0);
    return attempts;
}

static bool test_allocation_rollback(void)
{
    bool passed = true;
    for (int measured = 0; measured <= 1; ++measured) {
        for (int full = 0; full <= 1; ++full) {
            const size_t total = allocation_run(measured != 0, full != 0, 0, &passed);
            for (size_t k = 1; k <= total; ++k) {
                (void)allocation_run(measured != 0, full != 0, k, &passed);
            }
        }
    }
    return passed;
}

/* Independent model for small scenes. Two opaque groups precede all chunks
   in creation order. Group 0 stands for ungrouped chunks. */
enum { COLS = 9, ROWS = 7, OBJECTS = 10, PARTS = 3, MAX_HITS = OBJECTS * PARTS + 2 };

typedef struct object {
    celg_chunk_id id;
    celg_span spans[PARTS];
    int owner;
    bool enabled, exposed;
} object;

typedef struct scene {
    celg_group_id groups[3];
    celg_group_desc desc[3];
    object items[OBJECTS];
    int top[ROWS][COLS];
    int sign;
} scene;

typedef struct entry {
    int layer, container, kind, sequence, part;
    int item, owner;
} entry;

/* Signed priorities put the highest-priority entry first for both policies.
   Sequence and span indices are small here and order_seq is unique. */
static int compare_hits(const void *lhs, const void *rhs)
{
    const entry *a = lhs, *b = rhs;
    if (a->layer != b->layer) return b->layer - a->layer;
    if (a->container != b->container) return b->container - a->container;
    if (a->kind != b->kind) return b->kind - a->kind;
    if (a->sequence != b->sequence) return b->sequence - a->sequence;
    return b->part - a->part;
}

static bool inside(celg_rect_i32 r, int x, int y)
{
    return x >= r.x && x - r.x < r.w && y >= r.y && y - r.y < r.h;
}

static void check_cell(const celg_grid *g, scene *s, int x, int y)
{
    entry stack[MAX_HITS];
    size_t n = 0;
    const int sign = s->sign;
    for (int i = 1; i <= 2; ++i) {
        const celg_group_desc d = s->desc[i];
        if (d.visible && d.opaque && inside(d.bounds, x, y)) {
            stack[n++] = (entry){d.layer,sign*i,0,0,0,-1,i};
        }
    }
    for (int i = 0; i < OBJECTS; ++i) {
        const object *o = &s->items[i];
        const int owner = o->owner;
        if (!o->enabled) continue;
        for (int j = 0; j < PARTS; ++j) {
            if (inside(o->spans[j].cell_rect, x, y)) {
                stack[n++] = (entry){s->desc[owner].layer, sign*(owner ? owner : i+3),
                                     1, sign*i, sign*j, i, owner};
            }
        }
    }
    qsort(stack, n, sizeof *stack, compare_hits);
    s->top[y][x] = n ? stack[0].item : -1;
    if (s->top[y][x] >= 0) s->items[s->top[y][x]].exposed = true;

    celg_hit_result hits[MAX_HITS], hit;
    size_t total;
    OK(celg_hit_test_cell_all(g, x, y, hits, MAX_HITS, &total));
    CELG_CHECK_EQ(total, n);
    for (size_t k = 0; k < n; ++k) {
        const entry e = stack[k];
        const size_t j = (size_t)(e.part * sign);
        const object *o = e.item < 0 ? NULL : &s->items[e.item];
        CELG_CHECK_EQ(hits[k].kind, o ? CELG_HIT_CHUNK : CELG_HIT_GROUP_BACKGROUND);
        CELG_CHECK(celg_group_id_eq(hits[k].group, s->groups[e.owner]));
        CELG_CHECK(celg_chunk_id_eq(hits[k].chunk, o ? o->id : CELG_CHUNK_NONE));
        CELG_CHECK_EQ(hits[k].span_index, j);
        CELG_CHECK_EQ(hits[k].elem_offset, o ? o->spans[j].elem_offset : 0);
        CELG_CHECK_EQ(hits[k].elem_length, o ? o->spans[j].elem_length : 0);
    }
    OK(celg_hit_test_cell(g, x, y, &hit));
    CELG_CHECK_EQ(hit.kind, n ? hits[0].kind : CELG_HIT_EMPTY_CELL);
    CELG_CHECK_EQ(hit.span_index, n ? hits[0].span_index : 0);
    CELG_CHECK(celg_chunk_id_eq(hit.chunk, n ? hits[0].chunk : CELG_CHUNK_NONE));
    celg_nav_result step;
    OK(celg_nav_step_cell(g, (celg_cell_pos){x-1,y}, CELG_DIR_E, NULL, &step));
    CELG_CHECK(step.found && !step.wrapped && step.hit == hit.kind);
    CELG_CHECK(step.cell.x == x && step.cell.y == y && step.span_index == hit.span_index);
    CELG_CHECK(celg_chunk_id_eq(step.chunk, hit.chunk) && celg_group_id_eq(step.group, hit.group));
}

static bool only_one(const celg_grid *g, celg_chunk_id id, void *ctx)
{
    (void)g;
    return celg_chunk_id_eq(id, *(const celg_chunk_id *)ctx);
}

static void check_exposure(const celg_grid *g, object *o)
{
    celg_nav_options opt = celg_nav_options_default();
    opt.filter = only_one;
    opt.filter_ctx = &o->id;
    celg_nav_result r;
    /* West of every generated span, so all have positive projection. */
    OK(celg_nav_move_from_cell(g, (celg_cell_pos){-10,0}, CELG_DIR_E, &opt, &r));
    CELG_CHECK_EQ(r.found, o->exposed);
    if (r.found) CELG_CHECK(celg_chunk_id_eq(r.chunk, o->id));
    opt.respect_occlusion = false;
    OK(celg_nav_move_from_cell(g, (celg_cell_pos){-10,0}, CELG_DIR_E, &opt, &r));
    CELG_CHECK_EQ(r.found, o->enabled);
}

/* Literal span-pair search for scope ALL. Iterate spans in descending index
   order so a tied lower index must actually displace the previous winner.
   Small coordinates keep the exact integer scores far below INT64_MAX. */
static celg_nav_result reference_move(const scene *s, int from, celg_cell_pos cell,
                                      int direction, celg_nav_options opt)
{
    const int dx[] = {0,1,1,1,0,-1,-1,-1};
    const int dy[] = {-1,-1,0,1,1,1,0,-1};
    const int x = dx[direction], y = dy[direction];
    const int excluded = from < 0 ? s->top[cell.y][cell.x] : from;
    celg_nav_result result = {0};
    int winner = -1, tier = 2;
    int64_t score = INT64_MAX;
    for (int pass = 0; pass <= (int)opt.wrap && !result.found; ++pass) {
        for (int k = 0; k < (from < 0 ? 1 : PARTS); ++k) {
            const celg_rect_i32 a = from < 0 ? (celg_rect_i32){cell.x,cell.y,1,1}
                                             : s->items[from].spans[k].cell_rect;
            for (int i = 0; i < OBJECTS; ++i) {
                const object *o = &s->items[i];
                if (i == excluded || !o->enabled || (opt.respect_occlusion && !o->exposed)) {
                    continue;
                }
                for (int j = PARTS - 1; j >= 0; --j) {
                    const celg_rect_i32 b = o->spans[j].cell_rect;
                    const int64_t u = 2 * (b.x - a.x + pass*x*COLS) + b.w - a.w;
                    const int64_t v = 2 * (b.y - a.y + pass*y*ROWS) + b.h - a.h;
                    const int64_t along = u*x + v*y;
                    if (along <= 0) continue;
                    const int64_t across = u*y - v*x;
                    const int64_t cost = along*along + 4*across*across;
                    /* Overlap iff center distance < sum of half extents. */
                    const bool cone = x == 0 ? llabs(u) < a.w + b.w :
                                      y == 0 ? llabs(v) < a.h + b.h : u*x > 0 && v*y > 0;
                    const int level = cone ? 0 : 1;
                    const bool tie = i == winner ? (size_t)j < result.span_index
                                                 : s->sign * (i - winner) > 0;
                    if (level < tier || (level == tier && (cost < score || (cost == score && tie)))) {
                        winner = i;
                        tier = level;
                        score = cost;
                        result = (celg_nav_result){true, pass != 0, {b.x,b.y}, CELG_HIT_CHUNK,
                                                   s->groups[o->owner], o->id, (size_t)j};
                    }
                }
            }
        }
    }
    return result;
}

static int draw(uint32_t *rng, uint32_t n)
{
    *rng = 1664525u * *rng + 1013904223u;
    return (int)((*rng >> 8) % n);
}

static celg_rect_i32 random_rect(uint32_t *rng)
{
    celg_rect_i32 r;
    r.x = draw(rng, COLS + 4) - 2;
    r.y = draw(rng, ROWS + 4) - 2;
    r.w = draw(rng, 5) + 1;
    r.h = draw(rng, 4) + 1;
    return r;
}

static void test_reference(void)
{
    uint32_t rng = 0xCE112002u;
    celg_grid *g = make_grid(NULL);
    for (int round = 0; round < 100; ++round) {
        scene s = {0};
        celg_grid_clear(g);
        s.desc[0] = celg_group_desc_default();
        for (int i = 1; i <= 2; ++i) {
            celg_group_desc *d = &s.desc[i];
            *d = celg_group_desc_default();
            d->bounds = random_rect(&rng);
            d->layer = draw(&rng, 3) - 1;
            d->opaque = true;
            d->visible = i == 1 || draw(&rng, 4) != 0;
            OK(celg_group_create(g, d, &s.groups[i]));
        }
        for (int i = 0; i < OBJECTS; ++i) {
            object *o = &s.items[i];
            celg_chunk_desc d = celg_chunk_desc_default();
            o->owner = draw(&rng, 3);
            d.group = s.groups[o->owner];
            d.visible = draw(&rng, 8) != 0;
            d.interactive = draw(&rng, 8) != 0;
            o->enabled = d.visible && d.interactive && s.desc[o->owner].visible;
            for (size_t j = 0; j < PARTS; ++j) {
                o->spans[j] = (celg_span){random_rect(&rng), {0.0f,0.0f,0.0f,0.0f}, 7*j+1, j+2};
            }
            OK(celg_chunk_create_spans(g, &d, o->spans, PARTS, &o->id));
        }
        for (int earlier = 0; earlier <= 1; ++earlier) {
            s.sign = earlier ? -1 : 1;
            OK(celg_grid_set_overlap_policy(g, earlier ? CELG_OVERLAP_EARLIER_WINS
                                                       : CELG_OVERLAP_LATER_WINS));
            for (int i = 0; i < OBJECTS; ++i) s.items[i].exposed = false;
            for (int y = 0; y < ROWS; ++y) {
                for (int x = 0; x < COLS; ++x) check_cell(g, &s, x, y);
            }
            for (int i = 0; i < OBJECTS; ++i) check_exposure(g, &s.items[i]);
            celg_cell_pos cell;
            cell.x = draw(&rng, COLS);
            cell.y = draw(&rng, ROWS);
            for (int flags = 0; flags < 4; ++flags) {
                celg_nav_options opt = celg_nav_options_default();
                opt.wrap = (flags & 1) != 0;
                opt.respect_occlusion = (flags & 2) != 0;
                for (int dir = 0; dir < 8; ++dir) {
                    for (int i = -1; i < OBJECTS; ++i) {
                        const celg_nav_result want = reference_move(&s, i, cell, dir, opt);
                        celg_nav_result got;
                        if (i < 0) {
                            OK(celg_nav_move_from_cell(g, cell, (celg_dir)dir, &opt, &got));
                        } else {
                            OK(celg_nav_move_chunk(g, s.items[i].id, (celg_dir)dir, &opt, &got));
                        }
                        if (got.found != want.found || got.wrapped != want.wrapped ||
                            got.hit != want.hit || !celg_chunk_id_eq(got.chunk, want.chunk) ||
                            !celg_group_id_eq(got.group, want.group) ||
                            got.cell.x != want.cell.x || got.cell.y != want.cell.y ||
                            got.span_index != want.span_index) {
                            fprintf(stderr, "round=%d earlier=%d flags=%d dir=%d from=%d\n",
                                    round, earlier, flags, dir, i);
                            CELG_CHECK(false);
                        }
                    }
                }
            }
        }
    }
    celg_grid_destroy(g);
}

static celg_chunk_id pair(celg_grid *g, celg_rect_i32 a, celg_rect_i32 b)
{
    const celg_chunk_desc d = celg_chunk_desc_default();
    const celg_span spans[] = {{.cell_rect = a}, {.cell_rect = b}};
    celg_chunk_id id;
    OK(celg_chunk_create_spans(g, &d, spans, 2, &id));
    return id;
}

static void test_navigation_edges(void)
{
    celg_grid *g = make_grid(NULL);
    celg_nav_result r;
    celg_nav_options opt = celg_nav_options_default();
    const celg_rect_i32 right = {8,4,1,1}, left = {0,4,1,1};
    const celg_chunk_id start = pair(g, right, left);
    const celg_chunk_id target = pair(g, (celg_rect_i32){2,4,2,2}, (celg_rect_i32){3,4,2,2});
    for (int earlier = 1; earlier >= 0; --earlier) {
        OK(celg_grid_set_overlap_policy(g, earlier ? CELG_OVERLAP_EARLIER_WINS
                                                   : CELG_OVERLAP_LATER_WINS));
        celg_hit_result all[2], top;
        size_t n;
        OK(celg_hit_test_cell_all(g, 3, 4, all, 2, &n));
        CELG_CHECK(n == 2 && celg_chunk_id_eq(all[0].chunk, target) &&
                   celg_chunk_id_eq(all[1].chunk, target));
        CELG_CHECK_EQ(all[0].span_index, earlier ? 0u : 1u);
        CELG_CHECK_EQ(all[1].span_index, earlier ? 1u : 0u);
        OK(celg_hit_test_cell(g, 3, 4, &top));
        CELG_CHECK(celg_chunk_id_eq(top.chunk, target) && top.span_index == all[0].span_index);
    }
    const celg_chunk_id cover = pair(g, (celg_rect_i32){2,4,2,2}, (celg_rect_i32){3,4,2,2});
    OK(celg_nav_move_from_cell(g, (celg_cell_pos){0,4}, CELG_DIR_E, NULL, &r));
    CELG_CHECK(celg_chunk_id_eq(r.chunk, cover));
    opt.filter = only_one;
    celg_chunk_id selected = target;
    opt.filter_ctx = &selected;
    OK(celg_nav_move_chunk(g, start, CELG_DIR_E, &opt, &r));
    CELG_CHECK(!r.found);
    OK(celg_chunk_set_cell_rect(g, cover, (celg_rect_i32){2,4,2,2}));
    /* Only span 1 is exposed. Span 0 still wins the geometric ranking. */
    OK(celg_nav_move_chunk(g, start, CELG_DIR_E, &opt, &r));
    CELG_CHECK(r.found && r.span_index == 0 && celg_chunk_id_eq(r.chunk, target));
    OK(celg_chunk_destroy(g, cover));
    OK(celg_chunk_destroy(g, target));
    OK(celg_nav_move_from_cell(g, (celg_cell_pos){0,4}, CELG_DIR_E, NULL, &r));
    CELG_CHECK(!r.found); /* Exclude both spans of start. */
    celg_grid_clear(g);

    const celg_chunk_id edge = pair(g, (celg_rect_i32){8,0,1,1}, right);
    const celg_chunk_id wrapped = pair(g, (celg_rect_i32){0,3,1,1}, (celg_rect_i32){6,4,1,1});
    opt = celg_nav_options_default();
    opt.wrap = true;
    OK(celg_nav_move_chunk(g, edge, CELG_DIR_E, &opt, &r));
    CELG_CHECK(r.found && r.wrapped && celg_chunk_id_eq(r.chunk, wrapped));
    CELG_CHECK(r.span_index == 1 && r.cell.x == 6 && r.cell.y == 4);
    celg_grid_clear(g);

    /* Two equal costs within each chunk. Force equal sequence numbers only
       after comparing both reachable policy outcomes. */
    const celg_rect_i32 a = {2,3,1,1}, b = {2,5,1,1};
    const celg_chunk_id first = pair(g, a, b);
    const celg_chunk_id second = pair(g, b, a);
    opt.respect_occlusion = false;
    for (int i = 0; i < 3; ++i) {
        OK(celg_grid_set_overlap_policy(g, i == 1 ? CELG_OVERLAP_EARLIER_WINS
                                                  : CELG_OVERLAP_LATER_WINS));
        if (i == 2) {
            g->chunks[second.index-1].order_seq = g->chunks[first.index-1].order_seq;
        }
        OK(celg_nav_move_from_cell(g, (celg_cell_pos){0,4}, CELG_DIR_E, &opt, &r));
        CELG_CHECK(celg_chunk_id_eq(r.chunk, i ? first : second) && r.span_index == 0);
    }
    celg_grid_clear(g);

    /* x = -1 beats x = 0 even though the latter score wraps to 0 in 64 bits.
       The second comparison differs only in the low word (2^64 + 4 vs 2^64). */
    const celg_rect_i32 far = {INT32_MIN,0,1,1};
    const celg_chunk_id west = pair(g, far, (celg_rect_i32){INT32_MIN,5,1,1});
    const celg_rect_i32 zero = {0,0,1,1};
    const celg_chunk_id near = pair(g, zero, (celg_rect_i32){-1,0,1,1});
    OK(celg_nav_move_chunk(g, west, CELG_DIR_E, &opt, &r));
    CELG_CHECK(celg_chunk_id_eq(r.chunk, near) && r.span_index == 1 && r.cell.x == -1);
    OK(celg_chunk_destroy(g, near));
    const celg_chunk_id exact = pair(g, (celg_rect_i32){0,0,1,2}, zero);
    OK(celg_nav_move_from_cell(g, (celg_cell_pos){INT32_MIN,0}, CELG_DIR_E, &opt, &r));
    CELG_CHECK(celg_chunk_id_eq(r.chunk, exact) && r.span_index == 1 && r.cell.x == 0);
    celg_grid_destroy(g);
}

int main(void)
{
    test_span_validation();
    test_span_lifetime();
    test_cursor_modes();
    test_measurement();
    test_measure_errors();
    test_reference();
    test_navigation_edges();
    const bool single = test_single_span_allocations();
    const bool rollback = test_allocation_rollback();
    const bool maximum = test_maximum_offer();
    return single && rollback && maximum ? EXIT_SUCCESS : EXIT_FAILURE;
}
