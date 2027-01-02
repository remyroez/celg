#include "app.hpp"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace cui {
namespace {

struct WindowSpec {
    GroupTag tag;
    celg_rect_i32 bounds;
    std::int32_t layer;
    celg_layout_mode layout;
    celg_wrap_mode wrap;
};

constexpr std::array<WindowSpec, kWinCount> kSpecs{{
    {GroupTag::Toolbar, {0, 0, kCols, kToolbarRows}, 5, CELG_LAYOUT_CELL_SNAP, CELG_WRAP_NONE},
    {GroupTag::Console, {1, 3, 46, 20}, 0, CELG_LAYOUT_PIXEL_CONTINUOUS, CELG_WRAP_CELL},
    {GroupTag::Lab, {48, 3, 31, 13}, 0, CELG_LAYOUT_CELL_SNAP, CELG_WRAP_NONE},
    {GroupTag::Inspector, {45, 16, 34, 16}, 0, CELG_LAYOUT_CELL_SNAP, CELG_WRAP_NONE},
    {GroupTag::Modal, {24, 11, 32, 8}, 20, CELG_LAYOUT_CELL_SNAP, CELG_WRAP_NONE},
}};

constexpr const char *kAdvanceNames[] = {"Max", "Fixed", "Snap"};
constexpr const char *kPolicyNames[] = {"Inherit", "Later", "Earlier"};

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
std::string format(const char *pattern, ...)
{
    char buffer[200];
    va_list args;
    va_start(args, pattern);
    std::vsnprintf(buffer, sizeof buffer, pattern, args);
    va_end(args);
    return buffer;
}

CellData data_of(std::uint32_t item, Command command, const std::string &text)
{
    CellData data;
    data.key = item;
    data.command = command;
    std::snprintf(data.text, sizeof data.text, "%s", text.c_str());
    return data;
}

CellData button(std::uint32_t item, Command command, const std::string &text)
{
    CellData data = data_of(item, command, text);
    data.bg = {58, 70, 104};
    data.fill = true;
    data.flags = kFlagCenter;
    return data;
}

struct MeasureContext {
    const Fonts *fonts;
    float row_width;
};

// Longest run of whole words that fits; a word wider than a row is cut.
celg_status measure_words(const void *user_data, std::size_t size, std::size_t offset,
                          std::size_t count, float available, celg_measure_result *out,
                          void *context)
{
    if (size != sizeof(CellData)) {
        return CELG_ERR_INVALID_ARG;
    }
    const auto &data = *static_cast<const CellData *>(user_data);
    const auto &ctx = *static_cast<const MeasureContext *>(context);
    const std::string_view text = std::string_view(data.text).substr(offset, count);

    const auto ink = [&](std::size_t length) {
        std::string_view run = text.substr(0, length);
        while (!run.empty() && run.back() == ' ') {
            run.remove_suffix(1);
        }
        return ctx.fonts->width(run, data.size) + 2.0f * data.pad;
    };

    std::size_t taken = 0;
    for (std::size_t end = 0; end < text.size();) {
        end = text.find(' ', end);
        end = end == std::string_view::npos ? text.size() : text.find_first_not_of(' ', end);
        end = std::min(end, text.size());
        if (ink(end) > available) {
            break;
        }
        taken = end;
    }
    if (taken == 0 && available >= ctx.row_width - 0.5f) {
        taken = 1;
        while (taken < text.size() && ink(taken + 1) <= available) {
            ++taken;
        }
    }
    out->elem_count = taken;
    if (taken != 0) {
        out->width_px = ink(taken);
        out->height_px = ctx.fonts->height(data.size);
        out->advance_x_px =
            ctx.fonts->width(text.substr(0, taken), data.size) + 2.0f * data.pad + data.gap;
    }
    return CELG_OK;
}

bool focusable(const celg_grid *grid, celg_chunk_id id, void *)
{
    const CellData *data = cell_data(grid, id);
    return data != nullptr && data->command != Command::None && data->command != Command::Drag;
}

} // namespace

void check(celg_status status, const char *what)
{
    if (status != CELG_OK) {
        std::fprintf(stderr, "celg: %s failed: %s (%d)\n", what, celg_status_name(status),
                     static_cast<int>(status));
        std::abort();
    }
}

const CellData *cell_data(const celg_grid *grid, celg_chunk_id id)
{
    std::size_t size = 0;
    const void *bytes = celg_chunk_user_data(grid, id, &size);
    return size == sizeof(CellData) ? static_cast<const CellData *>(bytes) : nullptr;
}

std::vector<celg_chunk_id> all_chunks(const celg_grid *grid)
{
    std::vector<celg_chunk_id> ids(celg_grid_chunk_count(grid));
    check(celg_grid_get_chunks(grid, ids.data(), ids.size(), nullptr), "get chunks");
    return ids;
}

std::vector<celg_span> spans_of(const celg_grid *grid, celg_chunk_id id)
{
    std::size_t total = 0;
    check(celg_chunk_get_spans(grid, id, nullptr, 0, &total), "count spans");
    std::vector<celg_span> spans(total);
    check(celg_chunk_get_spans(grid, id, spans.data(), spans.size(), nullptr), "get spans");
    return spans;
}

App::App(Fonts &fonts) : fonts_(fonts)
{
    celg_grid_config config = celg_grid_config_default();
    config.cols = kCols;
    config.rows = kRows;
    config.cell_w = kCellW;
    config.cell_h = kCellH;
    celg_grid *grid = nullptr;
    check(celg_grid_create(&config, &grid), "create grid");
    grid_.reset(grid);
    build();
}

void App::build()
{
    celg_grid_clear(grid());
    check(celg_grid_set_overlap_policy(grid(), CELG_OVERLAP_LATER_WINS), "grid policy");
    for (std::size_t w = 0; w < kWinCount; ++w) {
        const WindowSpec &spec = kSpecs[w];
        celg_group_desc desc = celg_group_desc_default();
        desc.bounds = spec.bounds;
        desc.layer = spec.layer;
        desc.opaque = true;
        desc.visible = w != kModal;
        desc.layout_mode = spec.layout;
        desc.wrap_mode = spec.wrap;
        desc.tag = static_cast<std::uint64_t>(spec.tag);
        check(celg_group_create(grid(), &desc, &windows_[w]), "create group");
    }
    rebuild_all();
}

celg_rect_i32 App::bounds(Win w) const
{
    celg_group_info info;
    check(celg_group_get_info(grid(), windows_[w], &info), "group info");
    return info.effective_bounds;
}

celg_chunk_id App::find(std::uint32_t item) const
{
    if (item == key::kNone) {
        return CELG_CHUNK_NONE; // Shared by all decorations
    }
    for (const celg_chunk_id id : all_chunks(grid())) {
        const CellData *data = cell_data(grid(), id);
        if (data != nullptr && data->key == item) {
            return id;
        }
    }
    return CELG_CHUNK_NONE;
}

celg_chunk_id App::put_cells(Win w, celg_rect_i32 local, CellData data, bool interactive)
{
    const celg_rect_i32 origin = bounds(w);
    celg_chunk_desc desc = celg_chunk_desc_default();
    desc.group = windows_[w];
    desc.cell_rect = {origin.x + local.x, origin.y + local.y, local.w, local.h};
    desc.elem_length = std::strlen(data.text);
    desc.interactive = interactive;
    desc.z_order = data.key == key::kBoxPinned ? 10 : 0;
    desc.user_data = &data;
    desc.user_data_size = sizeof data;
    celg_chunk_id id;
    check(celg_chunk_create(grid(), &desc, &id), "create chunk");
    return id;
}

void App::put_title(Win w, const char *title)
{
    CellData data = data_of(key::kTitle + static_cast<std::uint32_t>(w), Command::Drag, title);
    data.bg = w == kModal ? Rgb{130, 60, 60} : Rgb{44, 92, 120};
    data.fill = true;
    put_cells(w, {0, 0, bounds(w).w, 1}, data, true);
}

void App::rebuild(Win w)
{
    check(celg_group_clear_chunks(grid(), windows_[w]), "clear window");
    switch (w) {
    case kToolbar: build_toolbar(); break;
    case kConsole: build_console(); break;
    case kLab: build_lab(); break;
    case kInspector: build_inspector(); break;
    case kModal: build_modal(); break;
    case kWinCount: break;
    }
}

void App::rebuild_all()
{
    for (std::size_t w = 0; w < kWinCount; ++w) {
        rebuild(static_cast<Win>(w));
    }
    refresh();
}

void App::build_toolbar()
{
    celg_overlap_policy policy;
    check(celg_grid_get_overlap_policy(grid(), &policy), "grid policy");
    const struct {
        Command command;
        std::int32_t width;
        std::string label;
    } buttons[] = {
        {Command::ToggleCells, 13, show_cells_ ? "[O] Cells: ON" : "[O] Cells: OFF"},
        {Command::TogglePolicy, 14,
         policy == CELG_OVERLAP_LATER_WINS ? "[P] Grid: Later" : "[P] Grid: Earlier"},
        {Command::CycleAdvance, 15, format("[V] Advance: %s", kAdvanceNames[advance_])},
        {Command::ToggleModal, 9, "[M] Modal"},
        {Command::ToggleFont, 12, fonts_.bitmap() ? "[F] Font: BMP" : "[F] Font: TTF"},
        {Command::Reset, 9, "[R] Reset"},
    };
    std::int32_t x = 1;
    for (const auto &b : buttons) {
        const auto item = key::kButton + static_cast<std::uint32_t>(b.command);
        put_cells(kToolbar, {x, 0, b.width, 1}, button(item, b.command, b.label), true);
        x += b.width + 1;
    }
    CellData hint = data_of(key::kNone, Command::None,
                            "Arrows/WASD/HJKL: focus   Enter/Space: activate   Drag title bars   "
                            "Esc: close dialog   Q: quit");
    hint.size = 13;
    hint.fg = {150, 160, 180};
    put_cells(kToolbar, {1, 1, kCols - 2, 1}, hint, false);
}

void App::build_console()
{
    put_title(kConsole, "Proportional Console");

    const celg_rect_i32 b = bounds(kConsole);
    const celg_rect_f32 area{static_cast<float>(b.x + 1) * kCellW,
                             static_cast<float>(b.y + 1) * kCellH,
                             static_cast<float>(b.w - 2) * kCellW,
                             static_cast<float>(b.h - 1) * kCellH};
    celg_cursor cursor;
    check(celg_cursor_init_pixels(grid(), {area.x, area.y}, area, 1, CELG_WRAP_CELL, &cursor),
          "pixel cursor");
    check(celg_cursor_set_line_advance_mode(&cursor, advance_), "advance mode");
    MeasureContext context{&fonts_, area.w};

    const auto put = [&](const CellData &data, bool interactive) {
        celg_chunk_desc desc = celg_chunk_desc_default();
        desc.group = windows_[kConsole];
        desc.elem_length = std::strlen(data.text);
        desc.interactive = interactive;
        desc.user_data = &data;
        desc.user_data_size = sizeof data;
        check(celg_cursor_put_measured(grid(), &cursor, &desc, measure_words, &context, nullptr),
              "put measured");
    };
    const auto newline = [&] { check(celg_cursor_newline(&cursor), "newline"); };
    const auto text = [](std::uint32_t item, const char *value, std::uint8_t size, Rgb fg) {
        CellData data = data_of(item, Command::None, value);
        data.size = size;
        data.fg = fg;
        return data;
    };
    const auto tag = [](std::uint32_t item, const char *value, std::uint8_t size, Rgb bg,
                        float pad) {
        CellData data = data_of(item, Command::Tag, value);
        data.size = size;
        data.bg = bg;
        data.fill = true;
        data.pad = pad;
        data.gap = 6.0f;
        return data;
    };

    put(text(key::kHeading, "celg v0.3.0", 26, {255, 214, 120}), false);
    put(text(key::kNone, "  pixel-continuous", 13, {150, 160, 180}), false);
    newline();
    put(text(key::kParagraph,
             "Every run here is measured by the host and placed at sub-cell pixel positions. "
             "This paragraph is one chunk that wraps into several spans; hover it to see which "
             "span and element range you are over.",
             15, {215, 220, 230}),
        true);
    newline();

    // Two narrow tags that start in the same cell.
    CellData first = tag(key::kPairFirst, "i", 15, {150, 60, 70}, 1.0f);
    first.gap = 0.0f;
    put(first, true);
    put(tag(key::kPairSecond, "l", 15, {50, 120, 70}, 1.0f), true);
    put(text(key::kNone, "<- two tags, one cell", 13, {150, 160, 180}), false);
    newline();

    put(text(key::kNone, "Tags: ", 15, {215, 220, 230}), false);
    put(tag(key::kTagAlpha, "alpha", 15, {60, 80, 140}, 4.0f), true);
    put(tag(key::kTagWide, "MMWW wide", 18, {110, 70, 130}, 4.0f), true);
    put(tag(key::kTagTiny, "iiii.tiny", 12, {40, 110, 110}, 4.0f), true);
    put(tag(key::kTagBig, "BIG", 24, {140, 95, 40}, 4.0f), true);
    newline();

    put(text(key::kNote,
             "Small print wraps too: widths differ per glyph (ill. vs MWM), rows advance by the "
             "mode chosen with [V], and cells are only derived from the pixels.",
             12, {170, 200, 170}),
        true);
    newline();
    put(text(key::kNone,
             format("%s  (tag clicks: %d, confirms: %d)", status_.c_str(), tag_clicks_, confirms_)
                 .c_str(),
             14, {130, 220, 255}),
        false);
}

void App::build_lab()
{
    put_title(kLab, "Overlap & Priority Lab");

    celg_group_info info;
    check(celg_group_get_info(grid(), windows_[kLab], &info), "lab info");
    const std::string label = format("[Win: %s]", kPolicyNames[info.overlap_policy]);
    put_cells(kLab, {1, 1, 12, 1},
              button(key::kButton + static_cast<std::uint32_t>(Command::LabPolicy),
                     Command::LabPolicy, label),
              true);

    const auto box = [&](std::uint32_t item, celg_rect_i32 local, const char *name, Rgb bg,
                         std::uint8_t flags) {
        CellData data = data_of(item, Command::LabBox, name);
        data.bg = bg;
        data.fill = true;
        data.flags = flags;
        put_cells(kLab, local, data, true);
    };
    box(key::kBoxA, {2, 4, 14, 4}, "A: first, z=0", {150, 70, 60}, 0);
    box(key::kBoxB, {9, 6, 14, 4}, "B: second, z=0", {50, 110, 80}, kFlagBottom);
    box(key::kBoxPinned, {14, 3, 13, 4}, "Pinned z=10", {150, 120, 30}, 0);

    CellData note = data_of(key::kNone, Command::None, "A/B swap with the policy.");
    note.size = 13;
    note.fg = {170, 175, 190};
    put_cells(kLab, {1, 11, 29, 1}, note, false);
}

void App::build_inspector()
{
    put_title(kInspector, "Live Inspector");

    std::vector<std::string> lines;
    celg_cell_pos cell{};
    const bool inside = celg_pixel_to_cell(grid(), px_, py_, &cell) == CELG_OK;
    const celg_hit_result top = hit(px_, py_);
    lines.push_back(inside ? format("px (%.1f, %.1f)  cell (%d, %d)", static_cast<double>(px_),
                                    static_cast<double>(py_), cell.x, cell.y)
                           : std::string("px -  cell -"));

    constexpr const char *kKinds[] = {"none", "empty cell", "background", "chunk"};
    constexpr const char *kWindows[] = {"Toolbar", "Console", "Lab", "Inspector", "Modal", "-"};
    lines.push_back(format("hit: %s  window: %s", kKinds[top.kind], kWindows[window_of(top.group)]));

    const CellData *data = cell_data(grid(), top.chunk);
    if (data != nullptr) {
        lines.push_back(format("chunk #%u '%.18s'", top.chunk.index, data->text));
        lines.push_back(format("Span #%zu  [%zu..%zu)", top.span_index, top.elem_offset,
                               top.elem_offset + top.elem_length));
        const celg_span span = spans_of(grid(), top.chunk)[top.span_index];
        const celg_rect_f32 &p = span.pixel_rect;
        const celg_rect_i32 &c = span.cell_rect;
        lines.push_back(format("pixel_rect %.1f %.1f %.1f %.1f", static_cast<double>(p.x),
                               static_cast<double>(p.y), static_cast<double>(p.w),
                               static_cast<double>(p.h)));
        lines.push_back(format("cell_rect %d %d %d %d", c.x, c.y, c.w, c.h));
    } else {
        lines.insert(lines.end(), {"chunk -", "Span -", "pixel_rect -", "cell_rect -"});
    }

    std::size_t pixel_all = 0;
    std::size_t cell_all = 0;
    check(celg_hit_test_pixel_all(grid(), px_, py_, nullptr, 0, &pixel_all), "pixel all");
    if (inside) {
        check(celg_hit_test_cell_all(grid(), cell.x, cell.y, nullptr, 0, &cell_all), "cell all");
    }
    lines.push_back(format("pixel_all: %zu   cell_all: %zu", pixel_all, cell_all));

    const CellData *focused = cell_data(grid(), find(focus_));
    lines.push_back(format("focus: %.20s", focused != nullptr ? focused->text : "-"));
    celg_overlap_policy policy;
    check(celg_grid_get_overlap_policy(grid(), &policy), "grid policy");
    celg_group_info lab;
    check(celg_group_get_info(grid(), windows_[kLab], &lab), "lab info");
    lines.push_back(format("grid: %s   lab: %s",
                           policy == CELG_OVERLAP_LATER_WINS ? "Later" : "Earlier",
                           kPolicyNames[lab.overlap_policy]));
    lines.push_back(format("font: %s   advance: %s", fonts_.bitmap() ? "BMP" : "TTF",
                           kAdvanceNames[advance_]));
    lines.push_back(format("modal: %s   confirms: %d", modal_open_ ? "open" : "closed", confirms_));

    std::int32_t row = 1;
    for (const std::string &line : lines) {
        CellData text = data_of(key::kNone, Command::None, line);
        text.size = 14;
        put_cells(kInspector, {1, row++, bounds(kInspector).w - 2, 1}, text, false);
    }
}

void App::build_modal()
{
    put_title(kModal, "Modal Confirm Dialog");
    CellData question = data_of(key::kNone, Command::None, "Record a confirmation?");
    question.flags = kFlagCenter;
    put_cells(kModal, {1, 2, 30, 1}, question, false);
    CellData note = data_of(key::kNone, Command::None, "Everything behind is blocked.");
    note.size = 13;
    note.fg = {170, 175, 190};
    note.flags = kFlagCenter;
    put_cells(kModal, {1, 3, 30, 1}, note, false);

    const auto add = [&](Command command, std::int32_t x, const char *label) {
        const auto item = key::kButton + static_cast<std::uint32_t>(command);
        put_cells(kModal, {x, 5, 11, 2}, button(item, command, label), true);
    };
    add(Command::Confirm, 3, "Confirm");
    add(Command::Cancel, 18, "Cancel");
}

void App::refresh()
{
    const celg_hit_result top = hit(px_, py_);
    const CellData *under = cell_data(grid(), top.chunk);
    hover_ = under != nullptr ? under->key : key::kNone;
    rebuild(kInspector);
    for (const celg_chunk_id id : all_chunks(grid())) {
        auto *data = static_cast<CellData *>(celg_chunk_user_data_mut(grid(), id, nullptr));
        if (data == nullptr) {
            continue;
        }
        data->flags = static_cast<std::uint8_t>(data->flags & ~(kFlagHover | kFlagFocus));
        if (data->key != key::kNone && data->key == hover_) {
            data->flags |= kFlagHover;
        }
        if (data->key != key::kNone && data->key == focus_) {
            data->flags |= kFlagFocus;
        }
    }
}

celg_hit_result App::hit(float px, float py) const
{
    celg_hit_result result{};
    check(celg_hit_test_pixel(grid(), px, py, &result), "hit test");
    return result;
}

Win App::window_of(celg_group_id group) const
{
    for (std::size_t w = 0; w < kWinCount; ++w) {
        if (celg_group_id_eq(windows_[w], group)) {
            return static_cast<Win>(w);
        }
    }
    return kWinCount;
}

void App::pointer_move(float px, float py)
{
    px_ = px;
    py_ = py;
    celg_cell_pos cell{};
    if (dragging_ != kWinCount && celg_pixel_to_cell(grid(), std::max(px, 0.0f),
                                                     std::max(py, 0.0f), &cell) != CELG_OK) {
        // Outside the window: clamp to the last cell.
        cell.x = std::clamp(static_cast<std::int32_t>(std::floor(px / kCellW)), 0, kCols - 1);
        cell.y = std::clamp(static_cast<std::int32_t>(std::floor(py / kCellH)), 0, kRows - 1);
    }
    if (dragging_ != kWinCount) {
        celg_rect_i32 b = bounds(dragging_);
        const std::int32_t x = std::clamp(cell.x - grab_.x, 0, kCols - b.w);
        const std::int32_t y = std::clamp(cell.y - grab_.y, kToolbarRows, kRows - b.h);
        if (x != b.x || y != b.y) {
            b.x = x;
            b.y = y;
            check(celg_group_set_bounds(grid(), windows_[dragging_], b), "move window");
            rebuild(dragging_);
        }
    }
    refresh();
}

void App::pointer_down(float px, float py)
{
    px_ = px;
    py_ = py;
    const celg_hit_result top = hit(px, py);
    const Win w = window_of(top.group);
    if (w != kWinCount && w != kToolbar && w != kModal) {
        check(celg_group_bring_to_front(grid(), top.group), "bring to front");
    }
    if (const CellData *data = cell_data(grid(), top.chunk)) {
        const Command command = data->command;
        const std::uint32_t item = data->key;
        if (command == Command::Drag) {
            const celg_rect_i32 b = bounds(w);
            dragging_ = w;
            grab_ = {top.cell.x - b.x, top.cell.y - b.y};
        } else if (command != Command::None) {
            focus_ = item;
            perform(command, item);
        }
    }
    refresh();
}

void App::run(Command command)
{
    perform(command, key::kNone);
    refresh();
}

void App::perform(Command command, std::uint32_t item)
{
    switch (command) {
    case Command::None:
    case Command::Drag: break;
    case Command::ToggleCells:
        show_cells_ = !show_cells_;
        rebuild(kToolbar);
        break;
    case Command::TogglePolicy: {
        celg_overlap_policy policy;
        check(celg_grid_get_overlap_policy(grid(), &policy), "grid policy");
        check(celg_grid_set_overlap_policy(grid(), policy == CELG_OVERLAP_LATER_WINS
                                                       ? CELG_OVERLAP_EARLIER_WINS
                                                       : CELG_OVERLAP_LATER_WINS),
              "set grid policy");
        rebuild(kToolbar);
        break;
    }
    case Command::CycleAdvance:
        advance_ = static_cast<celg_line_advance_mode>((advance_ + 1) % 3);
        rebuild(kToolbar);
        rebuild(kConsole);
        break;
    case Command::ToggleModal: set_modal(!modal_open_); break;
    case Command::ToggleFont:
        if (!fonts_.has_ttf()) {
            status_ = "No TrueType font: staying on the bitmap font.";
        }
        fonts_.use_bitmap(!fonts_.bitmap());
        rebuild(kToolbar);
        rebuild(kConsole);
        break;
    case Command::Reset:
        modal_open_ = false;
        advance_ = CELG_LINE_ADVANCE_MAX_HEIGHT;
        focus_ = key::kNone;
        dragging_ = kWinCount;
        confirms_ = 0;
        tag_clicks_ = 0;
        status_ = "Reset to defaults.";
        build();
        break;
    case Command::Tag:
        if (const CellData *data = cell_data(grid(), find(item))) {
            status_ = format("Clicked '%s'.", data->text);
            ++tag_clicks_;
            rebuild(kConsole);
        }
        break;
    case Command::LabPolicy: {
        celg_group_info info;
        check(celg_group_get_info(grid(), windows_[kLab], &info), "lab info");
        check(celg_group_set_overlap_policy(
                  grid(), windows_[kLab],
                  static_cast<celg_group_overlap_policy>((info.overlap_policy + 1) % 3)),
              "lab policy");
        rebuild(kLab);
        break;
    }
    case Command::LabBox:
        if (const CellData *data = cell_data(grid(), find(item))) {
            status_ = format("Lab box '%s' was on top.", data->text);
            rebuild(kConsole);
        }
        break;
    case Command::Confirm:
        if (modal_open_) {
            ++confirms_;
            status_ = format("Confirmed (#%d).", confirms_);
            set_modal(false);
            rebuild(kConsole);
        }
        break;
    case Command::Cancel:
        if (modal_open_) {
            set_modal(false);
        }
        break;
    }
}

void App::set_modal(bool open)
{
    if (open == modal_open_) {
        return;
    }
    modal_open_ = open;
    dragging_ = kWinCount;
    check(celg_group_set_visible(grid(), windows_[kModal], open), "modal visibility");
    check(celg_grid_set_modal_group(grid(), open ? windows_[kModal] : CELG_GROUP_NONE), "modal");
    if (open) {
        focus_before_modal_ = focus_;
        focus_ = key::kButton + static_cast<std::uint32_t>(Command::Cancel);
    } else {
        focus_ = focus_before_modal_;
    }
}

void App::activate()
{
    const celg_chunk_id id = find(focus_);
    const CellData *data = cell_data(grid(), id);
    if (data == nullptr) {
        return;
    }
    celg_chunk_info info;
    check(celg_chunk_get_info(grid(), id, &info), "focus info");
    if (modal_open_ && !celg_group_id_eq(info.group, windows_[kModal])) {
        return;
    }
    const Win w = window_of(info.group);
    if (w != kToolbar && w != kModal) {
        check(celg_group_bring_to_front(grid(), info.group), "bring to front");
    }
    perform(data->command, data->key);
    refresh();
}

void App::cancel()
{
    set_modal(false);
    refresh();
}

void App::move_focus(celg_dir dir)
{
    celg_chunk_id target = CELG_CHUNK_NONE;
    const celg_chunk_id from = find(focus_);
    if (celg_chunk_id_is_none(from)) {
        const Command first = modal_open_ ? Command::Cancel : Command::ToggleCells;
        target = find(key::kButton + static_cast<std::uint32_t>(first));
    } else {
        celg_nav_options options = celg_nav_options_default();
        options.wrap = true;
        options.filter = focusable;
        celg_nav_result result;
        check(celg_nav_move_chunk(grid(), from, dir, &options, &result), "navigate");
        if (result.found) {
            target = result.chunk;
        }
    }
    if (const CellData *data = cell_data(grid(), target)) {
        focus_ = data->key;
        const celg_rect_f32 r = spans_of(grid(), target).front().pixel_rect;
        px_ = r.x + r.w / 2.0f;
        py_ = r.y + r.h / 2.0f;
    }
    refresh();
}

} // namespace cui
