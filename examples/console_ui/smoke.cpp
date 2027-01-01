#include "smoke.hpp"

#include "app.hpp"

#include <cstdio>
#include <string_view>
#include <vector>

namespace cui {
namespace {

int failures = 0;

#define EXPECT(condition) expect((condition), #condition, __LINE__)
void expect(bool ok, const char *text, int line)
{
    if (!ok) {
        std::fprintf(stderr, "smoke.cpp:%d: %s\n", line, text);
        ++failures;
    }
}

celg_span span_of(const App &app, std::uint32_t item)
{
    return spans_of(app.grid(), app.find(item)).front();
}

celg_vec2_f32 center(const App &app, std::uint32_t item)
{
    const celg_rect_f32 r = span_of(app, item).pixel_rect;
    return {r.x + r.w / 2.0f, r.y + r.h / 2.0f};
}

std::uint32_t key_at(const App &app, float x, float y)
{
    celg_hit_result hit{};
    check(celg_hit_test_pixel(app.grid(), x, y, &hit), "hit");
    const CellData *data = cell_data(app.grid(), hit.chunk);
    return data != nullptr ? data->key : key::kNone;
}

std::uint32_t key_at_cell(const App &app, std::int32_t x, std::int32_t y)
{
    celg_hit_result hit{};
    check(celg_hit_test_cell(app.grid(), x, y, &hit), "cell hit");
    const CellData *data = cell_data(app.grid(), hit.chunk);
    return data != nullptr ? data->key : key::kNone;
}

void click(App &app, std::uint32_t item)
{
    const celg_vec2_f32 p = center(app, item);
    app.pointer_down(p.x, p.y);
    app.pointer_up();
}

std::uint32_t button_key(Command command)
{
    return key::kButton + static_cast<std::uint32_t>(command);
}

void check_same_cell(App &app)
{
    const celg_span first = span_of(app, key::kPairFirst);
    const celg_span second = span_of(app, key::kPairSecond);
    const std::int32_t cx = second.cell_rect.x;
    const std::int32_t cy = second.cell_rect.y;
    EXPECT(first.cell_rect.x == cx && first.cell_rect.y == cy);

    const celg_vec2_f32 a = center(app, key::kPairFirst);
    // The second tag may reach into the next cell; probe its part in the shared one.
    const celg_vec2_f32 b{second.pixel_rect.x + 0.5f, a.y};
    EXPECT(key_at(app, a.x, a.y) == key::kPairFirst);
    EXPECT(key_at(app, b.x, b.y) == key::kPairSecond);

    std::size_t pixel_all = 0;
    std::size_t cell_all = 0;
    check(celg_hit_test_pixel_all(app.grid(), a.x, a.y, nullptr, 0, &pixel_all), "pixel all");
    check(celg_hit_test_cell_all(app.grid(), cx, cy, nullptr, 0, &cell_all), "cell all");
    EXPECT(pixel_all >= 2); // A tag and the window background
    EXPECT(cell_all > pixel_all);

    std::vector<celg_hit_result> hits(cell_all);
    check(celg_hit_test_cell_all(app.grid(), cx, cy, hits.data(), hits.size(), nullptr), "hits");
    int found = 0;
    for (const celg_hit_result &hit : hits) {
        const CellData *data = cell_data(app.grid(), hit.chunk);
        found += data != nullptr &&
                 (data->key == key::kPairFirst || data->key == key::kPairSecond);
    }
    EXPECT(found == 2);

    const int before = app.tag_clicks();
    app.pointer_down(b.x, b.y);
    app.pointer_up();
    EXPECT(app.tag_clicks() == before + 1);
}

void check_wrapping(App &app)
{
    const celg_rect_i32 b = app.bounds(kConsole);
    const float left = static_cast<float>(b.x + 1) * kCellW;
    const float right = static_cast<float>(b.x + b.w - 1) * kCellW;

    float note_y[3] = {};
    for (int mode = 0; mode < 3; ++mode) {
        EXPECT(app.advance_mode() == static_cast<celg_line_advance_mode>(mode));
        const std::vector<celg_span> spans = spans_of(app.grid(), app.find(key::kParagraph));
        EXPECT(spans.size() > 1);
        std::size_t next = 0;
        for (const celg_span &span : spans) {
            EXPECT(span.elem_offset == next);
            next += span.elem_length;
            EXPECT(span.pixel_rect.x >= left);
            EXPECT(span.pixel_rect.x + span.pixel_rect.w <= right);
        }
        EXPECT(next == std::string_view(cell_data(app.grid(), app.find(key::kParagraph))->text)
                           .size());
        note_y[mode] = span_of(app, key::kNote).pixel_rect.y;

        const celg_rect_f32 heading = span_of(app, key::kHeading).pixel_rect;
        const float second_row = spans.front().pixel_rect.y;
        if (mode == CELG_LINE_ADVANCE_MAX_HEIGHT) {
            EXPECT(second_row == heading.y + heading.h);
        } else if (mode == CELG_LINE_ADVANCE_FIXED) {
            EXPECT(second_row == heading.y + kCellH);
        } else {
            EXPECT(second_row == heading.y + 2.0f * kCellH);
        }
        app.run(Command::CycleAdvance);
    }
    EXPECT(note_y[1] < note_y[0]);
    EXPECT(note_y[0] < note_y[2]);
}

void check_front_and_drag(App &app)
{
    app.run(Command::Reset);
    // Console and Inspector share a column; the later one is in front at first.
    const celg_rect_i32 console = app.bounds(kConsole);
    const celg_rect_i32 inspector = app.bounds(kInspector);
    const std::int32_t x = inspector.x;
    const std::int32_t y = inspector.y + 2;
    EXPECT(x < console.x + console.w && y < console.y + console.h);
    celg_hit_result hit{};
    check(celg_hit_test_cell(app.grid(), x, y, &hit), "hit");
    EXPECT(celg_group_id_eq(hit.group, app.window(kInspector)));
    app.pointer_down(static_cast<float>(console.x) * kCellW + 2.0f,
                     static_cast<float>(console.y + console.h) * kCellH - 2.0f);
    app.pointer_up();
    check(celg_hit_test_cell(app.grid(), x, y, &hit), "hit");
    EXPECT(celg_group_id_eq(hit.group, app.window(kConsole)));

    app.run(Command::Reset);
    const celg_rect_i32 before = app.bounds(kConsole);
    const celg_rect_f32 title = span_of(app, key::kTitle + kConsole).pixel_rect;
    const celg_rect_f32 tag = span_of(app, key::kTagAlpha).pixel_rect;
    const std::size_t spans = spans_of(app.grid(), app.find(key::kParagraph)).size();
    app.pointer_down(title.x + 30.0f, title.y + 5.0f);
    app.pointer_move(title.x + 30.0f + 3.0f * kCellW, title.y + 5.0f + 2.0f * kCellH);
    app.pointer_up();
    const celg_rect_i32 after = app.bounds(kConsole);
    EXPECT(after.x == before.x + 3 && after.y == before.y + 2);
    const celg_rect_f32 moved = span_of(app, key::kTagAlpha).pixel_rect;
    EXPECT(moved.x == tag.x + 3.0f * kCellW && moved.y == tag.y + 2.0f * kCellH);
    EXPECT(spans_of(app.grid(), app.find(key::kParagraph)).size() == spans);
    app.pointer_move(500.0f, 500.0f); // Released: no further movement
    EXPECT(app.bounds(kConsole).x == after.x);

    // Dragging far outside clamps to the area below the toolbar.
    const celg_rect_f32 t = span_of(app, key::kTitle + kConsole).pixel_rect;
    app.pointer_down(t.x + 2.0f, t.y + 2.0f);
    app.pointer_move(-500.0f, -500.0f);
    EXPECT(app.bounds(kConsole).x == 0 && app.bounds(kConsole).y == kToolbarRows);
    app.pointer_move(5000.0f, 5000.0f);
    app.pointer_up();
    EXPECT(app.bounds(kConsole).x == kCols - before.w);
    EXPECT(app.bounds(kConsole).y == kRows - before.h);
}

void check_overlap(App &app)
{
    app.run(Command::Reset);
    const celg_rect_i32 lab = app.bounds(kLab);
    const auto at = [&](std::int32_t x, std::int32_t y) {
        return key_at_cell(app, lab.x + x, lab.y + y);
    };
    // A and B; A and pinned; B and pinned.
    const auto expect_order = [&](std::uint32_t a_and_b) {
        EXPECT(at(10, 7) == a_and_b);
        EXPECT(at(15, 4) == key::kBoxPinned);
        EXPECT(at(20, 6) == key::kBoxPinned);
    };
    expect_order(key::kBoxB);
    app.run(Command::TogglePolicy); // Grid: earlier
    expect_order(key::kBoxA);
    app.run(Command::LabPolicy); // Window: later, overriding the grid
    expect_order(key::kBoxB);
    app.run(Command::TogglePolicy); // Grid: later
    app.run(Command::LabPolicy);    // Window: earlier
    expect_order(key::kBoxA);
    app.run(Command::LabPolicy); // Window: inherit
    expect_order(key::kBoxB);
}

void check_modal(App &app)
{
    app.run(Command::Reset);
    const celg_vec2_f32 tag = center(app, key::kTagAlpha);
    const celg_vec2_f32 toolbar = center(app, button_key(Command::ToggleCells));
    click(app, button_key(Command::ToggleModal));
    EXPECT(app.modal_open());
    EXPECT(key_at(app, tag.x, tag.y) == key::kNone);
    EXPECT(key_at(app, toolbar.x, toolbar.y) == key::kNone);
    app.pointer_down(tag.x, tag.y);
    app.pointer_down(toolbar.x, toolbar.y);
    EXPECT(app.tag_clicks() == 0 && !app.show_cells());

    for (const celg_dir dir : {CELG_DIR_N, CELG_DIR_E, CELG_DIR_S, CELG_DIR_W, CELG_DIR_N}) {
        app.move_focus(dir);
        EXPECT(app.focus() == button_key(Command::Confirm) ||
               app.focus() == button_key(Command::Cancel));
    }
    app.cancel();
    EXPECT(!app.modal_open());
    EXPECT(key_at(app, tag.x, tag.y) == key::kTagAlpha);
    celg_group_id modal{};
    check(celg_grid_get_modal_group(app.grid(), &modal), "modal");
    EXPECT(celg_group_id_is_none(modal));

    app.run(Command::ToggleModal);
    app.move_focus(CELG_DIR_W);
    EXPECT(app.focus() == button_key(Command::Confirm));
    app.activate();
    EXPECT(!app.modal_open() && app.confirms() == 1);
    app.run(Command::ToggleModal);
    click(app, button_key(Command::Cancel));
    EXPECT(!app.modal_open() && app.confirms() == 1);
}

void check_navigation(App &app)
{
    app.run(Command::Reset);
    app.move_focus(CELG_DIR_E);
    EXPECT(app.focus() == button_key(Command::ToggleCells));
    app.move_focus(CELG_DIR_E);
    EXPECT(app.focus() == button_key(Command::TogglePolicy));
    app.move_focus(CELG_DIR_W);
    EXPECT(app.focus() == button_key(Command::ToggleCells));
    app.activate();
    EXPECT(app.show_cells());
    app.move_focus(CELG_DIR_S);
    EXPECT(app.focus() != button_key(Command::ToggleCells));
    app.run(Command::ToggleCells);
}

void run_all(Fonts &fonts)
{
    App app(fonts);
    check_same_cell(app);
    app.run(Command::Reset);
    check_wrapping(app);
    check_front_and_drag(app);
    check_overlap(app);
    check_modal(app);
    check_navigation(app);

    app.run(Command::Reset);
    const float before = span_of(app, key::kTagWide).pixel_rect.w;
    const bool bitmap = fonts.bitmap();
    app.run(Command::ToggleFont);
    if (fonts.has_ttf()) {
        EXPECT(fonts.bitmap() != bitmap);
        EXPECT(span_of(app, key::kTagWide).pixel_rect.w != before);
        app.run(Command::ToggleFont);
        EXPECT(fonts.bitmap() == bitmap);
    } else {
        EXPECT(fonts.bitmap());
    }
    EXPECT(span_of(app, key::kTagWide).pixel_rect.w == before);
}

} // namespace

int run_headless_smoke(const std::string &font_path)
{
    failures = 0;
    const bool ttf_ready = TTF_Init();
    {
        Fonts fonts;
        if (ttf_ready) {
            fonts.load(font_path);
        }
        fonts.use_bitmap(true);
        run_all(fonts);
        if (fonts.has_ttf()) {
            fonts.use_bitmap(false);
            run_all(fonts);
        }
        std::printf("console_ui smoke: %s (%s), %d failure(s)\n",
                    failures == 0 ? "ok" : "FAILED",
                    fonts.has_ttf() ? "bitmap and TTF" : "bitmap only", failures);
    }
    if (ttf_ready) {
        TTF_Quit();
    }
    return failures == 0 ? 0 : 1;
}

} // namespace cui
