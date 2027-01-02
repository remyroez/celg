/* Phase 3 contracts. White-box access for transactional rollback and ordering
   laws only. The differential oracle uses the scene inputs and public IDs. */
#include "celg_internal.h"
#include "test_harness.h"
#include "test_allocator.h"
#include "test_stack.h"

#include <float.h>
#include <math.h>
#include <string.h>

#define OK(expr) CELG_CHECK_INT((expr), CELG_OK)
#define INVALID(expr) CELG_CHECK_EQ((expr), CELG_ERR_INVALID_ARG)
#define OUTSIDE(expr) CELG_CHECK_EQ((expr), CELG_ERR_OUT_OF_BOUNDS)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

enum { COLS = 8, ROWS = 6 };
static const float heights[] = {13.3f, 1.1f, 17.6f, 19.2f, 16.0f, 18.75f};
static const celg_rect_f32 unlimited = {0};

static celg_grid *make_grid(tracker *t, float w, float h)
{
    celg_grid_config cfg = t ? tracked_config(t) : celg_grid_config_default();
    cfg.cols = COLS;
    cfg.rows = ROWS;
    cfg.cell_w = w;
    cfg.cell_h = h;
    celg_grid *g;
    OK(celg_grid_create(&cfg, &g));
    return g;
}

static celg_group_id group_at(celg_grid *g, int32_t layer)
{
    celg_group_desc d = celg_group_desc_default();
    celg_group_id id;
    d.layer = layer;
    OK(celg_group_create(g, &d, &id));
    return id;
}

static celg_chunk_info info_of(const celg_grid *g, celg_chunk_id id)
{
    celg_chunk_info info;
    OK(celg_chunk_get_info(g, id, &info));
    return info;
}

static bool same_cells(celg_rect_i32 a, celg_rect_i32 b)
{
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static bool same_pixels(celg_rect_f32 a, celg_rect_f32 b)
{
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static void check_span(celg_span got, celg_span want)
{
    CELG_CHECK(same_cells(got.cell_rect, want.cell_rect));
    CELG_CHECK(same_pixels(got.pixel_rect, want.pixel_rect));
    CELG_CHECK(got.elem_offset == want.elem_offset && got.elem_length == want.elem_length);
}

static void check_single(const celg_grid *g, celg_chunk_id id, celg_layout_mode mode,
                         celg_span expected)
{
    celg_chunk_info info = info_of(g, id);
    CELG_CHECK(info.layout_mode == mode && info.span_count == 1);
    CELG_CHECK(same_cells(info.cell_rect, expected.cell_rect));
    CELG_CHECK(same_pixels(info.pixel_rect, expected.pixel_rect));
    celg_span actual;
    size_t total;
    OK(celg_chunk_get_spans(g, id, &actual, 1, &total));
    CELG_CHECK_EQ(total, 1);
    check_span(actual, expected);
}

static void check_cursor(celg_cursor a, celg_cursor b)
{
    CELG_CHECK(a.origin.x == b.origin.x && a.origin.y == b.origin.y);
    CELG_CHECK(a.pos.x == b.pos.x && a.pos.y == b.pos.y);
    CELG_CHECK(a.origin_px.x == b.origin_px.x && a.origin_px.y == b.origin_px.y);
    CELG_CHECK(a.pos_px.x == b.pos_px.x && a.pos_px.y == b.pos_px.y);
    CELG_CHECK(a.line_height == b.line_height && a.current_line_height == b.current_line_height);
    CELG_CHECK(a.current_line_height_px == b.current_line_height_px);
    CELG_CHECK(a.cell_w == b.cell_w && a.cell_h == b.cell_h);
    CELG_CHECK(a.layout_mode == b.layout_mode && a.advance_mode == b.advance_mode);
    CELG_CHECK(a.wrap_mode == b.wrap_mode && same_cells(a.bounds, b.bounds));
    CELG_CHECK(same_pixels(a.bounds_px, b.bounds_px));
}

/* Check both containment and minimality, without dividing by the cell size. */
static void check_axis(int32_t start, int32_t count, double size, double p, double length)
{
    const double end = (double)start + count;
    CELG_CHECK(count >= 1 && start * size <= p && p < (start + 1.0) * size);
    CELG_CHECK(end * size >= p + length);
    CELG_CHECK(count == 1 || (end - 1) * size < p + length);
}

static void test_conversion(void)
{
    celg_grid *g = make_grid(NULL, 4, 2);
    celg_rect_i32 cells;
    INVALID(celg_pixel_rect_to_cells(NULL, unlimited, &cells));
    INVALID(celg_pixel_rect_to_cells(g, unlimited, NULL));
    const float bad[] = {NAN, INFINITY, -INFINITY, -1};
    for (size_t i = 0; i < COUNT(bad); ++i) {
        const float b = bad[i];
        if (!isfinite(b)) {
            INVALID(celg_pixel_rect_to_cells(g, (celg_rect_f32){b,0,1,1}, &cells));
            INVALID(celg_pixel_rect_to_cells(g, (celg_rect_f32){0,b,1,1}, &cells));
        }
        INVALID(celg_pixel_rect_to_cells(g, (celg_rect_f32){0,0,b,1}, &cells));
        INVALID(celg_pixel_rect_to_cells(g, (celg_rect_f32){0,0,1,b}, &cells));
    }
    const celg_span examples[] = {
        {.cell_rect = {1,2,2,1}, .pixel_rect = {4,4,8,2}},
        {.cell_rect = {-2,-2,2,2}, .pixel_rect = {-4.25f,-3,4.25f,3}},
        {.cell_rect = {-1,-1,2,3}, .pixel_rect = {-0.5f,-1,1.25f,3.25f}},
        {.cell_rect = {1,0,1,2}, .pixel_rect = {4,0.5f,0,2}},
        {.cell_rect = {0,-1,2,1}, .pixel_rect = {1,-2,4,0}},
        {.cell_rect = {1,1,1,1}, .pixel_rect = {4,2,FLT_MIN,FLT_MIN}}
    };
    CELG_CHECK(4.0 + (double)FLT_MIN == 4.0);
    for (size_t i = 0; i < COUNT(examples); ++i) {
        OK(celg_pixel_rect_to_cells(g, examples[i].pixel_rect, &cells));
        CELG_CHECK(same_cells(cells, examples[i].cell_rect));
    }
    for (size_t i = 0; i < COUNT(heights); ++i) {
        const float h = heights[i];
        OK(celg_grid_resize(g, COLS, ROWS, h, h));
        for (int row = -64; row <= 64; ++row) {
            const float p = (float)row * h;
            const float points[] = {nextafterf(p, -INFINITY), p, nextafterf(p, INFINITY)};
            const float sizes[] = {0, FLT_MIN, nextafterf(h, 0), h, nextafterf(h, INFINITY), 5*h};
            for (size_t j = 0; j < COUNT(points); ++j) {
                for (size_t k = 0; k < COUNT(sizes); ++k) {
                    celg_rect_f32 r = {points[j], -points[j], sizes[k], sizes[k]};
                    OK(celg_pixel_rect_to_cells(g, r, &cells));
                    check_axis(cells.x, cells.w, h, r.x, r.w);
                    check_axis(cells.y, cells.h, h, r.y, r.h);
                }
            }
        }
    }
    OK(celg_grid_resize(g, 1, 1, 1, 1));
    const float limit = 0x1p31f, below = nextafterf(-limit, -INFINITY);
    const float last = nextafterf(limit, 0);
    OK(celg_pixel_rect_to_cells(g, (celg_rect_f32){-limit,last,0,256}, &cells));
    CELG_CHECK(same_cells(cells, (celg_rect_i32){INT32_MIN,(int32_t)last,1,256}));
    /* A fractional start adds one cell near the upper limit. */
    OK(celg_pixel_rect_to_cells(g, (celg_rect_f32){0.5f,0.5f,last,last}, &cells));
    CELG_CHECK_EQ(cells.w, (int32_t)last + 1);
    const celg_rect_f32 overflow[] = {
        {limit,0,0,0}, {below,0,0,0}, {0,limit,0,0}, {0,below,0,0},
        {0,0,limit,1}, {0,0,1,limit}, {-limit,-limit,limit,limit}
    };
    for (size_t i = 0; i < COUNT(overflow); ++i) {
        OUTSIDE(celg_pixel_rect_to_cells(g, overflow[i], &cells));
    }
    celg_grid_destroy(g);
}

static void test_pixel_chunks(void)
{
    tracker t = {0};
    celg_grid *g = make_grid(&t, 1, 1);
    celg_chunk_desc d = celg_chunk_desc_default();
    d.cell_rect = (celg_rect_i32){0}; /* Ignored for pixel placement. */
    d.elem_offset = 9;
    d.elem_length = 2;
    celg_chunk_id id = {7,8};
    celg_span parts[] = {
        {{0,0,0,0}, {3.25f,-0.5f,2.5f,1}, 7,4},
        {{0,0,0,0}, {-1.25f,2,1,3.5f}, 11,3}
    };
    INVALID(celg_chunk_create_pixel_spans(NULL, &d, parts, 2, &id));
    CELG_CHECK(celg_chunk_id_eq(id, CELG_CHUNK_NONE));
    INVALID(celg_chunk_create_pixel_spans(g, NULL, parts, 2, &id));
    INVALID(celg_chunk_create_pixel_spans(g, &d, NULL, 2, &id));
    INVALID(celg_chunk_create_pixel_spans(g, &d, parts, 0, &id));
    /* A one-past pointer must never be dereferenced, even to validate span 0. */
    CELG_CHECK_EQ(celg_chunk_create_pixel_spans(g, &d, parts + COUNT(parts),
                  SIZE_MAX / sizeof *parts + 1, &id), CELG_ERR_OUT_OF_MEMORY);
    celg_span pair[] = {parts[0], {.pixel_rect = {0,0,NAN,1}}};
    INVALID(celg_chunk_create_pixel_spans(g, &d, pair, 2, NULL));
    INVALID(celg_chunk_create_pixel_rect(g, &d, (celg_rect_f32){0,0,1,-1}, &id));
    pair[0].pixel_rect = (celg_rect_f32){-0x1p31f,-0x1p31f,0,0};
    pair[1].pixel_rect = (celg_rect_f32){-2,-2,1,1};
    OK(celg_chunk_create_pixel_spans(g, &d, pair, 2, &id));
    CELG_CHECK(same_cells(info_of(g,id).cell_rect,
                          (celg_rect_i32){INT32_MIN,INT32_MIN,INT32_MAX,INT32_MAX}));
    OK(celg_chunk_destroy(g, id));
    pair[1].pixel_rect.x = -1;
    OUTSIDE(celg_chunk_create_pixel_spans(g, &d, pair, 2, &id));
    CELG_CHECK(celg_chunk_id_eq(id, CELG_CHUNK_NONE));
    pair[1].pixel_rect = (celg_rect_f32){-2,-1,1,1};
    OUTSIDE(celg_chunk_create_pixel_spans(g, &d, pair, 2, NULL));
    CELG_CHECK_EQ(celg_grid_chunk_count(g), 0);

    const size_t base = t.bytes, calls = t.calls;
    OK(celg_chunk_create_pixel_rect(g, &d, parts[0].pixel_rect, &id));
    check_single(g, id, CELG_LAYOUT_PIXEL_CONTINUOUS,
                 (celg_span){{3,-1,3,2}, parts[0].pixel_rect, 9,2});
    OK(celg_chunk_create_pixel_spans(g, &d, parts, 1, NULL));
    const celg_rect_f32 tiny = {4,8,FLT_MIN,FLT_MIN};
    OK(celg_chunk_create_pixel_rect(g, &d, tiny, &id));
    check_single(g, id, CELG_LAYOUT_PIXEL_CONTINUOUS, (celg_span){{4,8,1,1},tiny,9,2});
    CELG_CHECK(t.calls == calls && t.bytes == base);
    OK(celg_chunk_create_pixel_spans(g, &d, parts, 2, &id));
    CELG_CHECK_EQ(t.bytes, base + sizeof parts);
    INVALID(celg_chunk_set_pixel_rect(g, id, (celg_rect_f32){INFINITY,0,1,1}));
    OUTSIDE(celg_chunk_set_pixel_rect(g, id, (celg_rect_f32){0,0,FLT_MAX,1}));
    celg_chunk_info info = info_of(g, id);
    CELG_CHECK(info.span_count == 2 && info.layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS);
    CELG_CHECK(same_cells(info.cell_rect, (celg_rect_i32){-2,-1,8,7}));
    CELG_CHECK(same_pixels(info.pixel_rect, (celg_rect_f32){-1.25f,-0.5f,7,6}));
    celg_span out[2];
    OK(celg_chunk_get_spans(g, id, out, 2, NULL));
    parts[0].cell_rect = (celg_rect_i32){3,-1,3,2};
    parts[1].cell_rect = (celg_rect_i32){-2,2,2,4};
    check_span(out[0], parts[0]);
    check_span(out[1], parts[1]);
    OK(celg_chunk_set_cell_rect(g, id, (celg_rect_i32){1,2,3,4}));
    check_single(g, id, CELG_LAYOUT_CELL_SNAP, (celg_span){{1,2,3,4},{1,2,3,4},7,4});
    CELG_CHECK_EQ(t.bytes, base);
    OK(celg_chunk_create_spans(g, &d, parts, 2, &id));
    CELG_CHECK_EQ(t.bytes, base + sizeof parts);
    OK(celg_chunk_set_pixel_rect(g, id, parts[1].pixel_rect));
    check_single(g, id, CELG_LAYOUT_PIXEL_CONTINUOUS,
                 (celg_span){parts[1].cell_rect, parts[1].pixel_rect, 7,4});
    CELG_CHECK(t.bytes == base && t.calls == calls + 2);
    OK(celg_chunk_destroy(g, id));
    CELG_CHECK_EQ(celg_chunk_set_pixel_rect(g, id, unlimited), CELG_ERR_INVALID_HANDLE);
    CELG_CHECK_EQ(celg_chunk_set_z_order(g, id, 0), CELG_ERR_INVALID_HANDLE);
    celg_grid_destroy(g);
    CELG_CHECK(t.bytes == 0 && t.live == 0);
}

static void test_resize(void)
{
    celg_grid *g = make_grid(NULL, 8, 8);
    celg_chunk_desc d = celg_chunk_desc_default();
    d.group = group_at(g, 2);
    d.cell_rect = (celg_rect_i32){1,2,3,4};
    d.user_data = "abc";
    d.user_data_size = 4;
    celg_chunk_id snap, pixel, far;
    const celg_span input[] = {
        {{0,0,0,0},{3.25f,2,2,3},1,2}, {{0,0,0,0},{8,16,4,8},3,1}
    };
    OK(celg_chunk_create(g, &d, &snap));
    OK(celg_chunk_create_pixel_spans(g, &d, input, 2, &pixel));
    OK(celg_grid_resize(g, 5, 9, 4, 2));
    check_single(g, snap, CELG_LAYOUT_CELL_SNAP, (celg_span){{1,2,3,4},{4,4,12,8},0,0});
    const celg_chunk_info info = info_of(g, pixel);
    CELG_CHECK(info.layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS && info.span_count == 2);
    CELG_CHECK(same_pixels(info.pixel_rect, (celg_rect_f32){3.25f,2,8.75f,22}));
    CELG_CHECK(same_cells(info.cell_rect, (celg_rect_i32){0,1,3,11}));
    celg_span out[2];
    OK(celg_chunk_get_spans(g, pixel, out, 2, NULL));
    check_span(out[0], (celg_span){{0,1,2,2},input[0].pixel_rect,1,2});
    check_span(out[1], (celg_span){{2,8,1,4},input[1].pixel_rect,3,1});

    /* Only the last chunk overflows. First an individual coordinate, then
       the union of two individually representable spans. */
    for (int i = 0; i < 2; ++i) {
        const celg_span distant[] = {
            {.pixel_rect = {-0x1p30f,0,1,1}}, {.pixel_rect = {0x1p30f,0,1,1}}
        };
        if (i == 0) {
            OK(celg_chunk_create_pixel_rect(g, &d, (celg_rect_f32){0x1p31f,0,1,1}, &far));
        } else {
            OK(celg_chunk_create_pixel_spans(g, &d, distant, 2, &far));
        }
        celg_grid_metrics m;
        const celg_chunk_id ids[] = {snap, pixel, far};
        unsigned char slots[3 * sizeof(celg_chunk_slot)];
        memcpy(slots, g->chunks, sizeof slots);
        OUTSIDE(celg_grid_resize(g, 3, 4, 1, 1));
        OK(celg_grid_get_metrics(g, &m));
        CELG_CHECK(m.cols == 5 && m.rows == 9 && m.cell_w == 4 && m.cell_h == 2);
        CELG_CHECK(m.total_width_px == 20 && m.total_height_px == 18);
        CELG_CHECK_EQ(memcmp(slots, g->chunks, sizeof slots), 0);
        CELG_CHECK_EQ(celg_group_chunk_count(g, d.group), 3);
        for (size_t k = 0; k < COUNT(ids); ++k) {
            size_t bytes;
            const void *p = celg_chunk_user_data(g, ids[k], &bytes);
            CELG_CHECK(bytes == 4 && p && memcmp(p, "abc", 4) == 0);
        }
        celg_span after[2];
        OK(celg_chunk_get_spans(g, pixel, after, 2, NULL));
        check_span(after[0], out[0]);
        check_span(after[1], out[1]);
        if (i == 1) {
            OK(celg_chunk_get_spans(g, far, after, 2, NULL));
            for (int k = 0; k < 2; ++k) {
                const int32_t x = k ? 268435456 : -268435456;
                check_span(after[k], (celg_span){{x,0,1,1},distant[k].pixel_rect,0,0});
            }
        }
        OK(celg_chunk_destroy(g, far));
    }
    celg_grid_destroy(g);
}

static void test_cursor_setup(void)
{
    celg_grid *g = make_grid(NULL, 4, 8);
    celg_cursor c;
    const celg_vec2_f32 origin = {-0.25f, 9.5f};
    const celg_rect_f32 bounds = {-1,1,8,16};
    INVALID(celg_cursor_init_pixels(NULL, origin, bounds, 1, CELG_WRAP_NONE, &c));
    INVALID(celg_cursor_init_pixels(g, origin, bounds, 1, CELG_WRAP_NONE, NULL));
    INVALID(celg_cursor_init_pixels(g, origin, bounds, 0, CELG_WRAP_NONE, &c));
    INVALID(celg_cursor_init_pixels(g, origin, bounds, 1, (celg_wrap_mode)9, &c));
    INVALID(celg_cursor_init_pixels(g, (celg_vec2_f32){NAN,1}, bounds, 1, CELG_WRAP_NONE, &c));
    INVALID(celg_cursor_init_pixels(g, (celg_vec2_f32){1,INFINITY}, bounds, 1, CELG_WRAP_NONE, &c));
    OUTSIDE(celg_cursor_init_pixels(g, (celg_vec2_f32){FLT_MAX,1}, bounds, 1, CELG_WRAP_NONE, &c));
    OK(celg_cursor_init_pixels(g, origin, bounds, 2, CELG_WRAP_CELL, &c));
    CELG_CHECK(c.origin.x == -1 && c.pos.x == -1 && c.origin.y == 1 && c.pos.y == 1);
    CELG_CHECK(c.origin_px.x == origin.x && c.origin_px.y == origin.y);
    CELG_CHECK(c.pos_px.x == origin.x && c.pos_px.y == origin.y);
    CELG_CHECK(c.line_height == 2 && c.current_line_height_px == 0);
    CELG_CHECK(c.layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS && c.wrap_mode == CELG_WRAP_CELL);
    CELG_CHECK(c.advance_mode == CELG_LINE_ADVANCE_MAX_HEIGHT && same_pixels(c.bounds_px, bounds));
    INVALID(celg_cursor_set_bounds_px(NULL, bounds));
    const celg_rect_f32 bad[] = {
        {0,0,0,1}, {0,0,1,0}, {0,0,-1,1}, {0,0,1,-1},
        {NAN,0,0,0}, {0,INFINITY,1,1}, {0,0,INFINITY,2}, {0,0,1,NAN}
    };
    for (size_t i = 0; i < COUNT(bad); ++i) {
        celg_cursor tmp;
        INVALID(celg_cursor_init_pixels(g, origin, bad[i], 1, CELG_WRAP_CELL, &tmp));
        INVALID(celg_cursor_set_bounds_px(&c, bad[i]));
        CELG_CHECK(same_pixels(c.bounds_px, bounds));
    }
    OK(celg_cursor_set_bounds_px(&c, unlimited));
    CELG_CHECK(same_pixels(c.bounds_px, unlimited));
    INVALID(celg_cursor_set_layout_mode(NULL, CELG_LAYOUT_CELL_SNAP));
    INVALID(celg_cursor_set_layout_mode(&c, (celg_layout_mode)9));
    celg_chunk_id id;
    celg_chunk_desc d = celg_chunk_desc_default();
    OK(celg_cursor_set_bounds(&c, (celg_rect_i32){-1,0,1,4}));
    OK(celg_cursor_put_cells(g, &c, &d, 1, 3, &id));
    OK(celg_cursor_put_cells(g, &c, &d, 1, 1, &id));
    CELG_CHECK(c.pos.x == 0 && c.pos.y == 4 && c.pos_px.x == origin.x && c.pos_px.y == origin.y);
    CELG_CHECK_EQ(info_of(g,id).layout_mode, CELG_LAYOUT_CELL_SNAP);
    celg_cursor want = c;
    OK(celg_cursor_set_layout_mode(&c, CELG_LAYOUT_CELL_SNAP));
    want.layout_mode = CELG_LAYOUT_CELL_SNAP;
    check_cursor(c, want);
    OK(celg_cursor_set_layout_mode(&c, CELG_LAYOUT_PIXEL_CONTINUOUS));
    want.layout_mode = CELG_LAYOUT_PIXEL_CONTINUOUS;
    check_cursor(c, want);

    celg_group_desc gd = celg_group_desc_default();
    CELG_CHECK_EQ(gd.overlap_policy, CELG_GROUP_OVERLAP_INHERIT);
    gd.bounds = (celg_rect_i32){-2,3,4,5};
    gd.wrap_mode = CELG_WRAP_CELL;
    gd.layout_mode = CELG_LAYOUT_PIXEL_CONTINUOUS;
    gd.overlap_policy = (celg_group_overlap_policy)9;
    INVALID(celg_group_create(g, &gd, &d.group));
    gd.overlap_policy = CELG_GROUP_OVERLAP_EARLIER_WINS;
    OK(celg_group_create(g, &gd, &d.group));
    celg_group_info gi;
    OK(celg_group_get_info(g, d.group, &gi));
    CELG_CHECK_EQ(gi.overlap_policy, gd.overlap_policy);
    INVALID(celg_group_set_overlap_policy(g, d.group, (celg_group_overlap_policy)9));
    OK(celg_cursor_init_in_group(g, d.group, 1, &c));
    CELG_CHECK(c.layout_mode == gd.layout_mode && c.wrap_mode == gd.wrap_mode);
    CELG_CHECK(c.origin.x == -2 && c.origin.y == 3 && c.pos.x == -2 && c.pos.y == 3);
    CELG_CHECK(c.cell_w == 4 && c.cell_h == 8 && c.origin_px.x == -8 && c.origin_px.y == 24);
    CELG_CHECK(c.pos_px.x == -8 && c.pos_px.y == 24 && same_pixels(c.bounds_px, unlimited));
    CELG_CHECK(same_cells(c.bounds, gd.bounds));
    OK(celg_chunk_create_pixel_rect(g, &d, bounds, &id));
    OK(celg_group_set_layout_mode(g, d.group, CELG_LAYOUT_CELL_SNAP));
    CELG_CHECK_EQ(info_of(g,id).layout_mode, CELG_LAYOUT_PIXEL_CONTINUOUS);
    OK(celg_cursor_init_in_group(g, d.group, 1, &c));
    CELG_CHECK_EQ(c.layout_mode, CELG_LAYOUT_CELL_SNAP);
    OK(celg_group_destroy(g, d.group));
    CELG_CHECK_EQ(celg_group_set_overlap_policy(g, d.group, gd.overlap_policy), CELG_ERR_INVALID_HANDLE);
    CELG_CHECK_EQ(celg_group_set_layout_mode(g, d.group, gd.layout_mode), CELG_ERR_INVALID_HANDLE);
    celg_grid_destroy(g);
}

static void check_row(celg_cursor c, int32_t row)
{
    const double edge = (double)row * c.cell_h;
    CELG_CHECK(c.pos.y == row && (double)c.pos_px.y >= edge);
    CELG_CHECK((double)nextafterf(c.pos_px.y, -INFINITY) < edge);
    CELG_CHECK(c.pos_px.x == c.origin_px.x && c.current_line_height_px == 0);
}

static void test_newlines(void)
{
    celg_grid *g = make_grid(NULL, 1, 1);
    celg_cursor c;
    for (size_t i = 0; i < COUNT(heights); ++i) {
        const float h = heights[i];
        OK(celg_grid_resize(g, COLS, ROWS, 4, h));
        const celg_vec2_f32 start = {5, -32*h};
        OK(celg_cursor_init_pixels(g, start, unlimited, 1, CELG_WRAP_NONE, &c));
        OK(celg_cursor_set_line_advance_mode(&c, CELG_LINE_ADVANCE_CELL_ROW_SNAP));
        for (int row = -31; row <= 100; ++row) {
            c.current_line_height_px = h;
            OK(celg_cursor_newline(&c));
            check_row(c, row);
        }
        /* Start a quarter row below zero, then mix short and tall runs. */
        OK(celg_cursor_init_pixels(g, (celg_vec2_f32){5,h/4}, unlimited, 1, CELG_WRAP_NONE, &c));
        OK(celg_cursor_set_line_advance_mode(&c, CELG_LINE_ADVANCE_CELL_ROW_SNAP));
        OK(celg_cursor_newline(&c));
        check_row(c, 2);
        c.current_line_height_px = 2.5f*h;
        OK(celg_cursor_newline(&c));
        check_row(c, 5);
        c.current_line_height_px = h/2;
        OK(celg_cursor_newline(&c));
        check_row(c, 6);
        for (int fixed = 0; fixed <= 1; ++fixed) {
            OK(celg_cursor_init_pixels(g, start, unlimited, 2, CELG_WRAP_NONE, &c));
            if (fixed) OK(celg_cursor_set_line_advance_mode(&c, CELG_LINE_ADVANCE_FIXED));
            c.pos_px.x = 12;
            c.current_line_height_px = 3.5f*h;
            const double step = fixed ? 2.0*h : (double)c.current_line_height_px;
            const float expected = (float)((double)start.y + step);
            OK(celg_cursor_newline(&c));
            CELG_CHECK(c.pos_px.x == 5 && c.pos.x == 1 && c.pos_px.y == expected);
            CELG_CHECK(c.current_line_height_px == 0 && c.pos.y == floor((double)expected / h));
        }
    }
    OK(celg_grid_resize(g, 1, 1, 1, 1));
    const celg_line_advance_mode modes[] = {
        CELG_LINE_ADVANCE_MAX_HEIGHT, CELG_LINE_ADVANCE_FIXED, CELG_LINE_ADVANCE_CELL_ROW_SNAP
    };
    for (size_t i = 0; i < COUNT(modes); ++i) {
        const celg_vec2_f32 p = {1, 0x1p30f};
        OK(celg_cursor_init_pixels(g, p, unlimited, INT32_MAX, CELG_WRAP_NONE, &c));
        OK(celg_cursor_set_line_advance_mode(&c, modes[i]));
        c.pos_px.x = 9;
        c.current_line_height_px = 2;
        const celg_cursor before = c;
        OUTSIDE(celg_cursor_newline(&c));
        check_cursor(c, before);
    }
    OK(celg_cursor_init(&c, 2, 3, 1));
    OK(celg_cursor_set_line_advance_mode(&c, CELG_LINE_ADVANCE_CELL_ROW_SNAP));
    c.current_line_height = 5;
    OK(celg_cursor_newline(&c));
    CELG_CHECK(c.pos.y == 8 && c.current_line_height == 0);
    OK(celg_cursor_set_layout_mode(&c, CELG_LAYOUT_PIXEL_CONTINUOUS));
    INVALID(celg_cursor_newline(&c)); /* Cell dimensions are still unset. */
    celg_grid_destroy(g);
}

/* A fixed-size run, optionally declining the first offer. */
typedef struct measurement {
    celg_measure_result result;
    bool retry;
    size_t calls;
    float first, last;
    size_t abort_at;
} measurement;

static celg_status measure(const void *data, size_t size, size_t offset, size_t remaining,
                           float available, celg_measure_result *out, void *ctx)
{
    measurement *m = ctx;
    (void)data;
    (void)size;
    (void)offset;
    CELG_CHECK(remaining > 0 && out->width_px == 0 && out->height_px == 0);
    CELG_CHECK(out->advance_x_px == 0 && out->elem_count == 0);
    if (!m->calls) m->first = available;
    m->last = available;
    ++m->calls;
    if (m->calls == m->abort_at) return CELG_ERR_UNSUPPORTED;
    if (!m->retry || m->calls > 1) *out = m->result;
    return CELG_OK;
}

static void reject_measurement(celg_grid *g, celg_cursor *c, const celg_chunk_desc *d,
                               measurement m, celg_status expected, size_t calls)
{
    const celg_cursor before = *c;
    const size_t count = celg_grid_chunk_count(g);
    const uint64_t seq = g->next_seq;
    celg_chunk_id id = {7,8};
    CELG_CHECK_EQ(celg_cursor_put_measured(g, c, d, measure, &m, &id), expected);
    CELG_CHECK_EQ(m.calls, calls);
    CELG_CHECK(celg_chunk_id_eq(id, CELG_CHUNK_NONE));
    check_cursor(*c, before);
    CELG_CHECK(celg_grid_chunk_count(g) == count && g->next_seq == seq);
}

static void test_measurement(void)
{
    tracker t = {0};
    celg_grid *g = make_grid(&t, 4, 4);
    celg_cursor c;
    celg_chunk_desc d = celg_chunk_desc_default();
    d.elem_length = 1;
    celg_chunk_id id;
    OK(celg_chunk_create(g, &d, &id));
    OK(celg_chunk_destroy(g, id));
    const size_t calls = t.calls;
    const celg_rect_f32 b = {1,0,10,8};
    OK(celg_cursor_init_pixels(g, (celg_vec2_f32){1,0}, b, 1, CELG_WRAP_CELL, &c));
    measurement m = {.result = {6,7.5f,0,1}};
    OK(celg_cursor_put_measured(g, &c, &d, measure, &m, NULL));
    CELG_CHECK(m.first == 10 && c.pos_px.x == 7 && c.pos.x == 1);
    m = (measurement){.result = {4,3,6,1}};
    OK(celg_cursor_put_measured(g, &c, &d, measure, &m, &id));
    CELG_CHECK(m.calls == 1 && m.first == 4 && c.pos_px.x == 13 && c.pos_px.y == 0);
    CELG_CHECK(c.pos.x == 3 && c.current_line_height_px == 7.5f);
    check_single(g, id, CELG_LAYOUT_PIXEL_CONTINUOUS, (celg_span){{1,0,2,1},{7,0,4,3},0,1});
    m = (measurement){.result = {8,1,2.5f,1}};
    OK(celg_cursor_put_measured(g, &c, &d, measure, &m, &id));
    CELG_CHECK(m.calls == 1 && m.first == 10 && c.pos_px.x == 3.5f && c.pos_px.y == 7.5f);
    m.calls = 0;
    OK(celg_cursor_put_measured(g, &c, &d, measure, &m, &id));
    CELG_CHECK(m.calls == 2 && m.first == 7.5f && m.last == 10 && c.pos_px.y == 11.5f);
    CELG_CHECK(c.pos.x == 0 && c.pos.y == 2 && c.current_line_height_px == 1);
    CELG_CHECK_EQ(t.calls, calls); /* All four single spans, including retries. */

    for (int wrap = 0; wrap <= 1; ++wrap) {
        OK(celg_cursor_set_wrap_mode(&c, wrap ? CELG_WRAP_CELL : CELG_WRAP_NONE));
        m = (measurement){.result = {2,1,0,1}, .retry = true};
        const float y = c.pos_px.y;
        OK(celg_cursor_put_measured(g, &c, &d, measure, &m, &id));
        CELG_CHECK(m.calls == 2 && m.first == (wrap ? 8.0f : INFINITY));
        CELG_CHECK(m.last == (wrap ? 10.0f : INFINITY) && c.pos_px.y == y + 4);
        OK(celg_cursor_newline(&c));
        reject_measurement(g, &c, &d, (measurement){0}, CELG_ERR_OUT_OF_BOUNDS, 1);
        m = (measurement){.result = {2,1,0,1}};
        OK(celg_cursor_put_measured(g, &c, &d, measure, &m, NULL));
    }
    const celg_measure_result bad[] = {
        {1,1,-1,1}, {1,1,NAN,1}, {1,1,INFINITY,1}, {1,1,-INFINITY,1},
        {-1,1,0,1}, {NAN,1,0,1}, {1,INFINITY,0,1}, {1,1,0,2}
    };
    for (size_t i = 0; i < COUNT(bad); ++i) {
        reject_measurement(g, &c, &d, (measurement){.result = bad[i]}, CELG_ERR_INVALID_ARG, 1);
    }
    m = (measurement){.result = {1,1,FLT_MAX,1}};
    reject_measurement(g, &c, &d, m, CELG_ERR_OUT_OF_BOUNDS, 1);
    OK(celg_cursor_set_bounds_px(&c, (celg_rect_f32){0,0,1,1}));
    reject_measurement(g, &c, &d, m, CELG_ERR_OUT_OF_BOUNDS, 0);

    /* Check fallback edges and synchronization of a cursor predating a resize. */
    OK(celg_cursor_init_pixels(g, (celg_vec2_f32){0}, unlimited, 1, CELG_WRAP_CELL, &c));
    OK(celg_grid_resize(g, COLS, ROWS, 8, 2));
    m = (measurement){.result = {1,1,0,1}};
    OK(celg_cursor_put_measured(g, &c, &d, measure, &m, NULL));
    CELG_CHECK(m.last == 64 && c.cell_w == 8 && c.cell_h == 2);
    d.group = group_at(g, 0);
    OK(celg_group_set_bounds(g, d.group, (celg_rect_i32){1,0,2,1}));
    OK(celg_cursor_put_measured(g, &c, &d, measure, &m, NULL));
    CELG_CHECK_EQ(m.last, 23);
    OK(celg_cursor_set_bounds(&c, (celg_rect_i32){0,0,2,1}));
    OK(celg_cursor_put_measured(g, &c, &d, measure, &m, NULL));
    CELG_CHECK_EQ(m.last, 14);
    OK(celg_cursor_set_bounds_px(&c, b));
    OK(celg_cursor_put_measured(g, &c, &d, measure, &m, NULL));
    CELG_CHECK_EQ(m.last, 8);
    const size_t bytes = t.bytes;
    d.elem_length = 3;
    m = (measurement){.result = {1,1,0,1}, .abort_at = 3};
    reject_measurement(g, &c, &d, m, CELG_ERR_UNSUPPORTED, 3);
    CELG_CHECK_EQ(t.bytes, bytes);
    celg_grid_clear(g);
    OK(celg_grid_resize(g, COLS, ROWS, FLT_MAX, 4));
    OK(celg_cursor_init_pixels(g, (celg_vec2_f32){0}, unlimited, 1, CELG_WRAP_CELL, &c));
    d.group = CELG_GROUP_NONE;
    d.elem_length = 1;
    m = (measurement){.result = {0,0,0,1}};
    OK(celg_cursor_put_measured(g, &c, &d, measure, &m, &id));
    CELG_CHECK(m.first == FLT_MAX && c.pos_px.x == 0);
    check_single(g, id, CELG_LAYOUT_PIXEL_CONTINUOUS, (celg_span){{0,0,1,1},{0.0f,0.0f,0.0f,0.0f},0,1});
    celg_grid_destroy(g);
    CELG_CHECK(t.bytes == 0 && t.live == 0);
}

static void test_snap_coverage(void)
{
    for (size_t i = 0; i < COUNT(heights); ++i) {
        const float h = heights[i];
        celg_grid *g = make_grid(NULL, 4, h);
        celg_cursor c;
        OK(celg_cursor_init_pixels(g, (celg_vec2_f32){0}, unlimited, 1, CELG_WRAP_NONE, &c));
        OK(celg_cursor_set_line_advance_mode(&c, CELG_LINE_ADVANCE_CELL_ROW_SNAP));
        for (int row = 1; row <= 3; ++row) {
            OK(celg_cursor_newline(&c));
            check_row(c, row);
        }
        celg_chunk_desc d = celg_chunk_desc_default();
        d.elem_length = 1;
        measurement m = {.result = {1,h,0,1}};
        celg_chunk_id id;
        OK(celg_cursor_put_measured(g, &c, &d, measure, &m, &id));
        /* At row 3 only the first three heights round upward (§6.1). */
        const bool extra = (double)c.pos_px.y > 3.0*h;
        CELG_CHECK_EQ(extra, i < 3);
        CELG_CHECK_EQ(info_of(g,id).cell_rect.h, extra ? 2 : 1);
        celg_hit_result hit;
        OK(celg_hit_test_cell(g, 0, 4, &hit));
        CELG_CHECK_EQ(hit.kind, extra ? CELG_HIT_CHUNK : CELG_HIT_EMPTY_CELL);
        OK(celg_hit_test_pixel(g, 0, 4*h, &hit));
        CELG_CHECK_EQ(hit.kind, extra ? CELG_HIT_CHUNK : CELG_HIT_EMPTY_CELL);
        OK(celg_hit_test_pixel(g, 0, nextafterf(4*h, INFINITY), &hit));
        CELG_CHECK_EQ(hit.kind, CELG_HIT_EMPTY_CELL);
        OK(celg_cursor_newline(&c));
        check_row(c, 4);
        celg_grid_destroy(g);
    }
}

enum { RUN = 40 };

static size_t allocation_run(bool measured, bool full, size_t fail)
{
    tracker t = {0};
    celg_grid *g = make_grid(&t, 4, 4);
    celg_chunk_desc d = celg_chunk_desc_default();
    d.group = group_at(g, 1);
    d.elem_length = RUN;
    d.user_data = "data";
    d.user_data_size = 5;
    celg_span spans[RUN];
    for (size_t i = 0; i < RUN; ++i) {
        spans[i] = (celg_span){{0,(int32_t)i,1,1},{0,4*(float)i,4,4},i,1};
    }
    celg_chunk_id saved = CELG_CHUNK_NONE;
    if (full) {
        OK(celg_chunk_create_pixel_spans(g, &d, spans, 2, &saved));
        while (g->chunk_used < g->chunk_capacity) OK(celg_chunk_create(g, &d, NULL));
    }
    const void *old = celg_chunk_user_data(g, saved, NULL);
    celg_cursor c;
    OK(celg_cursor_init_pixels(g, (celg_vec2_f32){0}, unlimited, 1, CELG_WRAP_CELL, &c));
    const celg_cursor original = c;
    const size_t bytes = t.bytes, live = t.live, calls = t.calls;
    const uint32_t capacity = g->chunk_capacity;
    const uint64_t seq = g->next_seq;
    const size_t count = celg_grid_chunk_count(g);
    measurement m = {.result = {4,4,0,1}};
    celg_chunk_id id = {7,8};
    t.fail_at = fail ? calls + fail : 0;
    const celg_status status = measured
        ? celg_cursor_put_measured(g, &c, &d, measure, &m, &id)
        : celg_chunk_create_pixel_spans(g, &d, spans, RUN, &id);
    const size_t attempts = t.calls - calls;
    if (fail) {
        CELG_CHECK_EQ(status, CELG_ERR_OUT_OF_MEMORY);
        CELG_CHECK_EQ(attempts, fail);
        CELG_CHECK(celg_chunk_id_eq(id, CELG_CHUNK_NONE));
        CELG_CHECK(t.bytes == bytes && t.live == live);
        CELG_CHECK(g->chunk_capacity == capacity && g->chunk_used == count && !g->chunk_free);
        CELG_CHECK(g->next_seq == seq && celg_grid_chunk_count(g) == count);
        CELG_CHECK_EQ(celg_group_chunk_count(g, d.group), count);
        check_cursor(c, original);
        if (!measured && fail == 1) CELG_CHECK_EQ(t.last_size, d.user_data_size);
        if (!measured && fail == 2) CELG_CHECK_EQ(t.last_size, sizeof spans);
    } else {
        OK(status);
        CELG_CHECK(measured ? attempts >= 5 : attempts == 3);
        CELG_CHECK_EQ(celg_group_chunk_count(g, d.group), count + 1);
        celg_span out[RUN];
        size_t n;
        OK(celg_chunk_get_spans(g, id, out, COUNT(out), &n));
        CELG_CHECK_EQ(n, RUN);
        for (size_t i = 0; i < n; ++i) check_span(out[i], spans[i]);
        if (measured) CELG_CHECK(m.calls == RUN && c.pos_px.y == 4*(RUN-1) && c.pos.x == 1);
    }
    if (full) {
        celg_span out[2];
        OK(celg_chunk_get_spans(g, saved, out, 2, NULL));
        check_span(out[0], spans[0]);
        check_span(out[1], spans[1]);
        CELG_CHECK(old && celg_chunk_user_data(g, saved, NULL) == old && memcmp(old,"data",5) == 0);
    }
    celg_grid_destroy(g);
    CELG_CHECK(t.live == 0 && t.bytes == 0);
    return attempts;
}

static void test_allocation_rollback(void)
{
    tracker t = {0};
    celg_grid *g = make_grid(&t, 4, 4);
    celg_chunk_desc d = celg_chunk_desc_default();
    d.user_data = "x";
    d.user_data_size = 2;
    const size_t bytes = t.bytes;
    for (size_t k = 1; k <= 2; ++k) {
        celg_chunk_id id = {9,9};
        t.fail_at = t.calls + k;
        CELG_CHECK_EQ(celg_chunk_create_pixel_rect(g, &d, unlimited, &id), CELG_ERR_OUT_OF_MEMORY);
        CELG_CHECK(celg_chunk_id_eq(id, CELG_CHUNK_NONE));
        CELG_CHECK(t.bytes == bytes && t.live == 1 && g->chunk_capacity == 0);
        CELG_CHECK(!g->chunk_used && !g->chunk_count && g->next_seq == 1);
    }
    celg_grid_destroy(g);
    CELG_CHECK(t.bytes == 0 && t.live == 0);

    for (int measured = 0; measured <= 1; ++measured) {
        for (int full = 0; full <= 1; ++full) {
            const size_t n = allocation_run(measured != 0, full != 0, 0);
            for (size_t k = 1; k <= n; ++k) {
                (void)allocation_run(measured != 0, full != 0, k);
            }
        }
    }
}

static bool same_hit(celg_hit_result a, celg_hit_result b)
{
    return a.kind == b.kind && a.cell.x == b.cell.x && a.cell.y == b.cell.y &&
           celg_group_id_eq(a.group, b.group) && celg_chunk_id_eq(a.chunk, b.chunk) &&
           a.span_index == b.span_index && a.elem_offset == b.elem_offset &&
           a.elem_length == b.elem_length;
}

static void pixel_at(const celg_grid *g, float x, float y, celg_hit_kind kind, celg_chunk_id id)
{
    celg_hit_result top, all[2];
    size_t n = SIZE_MAX;
    OK(celg_hit_test_pixel(g, x, y, &top));
    OK(celg_hit_test_pixel_all(g, x, y, all, COUNT(all), &n));
    CELG_CHECK(top.kind == kind && celg_chunk_id_eq(top.chunk, id));
    if (kind == CELG_HIT_CHUNK) {
        CELG_CHECK(n == 1 && same_hit(top, all[0]));
    } else {
        CELG_CHECK_EQ(n, 0);
        if (kind == CELG_HIT_NONE) CELG_CHECK(top.cell.x == 0 && top.cell.y == 0);
    }
}

static void test_hits(void)
{
    celg_grid *g = make_grid(NULL, 4, 4);
    celg_chunk_desc d = celg_chunk_desc_default();
    celg_chunk_id left, right;
    celg_hit_result hits[2], top;
    size_t n;
    INVALID(celg_hit_test_pixel(NULL, 0, 0, &top));
    INVALID(celg_hit_test_pixel(g, 0, 0, NULL));
    INVALID(celg_hit_test_pixel_all(NULL, 0, 0, NULL, 0, &n));
    OK(celg_chunk_create_pixel_rect(g, &d, (celg_rect_f32){0.5f,1,1.5f,2}, &left));
    OK(celg_chunk_create_pixel_rect(g, &d, (celg_rect_f32){2,1,1,2}, &right));
    pixel_at(g, 0.5f, 1, CELG_HIT_CHUNK, left);
    pixel_at(g, nextafterf(0.5f,0), 1, CELG_HIT_EMPTY_CELL, CELG_CHUNK_NONE);
    pixel_at(g, nextafterf(2,0), nextafterf(3,0), CELG_HIT_CHUNK, left);
    pixel_at(g, 2, 1, CELG_HIT_CHUNK, right);
    pixel_at(g, 3, 1, CELG_HIT_EMPTY_CELL, CELG_CHUNK_NONE);
    pixel_at(g, 2, 3, CELG_HIT_EMPTY_CELL, CELG_CHUNK_NONE);
    OK(celg_hit_test_cell_all(g, 0, 0, hits, 2, &n));
    CELG_CHECK(n == 2 && celg_chunk_id_eq(hits[0].chunk, right) && celg_chunk_id_eq(hits[1].chunk, left));
    const float outside[] = {-1, 4*COLS, INFINITY, NAN};
    for (size_t i = 0; i < COUNT(outside); ++i) {
        pixel_at(g, outside[i], 1, CELG_HIT_NONE, CELG_CHUNK_NONE);
        pixel_at(g, 1, outside[i], CELG_HIT_NONE, CELG_CHUNK_NONE);
    }
    pixel_at(g, 1, 4*ROWS, CELG_HIT_NONE, CELG_CHUNK_NONE);
    OK(celg_chunk_destroy(g, right));
    /* Float addition alone would incorrectly exclude the left endpoint. */
    OK(celg_chunk_set_pixel_rect(g, left, (celg_rect_f32){1,1,FLT_EPSILON/4,1}));
    pixel_at(g, 1, 1, CELG_HIT_CHUNK, left);
    pixel_at(g, nextafterf(1,2), 1, CELG_HIT_EMPTY_CELL, CELG_CHUNK_NONE);
    const celg_rect_f32 empty[] = {{1,1,0,2}, {1,1,2,0}, {1,1,0,0}};
    for (size_t i = 0; i < COUNT(empty); ++i) {
        OK(celg_chunk_set_pixel_rect(g, left, empty[i]));
        pixel_at(g, 1, 1, CELG_HIT_EMPTY_CELL, CELG_CHUNK_NONE);
        OK(celg_hit_test_cell(g, 0, 0, &top));
        OK(celg_hit_test_cell_all(g, 0, 0, hits, 2, &n));
        CELG_CHECK(n == 1 && top.kind == CELG_HIT_CHUNK && celg_chunk_id_eq(top.chunk, left));
        CELG_CHECK(same_hit(top, hits[0]));
    }
    celg_grid_destroy(g);
}

static void test_hit_buffers(void)
{
    tracker t = {0};
    celg_grid *g = make_grid(&t, 4, 4);
    celg_chunk_desc d = celg_chunk_desc_default();
    d.group = group_at(g, 0);
    OK(celg_group_set_opaque(g, d.group, true));
    const celg_span parts[] = {
        {{1,2,1,1},{0.0f,0.0f,0.0f,0.0f},2,3}, {{1,2,2,1},{0.0f,0.0f,0.0f,0.0f},5,2}
    };
    celg_chunk_id id;
    OK(celg_chunk_create_spans(g, &d, parts, 2, &id));
    const size_t calls = t.calls;
    t.fail_at = calls + 1; /* Sorting in the caller's buffer should never allocate. */
    celg_hit_result cell[3], pixel[3], a, b;
    size_t n;
    OK(celg_hit_test_cell_all(g, 1, 2, NULL, 0, &n));
    CELG_CHECK_EQ(n, 3);
    OK(celg_hit_test_pixel_all(g, 7.75f, 8, NULL, 0, &n));
    CELG_CHECK_EQ(n, 3);
    INVALID(celg_hit_test_cell_all(g, 1, 2, NULL, 1, &n));
    INVALID(celg_hit_test_pixel_all(g, 7.75f, 8, NULL, 1, &n));
    for (size_t cap = 0; cap <= COUNT(cell); ++cap) {
        const celg_status status = cap < 3 ? CELG_ERR_BUFFER_TOO_SMALL : CELG_OK;
        cell[2] = pixel[2] = (celg_hit_result){0};
        n = 0;
        CELG_CHECK_EQ(celg_hit_test_cell_all(g, 1, 2, cell, cap, &n), status);
        CELG_CHECK_EQ(n, 3);
        n = 0;
        CELG_CHECK_EQ(celg_hit_test_pixel_all(g, 7.75f, 8, pixel, cap, &n), status);
        CELG_CHECK_EQ(n, 3);
        if (cap < 3) CELG_CHECK(cell[2].kind == CELG_HIT_NONE && pixel[2].kind == CELG_HIT_NONE);
        for (size_t k = 0; k < cap; ++k) {
            CELG_CHECK(same_hit(cell[k], pixel[k]));
            CELG_CHECK(celg_group_id_eq(cell[k].group, d.group));
            if (k < 2) {
                CELG_CHECK(cell[k].kind == CELG_HIT_CHUNK && celg_chunk_id_eq(cell[k].chunk,id));
                CELG_CHECK_EQ(cell[k].span_index, 1-k);
            } else {
                CELG_CHECK_EQ(cell[k].kind, CELG_HIT_GROUP_BACKGROUND);
            }
        }
    }
    OK(celg_hit_test_pixel(g, 7.75f, 8, &a));
    OK(celg_hit_test_cell(g, 1, 2, &b));
    CELG_CHECK(same_hit(a,b) && same_hit(a,cell[0]));
    OK(celg_hit_test_pixel(g, 0, 0, &a));
    OK(celg_hit_test_cell(g, 0, 0, &b));
    CELG_CHECK(same_hit(a,b) && a.kind == CELG_HIT_GROUP_BACKGROUND);
    OK(celg_hit_test_pixel_all(g, 0, 0, pixel, 1, NULL));
    CELG_CHECK(same_hit(pixel[0], a));
    CELG_CHECK_EQ(t.calls, calls);
    celg_grid_destroy(g);
    CELG_CHECK(t.live == 0 && t.bytes == 0);
}

static void test_order_laws(void)
{
    celg_grid *g = make_grid(NULL, 4, 4);
    celg_group_id groups[4] = {0};
    for (size_t i = 1; i < COUNT(groups); ++i) groups[i] = group_at(g, i == 3 ? 1 : 0);
    const int32_t z[] = {INT32_MIN, -1, -1, INT32_MAX};
    for (size_t i = 1; i < COUNT(groups); ++i) {
        OK(celg_group_set_opaque(g, groups[i], true));
        OK(celg_group_set_overlap_policy(g, groups[i], (celg_group_overlap_policy)(i-1)));
    }
    celg_chunk_desc d = celg_chunk_desc_default();
    CELG_CHECK_EQ(d.z_order, 0);
    const celg_span parts[] = {{.cell_rect = {0,0,1,1}}, {.cell_rect = {0,0,1,1}}};
    for (size_t i = 0; i < COUNT(groups); ++i) {
        d.group = groups[i];
        for (size_t j = 0; j < COUNT(z); ++j) {
            d.z_order = z[j];
            celg_chunk_id id;
            OK(celg_chunk_create_spans(g, &d, parts, COUNT(parts), &id));
            CELG_CHECK_EQ(info_of(g,id).z_order, d.z_order);
        }
    }
    for (int earlier = 0; earlier <= 1; ++earlier) {
        const celg_overlap_policy policy = earlier ? CELG_OVERLAP_EARLIER_WINS : CELG_OVERLAP_LATER_WINS;
        OK(celg_grid_set_overlap_policy(g, policy));
        celg_hit_key keys[COUNT(groups)*COUNT(z)*COUNT(parts) + COUNT(groups)-1];
        size_t n = 0;
        for (uint32_t i = 1; i <= g->group_used; ++i) keys[n++] = celg_internal_group_key(g,i);
        for (uint32_t i = 1; i <= g->chunk_used; ++i) {
            for (size_t j = 0; j < COUNT(parts); ++j) {
                keys[n] = celg_internal_chunk_key(g,i);
                if (i <= COUNT(z)) CELG_CHECK_EQ(keys[n].z_order, 0);
                keys[n++].span_index = j;
            }
        }
        CELG_CHECK_EQ(n, COUNT(keys));
        for (size_t i = 0; i < n; ++i) {
            CELG_CHECK(!celg_internal_key_precedes(policy, keys[i], keys[i]));
            for (size_t j = 0; j < n; ++j) {
                if (i == j) continue;
                const bool before = celg_internal_key_precedes(policy, keys[i], keys[j]);
                CELG_CHECK(before != celg_internal_key_precedes(policy, keys[j], keys[i]));
                if (!before) continue;
                for (size_t k = 0; k < n; ++k) {
                    if (celg_internal_key_precedes(policy, keys[j], keys[k])) {
                        CELG_CHECK(celg_internal_key_precedes(policy, keys[i], keys[k]));
                    }
                }
            }
        }
    }
    celg_grid_destroy(g);
}

static celg_chunk_id place(celg_grid *g, celg_group_id group, int32_t x, int32_t z)
{
    celg_chunk_desc d = celg_chunk_desc_default();
    d.group = group;
    d.cell_rect.x = x;
    d.z_order = z;
    celg_chunk_id id;
    OK(celg_chunk_create(g, &d, &id));
    return id;
}

static void check_jumps(const celg_grid *g, celg_chunk_id start, bool occlusion, celg_chunk_id want)
{
    celg_nav_options opt = celg_nav_options_default();
    opt.respect_occlusion = occlusion;
    celg_nav_result r;
    OK(celg_nav_move_chunk(g, start, CELG_DIR_E, &opt, &r));
    CELG_CHECK(r.found && !r.wrapped && celg_chunk_id_eq(r.chunk, want));
    OK(celg_nav_move_from_cell(g, (celg_cell_pos){0,0}, CELG_DIR_E, &opt, &r));
    CELG_CHECK(r.found && !r.wrapped && celg_chunk_id_eq(r.chunk, want));
}

static void check_modal(const celg_grid *g, celg_group_id want)
{
    celg_group_id actual;
    OK(celg_grid_get_modal_group(g, &actual));
    CELG_CHECK(celg_group_id_eq(actual, want));
}

static void test_modal_navigation(void)
{
    celg_grid *g = make_grid(NULL, 4, 4);
    const celg_group_id low = group_at(g, -1), modal = group_at(g, 0);
    const celg_group_id peer = group_at(g, 0), high = group_at(g, 1);
    const celg_chunk_id start = place(g, modal, 0, 0);
    (void)place(g, low, 1, 0);
    (void)place(g, peer, 1, 0);
    const celg_chunk_id loose = place(g, CELG_GROUP_NONE, 1, INT32_MIN);
    const celg_chunk_id a = place(g, modal, 2, -3);
    const celg_chunk_id b = place(g, modal, 2, -3);
    const celg_chunk_id above = place(g, high, 3, INT32_MIN);
    OK(celg_group_set_bounds(g, peer, (celg_rect_i32){1,0,1,1}));
    OK(celg_group_set_opaque(g, peer, true));
    check_modal(g, CELG_GROUP_NONE);
    INVALID(celg_grid_set_modal_group(NULL, modal));
    INVALID(celg_grid_get_modal_group(g, NULL));
    OK(celg_grid_set_modal_group(g, modal));
    celg_group_id bad = modal;
    ++bad.generation;
    CELG_CHECK_EQ(celg_grid_set_modal_group(g, bad), CELG_ERR_INVALID_HANDLE);
    check_modal(g, modal);
    celg_nav_result step;
    OK(celg_nav_step_cell(g, (celg_cell_pos){0,0}, CELG_DIR_E, NULL, &step));
    CELG_CHECK(step.found && step.hit == CELG_HIT_EMPTY_CELL);
    pixel_at(g, 4, 0, CELG_HIT_EMPTY_CELL, CELG_CHUNK_NONE);
    pixel_at(g, 12, 0, CELG_HIT_CHUNK, above);
    check_jumps(g, start, true, b);
    OK(celg_group_set_overlap_policy(g, modal, CELG_GROUP_OVERLAP_EARLIER_WINS));
    check_jumps(g, start, true, a);
    check_jumps(g, start, false, b); /* Geometric ties use the grid policy. */
    OK(celg_nav_step_cell(g, (celg_cell_pos){1,0}, CELG_DIR_E, NULL, &step));
    CELG_CHECK(celg_chunk_id_eq(step.chunk,a));
    OK(celg_chunk_set_z_order(g, b, -2));
    check_jumps(g, start, true, b);
    OK(celg_nav_step_cell(g, (celg_cell_pos){1,0}, CELG_DIR_E, NULL, &step));
    CELG_CHECK(celg_chunk_id_eq(step.chunk,b));
    OK(celg_chunk_set_z_order(g, a, INT32_MAX));
    check_jumps(g, start, true, a);
    check_jumps(g, start, false, b);
    OK(celg_chunk_set_visible(g, a, false));
    OK(celg_chunk_set_interactive(g, b, false));
    check_jumps(g, start, true, above);
    OK(celg_group_set_visible(g, modal, false));
    check_modal(g, modal);
    check_jumps(g, start, true, loose);
    size_t total;
    OK(celg_hit_test_pixel_all(g, 4, 0, NULL, 0, &total));
    CELG_CHECK_EQ(total, 4);
    OK(celg_group_set_visible(g, modal, true));
    OK(celg_group_set_layer(g, modal, -1));
    OK(celg_hit_test_cell_all(g, 1, 0, NULL, 0, &total));
    CELG_CHECK_EQ(total, 3); /* Both layer-zero containers pass. */
    check_jumps(g, start, true, loose);
    OK(celg_grid_set_modal_group(g, CELG_GROUP_NONE));
    check_modal(g, CELG_GROUP_NONE);
    OK(celg_grid_set_modal_group(g, modal));
    OK(celg_group_destroy(g, modal));
    check_modal(g, CELG_GROUP_NONE);
    CELG_CHECK_EQ(celg_grid_set_modal_group(g, modal), CELG_ERR_INVALID_HANDLE);
    OK(celg_grid_set_modal_group(g, high));
    celg_grid_clear(g);
    check_modal(g, CELG_GROUP_NONE);
    celg_grid_destroy(g);
}

/* Brute-force oracle: small, positive extents, so cell hits are exactly
   intersections with the cell. No core geometry or keys. */
enum { GROUPS = 4, ITEMS = 20, PARTS = 3, MAX_HITS = GROUPS + ITEMS*PARTS };

typedef struct item {
    celg_chunk_id id;
    int owner; /* 0 means ungrouped */
    bool visible, enabled, pixel; /* enabled: visible and interactive */
    int z;
    celg_span spans[PARTS];
} item;

typedef struct scene {
    float cell_w, cell_h;
    celg_group_id ids[GROUPS+1];
    celg_group_desc groups[GROUPS+1];
    int order[GROUPS+1];
    item items[ITEMS];
    int modal, sign;
} scene;

typedef struct candidate {
    int priority[6];
    celg_hit_result hit;
} candidate;

static int compare_candidates(const void *a, const void *b)
{
    const candidate *x = a, *y = b;
    for (size_t i = 0; i < COUNT(x->priority); ++i) {
        if (x->priority[i] != y->priority[i]) {
            return x->priority[i] > y->priority[i] ? -1 : 1;
        }
    }
    return 0;
}

static bool enabled(const scene *s, int owner)
{
    const celg_group_desc *group = &s->groups[owner], *modal = &s->groups[s->modal];
    return group->visible && (!s->modal || !modal->visible || owner == s->modal ||
                              group->layer > modal->layer);
}

static bool contains(celg_rect_i32 r, celg_cell_pos p)
{
    return p.x >= r.x && p.x < r.x+r.w && p.y >= r.y && p.y < r.y+r.h;
}

static bool overlaps(const scene *s, celg_rect_f32 r, celg_cell_pos cell, const celg_vec2_f32 *p)
{
    const double x = p ? (double)p->x : (double)s->cell_w*cell.x;
    const double y = p ? (double)p->y : (double)s->cell_h*cell.y;
    const bool starts = p ? r.x <= x && r.y <= y : r.x < x+s->cell_w && r.y < y+s->cell_h;
    return starts && x < (double)r.x+r.w && y < (double)r.y+r.h;
}

static size_t reference_hits(const scene *s, celg_cell_pos cell, const celg_vec2_f32 *p,
                             candidate *stack)
{
    size_t n = 0;
    for (int j = 1; j <= GROUPS; ++j) {
        const celg_group_desc group = s->groups[j];
        if (enabled(s,j) && group.opaque && contains(group.bounds,cell)) {
            stack[n++] = (candidate){{group.layer, s->sign*s->order[j], 0,0,0,0},
                {.kind = CELG_HIT_GROUP_BACKGROUND, .cell = cell, .group = s->ids[j]}};
        }
    }
    for (int i = 0; i < ITEMS; ++i) {
        const item *o = &s->items[i];
        const int j = o->owner;
        if (!o->enabled || !enabled(s,j)) continue;
        const celg_group_desc group = s->groups[j];
        const int container = j ? s->order[j] : GROUPS+1+i;
        const int inner = group.overlap_policy == CELG_GROUP_OVERLAP_INHERIT ? s->sign :
                          group.overlap_policy == CELG_GROUP_OVERLAP_EARLIER_WINS ? -1 : 1;
        for (int k = 0; k < PARTS; ++k) {
            const celg_span part = o->spans[k];
            if (o->pixel ? overlaps(s,part.pixel_rect,cell,p) : contains(part.cell_rect,cell)) {
                stack[n++] = (candidate){
                    {group.layer, s->sign*container, 1, j ? o->z : 0, inner*i, inner*k},
                    {CELG_HIT_CHUNK, cell, s->ids[j], o->id, (size_t)k,
                     part.elem_offset, part.elem_length}
                };
            }
        }
    }
    qsort(stack, n, sizeof *stack, compare_candidates);
    return n;
}

static size_t stack_size(const scene *s)
{
    size_t n = 0;
    for (int j = 1; j <= GROUPS; ++j) {
        if (s->groups[j].visible && s->groups[j].opaque) ++n;
    }
    for (int i = 0; i < ITEMS; ++i) {
        if (s->items[i].visible && s->groups[s->items[i].owner].visible) n += PARTS;
    }
    return n;
}

/* True if a hit test at this point may report an entry of the stack. */
static bool entry_hit(const scene *s, const celg_stack_entry *e, celg_cell_pos cell,
                      const celg_vec2_f32 *p)
{
    if (e->kind == CELG_HIT_GROUP_BACKGROUND) {
        int j = 1;
        while (j <= GROUPS && !celg_group_id_eq(s->ids[j], e->group)) ++j;
        CELG_CHECK(j <= GROUPS);
        return enabled(s,j) && contains(e->span.cell_rect, cell);
    }
    int i = 0;
    while (i < ITEMS && !celg_chunk_id_eq(s->items[i].id, e->chunk)) ++i;
    CELG_CHECK(i < ITEMS);
    const item *o = &s->items[i];
    return o->enabled && enabled(s,o->owner) &&
           (p && o->pixel ? overlaps(s, e->span.pixel_rect, cell, p)
                          : contains(e->span.cell_rect, cell));
}

/* The hits on a point are the stack without the entries that cannot be hit. */
static bool stack_agrees(const scene *s, const celg_stack_entry *entries, size_t count,
                         const celg_hit_result *hits, size_t total,
                         celg_cell_pos cell, const celg_vec2_f32 *p)
{
    size_t k = 0;
    for (size_t i = 0; i < count; ++i) {
        const celg_stack_entry *e = &entries[i];
        if (!entry_hit(s, e, cell, p)) continue;
        if (k == total || hits[k].kind != e->kind || hits[k].span_index != e->span_index ||
            !celg_group_id_eq(hits[k].group, e->group) ||
            !celg_chunk_id_eq(hits[k].chunk, e->chunk)) {
            return false;
        }
        ++k;
    }
    return k == total;
}

static celg_chunk_id compare_point(const celg_grid *g, const scene *s,
                                   const celg_stack_entry *entries, size_t count,
                                   celg_cell_pos cell, const celg_vec2_f32 *p)
{
    ++current_case.operation;
    candidate stack[MAX_HITS];
    const size_t n = reference_hits(s, cell, p, stack);
    celg_hit_result hits[MAX_HITS], top;
    size_t total;
    if (p) {
        OK(celg_hit_test_pixel(g, p->x, p->y, &top));
        OK(celg_hit_test_pixel_all(g, p->x, p->y, hits, MAX_HITS, &total));
    } else {
        OK(celg_hit_test_cell(g, cell.x, cell.y, &top));
        OK(celg_hit_test_cell_all(g, cell.x, cell.y, hits, MAX_HITS, &total));
    }
    const celg_hit_result empty = {.kind = CELG_HIT_EMPTY_CELL, .cell = cell};
    size_t k = 0;
    while (k < n && k < total && same_hit(hits[k], stack[k].hit)) ++k;
    const bool agrees = stack_agrees(s, entries, count, hits, total, cell, p);
    if (n != total || k != n || !same_hit(top, n ? stack[0].hit : empty) || !agrees) {
        fprintf(stderr, "policy=%d modal=%d cell=(%d,%d) pixel=(%g,%g) "
                "expected=%zu actual=%zu matched=%zu stack=%d\n", s->sign, s->modal,
                (int)cell.x, (int)cell.y, p ? p->x : -1.0f, p ? p->y : -1.0f, n, total, k,
                (int)agrees);
        CELG_CHECK(false);
    }
    return n ? stack[0].hit.chunk : CELG_CHUNK_NONE;
}

static int draw(uint32_t *state, uint32_t limit)
{
    *state = 1664525u * *state + 1013904223u;
    return (int)((*state >> 8) % limit);
}

static void populate(celg_grid *g, scene *s, uint32_t *state)
{
    s->groups[0] = celg_group_desc_default();
    for (int j = 1; j <= GROUPS; ++j) {
        celg_group_desc *group = &s->groups[j];
        *group = celg_group_desc_default();
        group->layer = j == 1 ? -1 : j == GROUPS ? 1 : 0;
        group->visible = draw(state, 5) != 0;
        group->opaque = draw(state, 2) != 0;
        group->overlap_policy = (celg_group_overlap_policy)((j-1)%3);
        group->bounds.x = draw(state, 5)-1;
        group->bounds.y = draw(state, 4)-1;
        group->bounds.w = draw(state, COLS)+1;
        group->bounds.h = draw(state, ROWS)+1;
        OK(celg_group_create(g, group, &s->ids[j]));
        s->order[j] = j;
    }
    for (int i = 0; i < ITEMS; ++i) {
        item *o = &s->items[i];
        celg_chunk_desc d = celg_chunk_desc_default();
        o->owner = i % (GROUPS+1);
        d.group = s->ids[o->owner];
        d.visible = draw(state, 7) != 0;
        d.interactive = draw(state, 7) != 0;
        o->visible = d.visible;
        o->enabled = d.visible && d.interactive;
        d.z_order = o->z = draw(state, 5)-2;
        o->pixel = draw(state, 2) != 0;
        for (size_t k = 0; k < PARTS; ++k) {
            celg_span *a = &o->spans[k];
            a->elem_offset = 10*(size_t)i + k;
            a->elem_length = k+1;
            a->cell_rect.x = draw(state, COLS+1)-1;
            a->cell_rect.y = draw(state, ROWS+1)-1;
            a->cell_rect.w = draw(state, 5)+1;
            a->cell_rect.h = draw(state, 4)+1;
            a->pixel_rect.x = s->cell_w * ((float)a->cell_rect.x + (float)draw(state, 16)/16);
            a->pixel_rect.y = s->cell_h * ((float)a->cell_rect.y + (float)draw(state, 16)/16);
            a->pixel_rect.w = s->cell_w * (float)(draw(state, 80)+1)/16;
            a->pixel_rect.h = s->cell_h * (float)(draw(state, 64)+1)/16;
        }
        if (i % 3 == 0) {
            o->spans[2].cell_rect = o->spans[0].cell_rect;
            o->spans[2].pixel_rect = o->spans[0].pixel_rect;
        }
        if (o->pixel) {
            OK(celg_chunk_create_pixel_spans(g, &d, o->spans, PARTS, &o->id));
        } else {
            OK(celg_chunk_create_spans(g, &d, o->spans, PARTS, &o->id));
        }
    }
    /* Put an explicit layer-zero group after the ungrouped containers. */
    OK(celg_group_bring_to_front(g, s->ids[2]));
    s->order[2] = GROUPS+ITEMS+1;
}

static bool only_candidate(const celg_grid *g, celg_chunk_id id, void *ctx)
{
    (void)g;
    return celg_chunk_id_eq(id, *(const celg_chunk_id *)ctx);
}

/* Every span is east of the hidden origin. Isolate each candidate, so the
   only remaining questions are modal eligibility and exposure to cell hits. */
static void compare_jumps(const celg_grid *g, const scene *s, celg_chunk_id origin,
                          const bool exposed[ITEMS])
{
    celg_nav_options opt = celg_nav_options_default();
    opt.filter = only_candidate;
    for (int i = 0; i < ITEMS; ++i) {
        const item *o = &s->items[i];
        celg_chunk_id target = o->id;
        opt.filter_ctx = &target;
        for (int occlusion = 0; occlusion < 2; ++occlusion) {
            ++current_case.operation;
            opt.respect_occlusion = occlusion != 0;
            const bool want = occlusion ? exposed[i] : o->enabled && enabled(s, o->owner);
            celg_nav_result a, b;
            OK(celg_nav_move_chunk(g, origin, CELG_DIR_E, &opt, &a));
            OK(celg_nav_move_from_cell(g, (celg_cell_pos){-2,0}, CELG_DIR_E, &opt, &b));
            CELG_CHECK_INT(a.found, want);
            CELG_CHECK_INT(b.found, want);
            CELG_CHECK_INT(a.chunk.index, want ? target.index : 0u);
            CELG_CHECK_INT(a.chunk.generation, want ? target.generation : 0u);
            CELG_CHECK_INT(b.chunk.index, a.chunk.index);
            CELG_CHECK_INT(b.chunk.generation, a.chunk.generation);
            CELG_CHECK_INT(b.span_index, a.span_index);
        }
    }
}

static void test_reference(void)
{
    const uint32_t seed = 0xCE113003u;
    uint32_t state = seed;
    celg_grid *g = make_grid(NULL, 4, 4);
    for (int round = 0; round < 80; ++round) {
        current_case = (test_case_context){__func__, seed, round, 0};
        scene s = {.cell_w = round < 60 ? 4 : 13.3f, .cell_h = round < 60 ? 4 : 1.1f};
        celg_grid_clear(g);
        OK(celg_grid_resize(g, COLS, ROWS, s.cell_w, s.cell_h));
        populate(g, &s, &state);
        const celg_chunk_id origin = place(g, CELG_GROUP_NONE, -2, 0);
        OK(celg_chunk_set_visible(g, origin, false));
        for (int earlier = 0; earlier <= 1; ++earlier) {
            s.sign = earlier ? -1 : 1;
            OK(celg_grid_set_overlap_policy(g, earlier ? CELG_OVERLAP_EARLIER_WINS
                                                       : CELG_OVERLAP_LATER_WINS));
            for (s.modal = 0; s.modal <= GROUPS; ++s.modal) {
                ++current_case.operation;
                OK(celg_grid_set_modal_group(g, s.ids[s.modal]));
                celg_stack_entry entries[MAX_HITS];
                const size_t count = check_stack(g, entries, MAX_HITS);
                CELG_CHECK_INT(count, stack_size(&s));
                bool exposed[ITEMS] = {false};
                for (int y = 0; y < ROWS; ++y) {
                    for (int x = 0; x < COLS; ++x) {
                        const celg_cell_pos cell = {x,y};
                        celg_vec2_f32 p;
                        /* Stay inside fractional cells even after rounding to float. */
                        const float inset = round < 60 ? 0.0f : 0.5f;
                        p.x = s.cell_w * ((float)x + ((float)draw(&state,16)+inset)/16);
                        p.y = s.cell_h * ((float)y + ((float)draw(&state,16)+inset)/16);
                        const celg_chunk_id top = compare_point(g, &s, entries, count, cell, NULL);
                        for (int i = 0; i < ITEMS; ++i) {
                            if (celg_chunk_id_eq(top, s.items[i].id)) exposed[i] = true;
                        }
                        (void)compare_point(g, &s, entries, count, cell, &p);
                    }
                }
                if (s.modal && s.groups[s.modal].visible) {
                    compare_jumps(g, &s, origin, exposed);
                }
            }
        }
    }
    celg_grid_destroy(g);
    current_case = (test_case_context){0};
}

/* Each step uses only visible, interactive chunks in one transparent group.
   With these binary cell sizes, both layouts have exact pixel endpoints. */
typedef struct sequence_state {
    celg_group_id stale_group;
    celg_chunk_id stale_chunk;
    celg_stack_entry entries[5];
    size_t count;
} sequence_state;

static void check_step(const celg_grid *g, sequence_state *s, size_t groups,
                       size_t chunks, size_t spans, float side)
{
    ++current_case.operation;
    celg_grid_metrics m;
    OK(celg_grid_get_metrics(g, &m));
    CELG_CHECK(m.cols == COLS && m.rows == ROWS && m.cell_w == side && m.cell_h == side);
    CELG_CHECK_INT(celg_grid_group_count(g), groups);
    CELG_CHECK_INT(celg_grid_chunk_count(g), chunks);
    if (!celg_group_id_is_none(s->stale_group)) {
        celg_group_info group;
        celg_chunk_info chunk;
        CELG_CHECK_INT(celg_group_get_info(g, s->stale_group, &group), CELG_ERR_INVALID_HANDLE);
        CELG_CHECK_INT(celg_chunk_get_info(g, s->stale_chunk, &chunk), CELG_ERR_INVALID_HANDLE);
    }
    s->count = check_stack(g, s->entries, COUNT(s->entries));
    CELG_CHECK_INT(s->count, spans);
    const celg_cell_pos points[] = {{0,0}, {1,0}, {2,0}, {0,1}, {0,2}, {7,5}};
    for (size_t i = 0; i < COUNT(points); ++i) {
        const celg_cell_pos cell = points[i];
        const float x = side * (float)cell.x, y = side * (float)cell.y;
        for (int pixel = 0; pixel < 2; ++pixel) {
            celg_hit_result top, hits[5];
            size_t total;
            if (pixel) {
                OK(celg_hit_test_pixel(g, x, y, &top));
                OK(celg_hit_test_pixel_all(g, x, y, hits, COUNT(hits), &total));
            } else {
                OK(celg_hit_test_cell(g, cell.x, cell.y, &top));
                OK(celg_hit_test_cell_all(g, cell.x, cell.y, hits, COUNT(hits), &total));
            }
            size_t n = 0;
            for (size_t j = 0; j < s->count; ++j) {
                const celg_stack_entry *e = &s->entries[j];
                const celg_rect_f32 r = e->span.pixel_rect;
                if (pixel ? (x < r.x || x >= r.x+r.w || y < r.y || y >= r.y+r.h)
                          : !contains(e->span.cell_rect, cell)) continue;
                const celg_hit_result want = {e->kind, cell, e->group, e->chunk,
                    e->span_index, e->span.elem_offset, e->span.elem_length};
                CELG_CHECK(n < total && same_hit(hits[n], want));
                ++n;
            }
            CELG_CHECK_INT(total, n);
            const celg_hit_result empty = {.kind = CELG_HIT_EMPTY_CELL, .cell = cell};
            CELG_CHECK(same_hit(top, n ? hits[0] : empty));
        }
    }
}

typedef struct query_context {
    const celg_grid *grid;
    celg_group_id group;
    size_t members, calls, abort_at;
} query_context;

static celg_status query_measure(const void *data, size_t size, size_t offset, size_t remaining,
                                 float available, celg_measure_result *out, void *ctx)
{
    query_context *q = ctx;
    celg_grid_metrics m;
    celg_group_info group;
    OK(celg_grid_get_metrics(q->grid, &m));
    OK(celg_group_get_info(q->grid, q->group, &group));
    CELG_CHECK(m.cell_w == 2 && m.cell_h == 2 && available >= m.cell_w);
    CELG_CHECK_INT(group.chunk_count, q->members);
    CELG_CHECK(size == 4 && memcmp(data, "abc", size) == 0);
    CELG_CHECK(offset == q->calls && remaining > 0);
    if (++q->calls == q->abort_at) return CELG_ERR_UNSUPPORTED;
    *out = (celg_measure_result){m.cell_w, m.cell_h, 0, 1};
    return CELG_OK;
}

static bool query_filter(const celg_grid *g, celg_chunk_id id, void *ctx)
{
    size_t *calls = ctx;
    celg_chunk_info info;
    size_t size;
    OK(celg_chunk_get_info(g, id, &info));
    const void *data = celg_chunk_user_data(g, id, &size);
    CELG_CHECK(celg_chunk_id_eq(info.id, id) && size == info.user_data_size);
    ++*calls;
    return info.span_count == 3 && size == 4 && data && memcmp(data, "abc", size) == 0;
}

static void test_operation_sequence(void)
{
    for (int pixel = 0; pixel < 2; ++pixel) {
        current_case = (test_case_context){__func__, 0, pixel, 0};
        tracker t = {0};
        celg_grid *g = make_grid(&t, 4, 4);
        sequence_state s = {0};
        const celg_group_id old = group_at(g, 1);
        check_step(g, &s, 1, 0, 0, 4);
        const celg_chunk_id child = place(g, old, 0, 0);
        check_step(g, &s, 1, 1, 1, 4);
        OK(celg_group_destroy(g, old));
        s.stale_group = old;
        s.stale_chunk = child;
        check_step(g, &s, 0, 0, 0, 4);

        celg_chunk_desc d = celg_chunk_desc_default();
        d.group = group_at(g, 1);
        CELG_CHECK(d.group.index == old.index && d.group.generation != old.generation);
        check_step(g, &s, 1, 0, 0, 4);
        celg_chunk_id overlay;
        OK(celg_chunk_create_pixel_rect(g, &d, (celg_rect_f32){2.5f,0,2,2}, &overlay));
        CELG_CHECK(overlay.index == child.index && overlay.generation != child.generation);
        check_step(g, &s, 1, 1, 1, 4);
        OK(celg_grid_resize(g, COLS, ROWS, 2, 2));
        check_step(g, &s, 1, 1, 1, 2);

        celg_cursor c;
        OK(celg_cursor_init_in_group(g, d.group, 1, &c));
        if (pixel) OK(celg_cursor_set_layout_mode(&c, CELG_LAYOUT_PIXEL_CONTINUOUS));
        OK(celg_cursor_set_wrap_mode(&c, CELG_WRAP_CELL));
        d.user_data = "abc";
        d.user_data_size = 4;
        d.elem_length = 1;
        query_context q = {g, d.group, 1, 0, 0};
        celg_chunk_id start;
        OK(celg_cursor_put_measured(g, &c, &d, query_measure, &q, &start));
        CELG_CHECK_INT(q.calls, 1);
        check_step(g, &s, 1, 2, 2, 2);

        const sequence_state before = s;
        const celg_cursor saved = c;
        const size_t live = t.live, bytes = t.bytes;
        const uint64_t seq = g->next_seq;
        d.elem_length = 3;
        const celg_status errors[] = {CELG_ERR_OUT_OF_BOUNDS, CELG_ERR_UNSUPPORTED,
                                      CELG_ERR_OUT_OF_MEMORY};
        for (size_t i = 0; i < COUNT(errors); ++i) {
            if (i == 0) {
                CELG_CHECK_INT(celg_grid_resize(g, 1, 1, FLT_MIN, 1), errors[i]);
            } else {
                /* Abort after allocating temporary spans, then fail the data copy. */
                q = (query_context){g, d.group, 2, 0, i == 1 ? 3u : 0u};
                const size_t calls = t.calls;
                if (i == 2) t.fail_at = calls + 2;
                celg_chunk_id out = start;
                CELG_CHECK_INT(celg_cursor_put_measured(g, &c, &d, query_measure, &q, &out),
                               errors[i]);
                CELG_CHECK_INT(t.calls - calls, i);
                t.fail_at = 0;
                CELG_CHECK_INT(q.calls, 3);
                CELG_CHECK(celg_chunk_id_eq(out, CELG_CHUNK_NONE));
            }
            check_step(g, &s, 1, 2, 2, 2);
            check_cursor(c, saved);
            CELG_CHECK(t.live == live && t.bytes == bytes && g->next_seq == seq);
            CELG_CHECK(celg_group_is_valid(g, d.group) && celg_group_chunk_count(g, d.group) == 2);
            CELG_CHECK(celg_chunk_is_valid(g, start) && celg_chunk_is_valid(g, overlay));
            for (size_t j = 0; j < before.count; ++j) {
                CELG_CHECK(same_stack_entry(&s.entries[j], &before.entries[j]));
            }
        }

        q = (query_context){g, d.group, 2, 0, 0};
        celg_chunk_id target;
        OK(celg_cursor_put_measured(g, &c, &d, query_measure, &q, &target));
        check_step(g, &s, 1, 3, 5, 2);
        size_t calls = 0;
        celg_nav_options opt = celg_nav_options_default();
        opt.filter = query_filter;
        opt.filter_ctx = &calls;
        celg_nav_result result;
        OK(celg_nav_move_chunk(g, start, CELG_DIR_E, &opt, &result));
        CELG_CHECK(calls > 0 && result.found && celg_chunk_id_eq(result.chunk, target));
        celg_grid_destroy(g);
        CELG_CHECK(t.live == 0 && t.bytes == 0);
    }
    current_case = (test_case_context){0};
}

int main(void)
{
    test_conversion();
    test_pixel_chunks();
    test_resize();
    test_cursor_setup();
    test_newlines();
    test_measurement();
    test_snap_coverage();
    test_allocation_rollback();
    test_operation_sequence();
    test_hits();
    test_hit_buffers();
    test_order_laws();
    test_reference();
    test_modal_navigation();
    return EXIT_SUCCESS;
}
