#include "ui.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <type_traits>

namespace rogue {
namespace {

static_assert(std::is_trivially_copyable_v<CellData>);

constexpr Rgb kBlack{0, 0, 0};
constexpr Rgb kText{210, 210, 210};
constexpr Rgb kDim{130, 130, 140};
constexpr Rgb kAccent{255, 210, 90};
constexpr Rgb kPanel{22, 22, 32};
constexpr Rgb kLogBg{14, 14, 18};
constexpr Rgb kPopupBg{36, 36, 62};
constexpr Rgb kButtonBg{48, 48, 72};

constexpr int kSideX = kMapW;
constexpr int kSideW = kGridCols - kMapW;

CellData make_cell(CellKind kind, std::string_view text, Rgb fg, Rgb bg)
{
    CellData data;
    data.kind = kind;
    data.fg = fg;
    data.bg = bg;
    const std::size_t n = std::min(text.size(), kTextCapacity);
    std::copy_n(text.begin(), n, data.text);
    return data;
}

int sign(int v) { return (v > 0) - (v < 0); }

celg_dir dir_from_delta(int dx, int dy)
{
    for (int d = CELG_DIR_N; d <= CELG_DIR_NW; ++d) {
        const auto dir = static_cast<celg_dir>(d);
        std::int32_t x = 0;
        std::int32_t y = 0;
        check(celg_dir_delta(dir, &x, &y), "dir delta");
        if (x == dx && y == dy) {
            return dir;
        }
    }
    return CELG_DIR_N;
}

} // namespace

void check(celg_status status, const char *what)
{
    if (status != CELG_OK) {
        std::fprintf(stderr, "celg error %s (%d): %s\n", celg_status_name(status),
                     static_cast<int>(status), what);
        std::abort();
    }
}

std::size_t wrap_take(std::string_view rest, int cols, int row_cols)
{
    if (cols <= 0) {
        return 0;
    }
    const auto width = static_cast<std::size_t>(cols);
    if (rest.size() <= width) {
        return rest.size();
    }
    // A space just past the edge is swallowed by this row.
    const std::size_t space = rest.rfind(' ', width);
    if (space != std::string_view::npos) {
        return space + 1;
    }
    const std::size_t word = std::min(rest.find(' '), rest.size());
    if (cols < row_cols && word <= static_cast<std::size_t>(row_cols)) {
        return 0; // The word fits on a fresh row.
    }
    return width;
}

celg_status measure_words(const void *user_data, std::size_t user_data_size,
                          std::size_t elem_offset, std::size_t elem_count,
                          float available_width_px, celg_measure_result *out_result, void *ctx)
{
    if (user_data_size != sizeof(CellData) || ctx == nullptr) {
        return CELG_ERR_INVALID_ARG;
    }
    const auto &cell = *static_cast<const CellData *>(user_data);
    const auto &wrap = *static_cast<const WrapContext *>(ctx);
    const std::string_view text(cell.text);
    if (elem_offset > text.size() || elem_count > text.size() - elem_offset) {
        return CELG_ERR_INVALID_ARG;
    }
    const float fit = std::min(available_width_px / kCellW, static_cast<float>(kTextCapacity));
    const int cols = static_cast<int>(fit);
    const std::size_t take =
        wrap_take(text.substr(elem_offset, elem_count), cols, wrap.row_cols);
    const int used = wrap.fill_row ? cols : std::min(cols, static_cast<int>(take));
    out_result->elem_count = take;
    out_result->width_px = static_cast<float>(used) * kCellW;
    out_result->height_px = kCellH;
    return CELG_OK;
}

std::vector<celg_chunk_id> all_chunks(const celg_grid *grid)
{
    std::vector<celg_chunk_id> ids(celg_grid_chunk_count(grid));
    check(celg_grid_get_chunks(grid, ids.data(), ids.size(), nullptr), "get chunks");
    return ids;
}

Ui::Ui(std::uint64_t seed, bool ttf_available, FontMode font)
    : game(seed),
      font_(ttf_available ? font : FontMode::Bitmap),
      ttf_available_(ttf_available)
{
    celg_grid_config config = celg_grid_config_default();
    config.cols = kGridCols;
    config.rows = kGridRows;
    config.cell_w = kCellW;
    config.cell_h = kCellH;
    celg_grid *grid = nullptr;
    check(celg_grid_create(&config, &grid), "create grid");
    grid_.reset(grid);
    rebuild();
}

const CellData *Ui::data(celg_chunk_id id) const
{
    std::size_t size = 0;
    const void *bytes = celg_chunk_user_data(grid_.get(), id, &size);
    return size == sizeof(CellData) ? static_cast<const CellData *>(bytes) : nullptr;
}

celg_chunk_id Ui::find_command(Command command) const
{
    for (const auto *list : {&popup_items_, &buttons_}) {
        for (const celg_chunk_id id : *list) {
            const CellData *cell = data(id);
            if (cell != nullptr && cell->command == command) {
                return id;
            }
        }
    }
    return CELG_CHUNK_NONE;
}

celg_group_id Ui::add_group(celg_rect_i32 bounds, GroupTag tag, int layer, celg_wrap_mode wrap)
{
    celg_group_desc desc = celg_group_desc_default();
    desc.bounds = bounds;
    desc.layer = layer;
    desc.opaque = true;
    desc.wrap_mode = wrap;
    desc.tag = static_cast<std::uint64_t>(tag);
    celg_group_id id{};
    check(celg_group_create(grid_.get(), &desc, &id), "create group");
    return id;
}

celg_chunk_id Ui::add(celg_group_id group, celg_rect_i32 rect, const CellData &cell,
                      bool interactive)
{
    celg_chunk_desc desc = celg_chunk_desc_default();
    desc.group = group;
    desc.cell_rect = rect;
    desc.elem_length = std::string_view(cell.text).size();
    desc.interactive = interactive;
    desc.user_data = &cell;
    desc.user_data_size = sizeof(cell);
    celg_chunk_id id{};
    check(celg_chunk_create(grid_.get(), &desc, &id), "create chunk");
    return id;
}

// One logical chunk, split into a span per row. Ends the cursor's row.
celg_chunk_id Ui::put_wrapped(celg_cursor &cursor, celg_group_id group, const CellData &cell,
                              WrapContext context)
{
    celg_chunk_desc desc = celg_chunk_desc_default();
    desc.group = group;
    desc.elem_length = std::string_view(cell.text).size();
    desc.user_data = &cell;
    desc.user_data_size = sizeof(cell);
    celg_chunk_id id{};
    check(celg_cursor_put_measured(grid_.get(), &cursor, &desc, measure_words, &context, &id),
          "put measured");
    check(celg_cursor_newline(&cursor), "cursor newline");
    return id;
}

void Ui::label(celg_group_id group, int x, int y, std::string_view text, Rgb fg)
{
    if (text.empty()) {
        return;
    }
    celg_group_info info;
    check(celg_group_get_info(grid_.get(), group, &info), "group info");
    const Rgb bg = info.tag == static_cast<std::uint64_t>(GroupTag::Popup) ? kPopupBg
                   : info.tag == static_cast<std::uint64_t>(GroupTag::Log) ? kLogBg
                                                                           : kPanel;
    add(group, {x, y, static_cast<int>(text.size()), 1}, make_cell(CellKind::Label, text, fg, bg),
        false);
}

void Ui::rebuild()
{
    celg_grid_clear(grid_.get());
    buttons_.clear();
    popup_items_.clear();
    popup_group_ = CELG_GROUP_NONE;
    hovered_ = CELG_CHUNK_NONE;

    if (game.status != Status::Playing && popup_ != Popup::GameOver) {
        popup_ = Popup::GameOver;
        focus_ = 0;
    } else if (game.status == Status::Playing && popup_ == Popup::GameOver) {
        popup_ = Popup::None;
    }

    build_map();
    build_sidebar();
    build_log();
    build_popup();
    apply_hover();
}

void Ui::apply_hover()
{
    celg_hit_result hit;
    check(celg_hit_test_pixel(grid_.get(), mouse_x_, mouse_y_, &hit), "hover hit");
    span_info_.clear();
    const auto describe = [](std::size_t index, std::size_t offset, std::size_t length) {
        return "Span #" + std::to_string(index) + " [" + std::to_string(offset) + ".." +
               std::to_string(offset + length - 1) + "]";
    };
    if (hit.kind == CELG_HIT_CHUNK) {
        auto *cell =
            static_cast<CellData *>(celg_chunk_user_data_mut(grid_.get(), hit.chunk, nullptr));
        if (cell != nullptr) {
            cell->flags |= kFlagHover;
            cell->hover_span = static_cast<std::int32_t>(hit.span_index);
            hovered_ = hit.chunk;
            hovered_span_ = hit.span_index;
            if (cell->kind == CellKind::LogLine || cell->kind == CellKind::MenuItem) {
                span_info_ = describe(hit.span_index, hit.elem_offset, hit.elem_length);
            }
        }
    }
    // Without a hovered span, show the one keyboard focus is on.
    if (span_info_.empty() && popup_ != Popup::None && !popup_items_.empty()) {
        const celg_chunk_id item = popup_items_[static_cast<std::size_t>(focus_)];
        std::size_t total = 0;
        check(celg_chunk_get_spans(grid_.get(), item, nullptr, 0, &total), "count spans");
        std::vector<celg_span> spans(total);
        check(celg_chunk_get_spans(grid_.get(), item, spans.data(), spans.size(), nullptr),
              "get spans");
        focus_span_ = std::min(focus_span_, total - 1);
        span_info_ = describe(focus_span_, spans[focus_span_].elem_offset,
                              spans[focus_span_].elem_length);
    }
    label(sidebar_group_, kSideX + 1, span_info_row_, span_info_, kAccent);
}

void Ui::build_map()
{
    map_group_ = add_group({0, 0, kMapW, kMapH}, GroupTag::Map, 0);
    for (int y = 0; y < kMapH; ++y) {
        for (int x = 0; x < kMapW; ++x) {
            const Pos p{x, y};
            char glyph = '.';
            Rgb fg{90, 90, 100};
            std::uint8_t flags = 0;
            if (game.tile(p) == Tile::Wall) {
                glyph = '#';
                fg = {120, 100, 80};
            } else if (game.tile(p) == Tile::Stairs) {
                glyph = '>';
                fg = {120, 220, 255};
                flags = kFlagBold;
            }
            const auto item = std::ranges::find(game.floor_items, p, &FloorItem::pos);
            if (item != game.floor_items.end()) {
                switch (item->item.kind) {
                case ItemKind::Potion: glyph = '!'; fg = {255, 110, 200}; break;
                case ItemKind::Gold: glyph = '$'; fg = kAccent; break;
                case ItemKind::Weapon: glyph = '/'; fg = {190, 220, 255}; break;
                case ItemKind::Armor: glyph = ']'; fg = {190, 220, 255}; break;
                }
                flags = kFlagBold;
            }
            if (const Enemy *enemy = game.enemy_at(p)) {
                if (enemy->size() > 1) {
                    continue; // One big chunk, added below.
                }
                const bool orc = enemy->kind == EnemyKind::Orc;
                glyph = orc ? 'o' : 'g';
                fg = orc ? Rgb{255, 90, 70} : Rgb{120, 220, 90};
                flags = kFlagBold;
            }
            if (p == game.player) {
                glyph = '@';
                fg = {255, 255, 255};
                flags = kFlagBold;
            }
            CellData cell = make_cell(CellKind::MapTile, std::string_view(&glyph, 1), fg, kBlack);
            cell.flags = flags;
            add(map_group_, {x, y, 1, 1}, cell, true);
        }
    }
    for (const Enemy &enemy : game.enemies) {
        if (enemy.size() > 1) {
            CellData cell = make_cell(CellKind::MapTile, "O", {255, 160, 50}, {60, 20, 10});
            cell.flags = kFlagBold;
            add(map_group_, {enemy.pos.x, enemy.pos.y, enemy.size(), enemy.size()}, cell, true);
        }
    }
}

void Ui::build_sidebar()
{
    const celg_group_id side = add_group({kSideX, 0, kSideW, kGridRows}, GroupTag::Sidebar, 0);
    sidebar_group_ = side;
    const auto num = [](int v) { return std::to_string(v); };

    celg_cursor cursor;
    check(celg_cursor_init(&cursor, kSideX + 1, 0, 1), "cursor init");
    const auto line = [&](std::string_view text, Rgb fg) {
        label(side, cursor.pos.x, cursor.pos.y, text, fg);
        check(celg_cursor_newline(&cursor), "cursor newline");
    };
    // A two-row heading; the cursor tracks the row height for the newline.
    check(celg_cursor_set_line_advance_mode(&cursor, CELG_LINE_ADVANCE_MAX_HEIGHT),
          "advance mode");
    const CellData heading = make_cell(CellKind::Label, "ROGUELIKE", kAccent, kPanel);
    celg_chunk_desc desc = celg_chunk_desc_default();
    desc.group = side;
    desc.elem_length = std::string_view(heading.text).size();
    desc.interactive = false;
    desc.user_data = &heading;
    desc.user_data_size = sizeof(heading);
    // Each character of a two-row chunk is two cells wide.
    check(celg_cursor_put_cells(grid_.get(), &cursor, &desc,
                                static_cast<int>(desc.elem_length) * 2, 2, &heading_),
          "put heading");
    check(celg_cursor_newline(&cursor), "cursor newline");
    heading_next_row_ = cursor.pos.y;
    line("celg v" + num(CELG_VERSION_MAJOR) + "." + num(CELG_VERSION_MINOR) + "." +
             num(CELG_VERSION_PATCH) + " demo",
         kDim);
    line("Floor " + num(game.floor) + "/" + num(kFinalFloor), kText);
    line("HP    " + num(game.hp) + "/" + num(game.max_hp), kText);
    line("ATK   " + num(game.attack()), kText);
    line("DEF   " + num(game.defense()), kText);
    line("Gold  " + num(game.gold), kText);
    line("Turns " + num(game.turns), kText);
    line(font_ == FontMode::Ttf ? "Font  TTF" : "Font  Bitmap", kText);
    line("", kText);

    struct Button {
        const char *text;
        Command command;
    };
    for (const Button &button : {Button{"[I] Inventory", Command::Inventory},
                                 Button{"[W] Wait", Command::Wait},
                                 Button{"[F] Font", Command::Font},
                                 Button{"[H] Help", Command::Help},
                                 Button{"[R] Restart", Command::Restart}}) {
        std::string text = button.text;
        text.resize(kSideW - 2, ' ');
        CellData cell = make_cell(CellKind::Button, text, kText, kButtonBg);
        cell.command = button.command;
        buttons_.push_back(
            add(side, {cursor.pos.x, cursor.pos.y, kSideW - 2, 1}, cell, true));
        check(celg_cursor_newline(&cursor), "cursor newline");
        check(celg_cursor_newline(&cursor), "cursor newline");
    }
    line("@ you   > stairs", kDim);
    line("g goblin  o orc", kDim);
    line("O ogre (2x2)", kDim);
    line("! potion  $ gold", kDim);
    line("/ sword   ] armor", kDim);
    span_info_row_ = cursor.pos.y;
    line("", kDim);
    line("Seed", kDim);
    // A 20-digit seed needs the sidebar's full width.
    const std::string seed = std::to_string(game.seed);
    label(side, seed.size() < kSideW ? cursor.pos.x : kSideX, cursor.pos.y, seed, kDim);
}

void Ui::build_log()
{
    const int rows = kGridRows - kMapH;
    log_group_ = add_group({0, kMapH, kMapW, rows}, GroupTag::Log, 0, CELG_WRAP_CELL);
    label(log_group_, 0, kMapH, std::string(kMapW, '-'), kDim);

    celg_cursor cursor;
    check(celg_cursor_init_in_group(grid_.get(), log_group_, 1, &cursor), "log cursor");
    // Below the rule, one column in.
    check(celg_cursor_set_origin(&cursor, 1, kMapH + 1), "log origin");
    const WrapContext context{kMapW - 1, false};

    // Keep the newest messages that fit whole.
    std::size_t first = game.messages.size();
    for (int used = 0; first > 0; --first) {
        std::string_view rest = game.messages[first - 1];
        rest = rest.substr(0, kTextCapacity);
        while (!rest.empty()) {
            rest.remove_prefix(wrap_take(rest, context.row_cols, context.row_cols));
            ++used;
        }
        if (used > rows - 1) {
            break;
        }
    }
    for (std::size_t i = first; i < game.messages.size(); ++i) {
        if (game.messages[i].empty()) {
            continue;
        }
        const bool newest = i + 1 == game.messages.size();
        put_wrapped(cursor, log_group_,
                    make_cell(CellKind::LogLine, game.messages[i], newest ? kText : kDim, kLogBg),
                    context);
    }
}

void Ui::build_popup()
{
    if (popup_ == Popup::None) {
        return;
    }
    celg_rect_i32 box{12, 3, 36, 17};
    std::string title = " Inventory";
    if (popup_ == Popup::Help) {
        box = {8, 1, 44, 21};
        title = " Help / Commands";
    } else if (popup_ == Popup::GameOver) {
        box = {14, 7, 32, 7};
        title = game.status == Status::Won ? " VICTORY!" : " YOU DIED";
    }
    popup_group_ = add_group(box, GroupTag::Popup, 10, CELG_WRAP_CELL);

    const std::string edge = "+" + std::string(static_cast<std::size_t>(box.w - 2), '-') + "+";
    label(popup_group_, box.x, box.y, edge, kAccent);
    label(popup_group_, box.x, box.y + box.h - 1, edge, kAccent);
    for (int y = box.y + 1; y < box.y + box.h - 1; ++y) {
        label(popup_group_, box.x, y, "|", kAccent);
        label(popup_group_, box.x + box.w - 1, y, "|", kAccent);
    }
    label(popup_group_, box.x + 2, box.y + 1, title, kAccent);

    struct Entry {
        std::string text;
        Command command;
        int arg;
    };
    std::vector<Entry> entries;
    int first_row = box.y + 3;

    if (popup_ == Popup::Inventory) {
        for (std::size_t i = 0; i < game.inventory.size(); ++i) {
            entries.push_back({item_name(game.inventory[i]), Command::UseItem,
                               static_cast<int>(i)});
        }
        entries.push_back({"Close", Command::Close, -1});
        label(popup_group_, box.x + 3, box.y + box.h - 2, "Enter: use/equip  Esc: close",
              kDim);
    } else if (popup_ == Popup::Help) {
        int y = first_row;
        for (const char *text : {"Move   arrows wasd hjkl, diagonals yubn",
                                 "Wait   . or Shift+W",
                                 "Help   ? F1 or Shift+H",
                                 "Keys   i pack  f font  r restart  q quit",
                                 "Menus  move to pick, Enter/Space, Esc",
                                 "Mouse  click map to step or attack"}) {
            label(popup_group_, box.x + 2, y++, text, kText);
        }
        first_row = y + 1;
        entries = {
            {"Close: go back to the dungeon without spending a turn.", Command::Close, -1},
            {"Inventory: drink potions and equip the swords or armor you found.",
             Command::Inventory, -1},
            {"Wait one turn and let the monsters come to you.", Command::Wait, -1},
            {"Toggle font between TrueType and bitmap.", Command::Font, -1},
            {"Restart the same seed from floor one.", Command::Restart, -1}};
    } else {
        entries = {{"Restart", Command::Restart, -1}};
    }

    focus_ = std::clamp(focus_, 0, static_cast<int>(entries.size()) - 1);
    const int width = box.w - 6;
    celg_cursor cursor;
    check(celg_cursor_init_in_group(grid_.get(), popup_group_, 1, &cursor), "popup cursor");
    check(celg_cursor_set_origin(&cursor, box.x + 3, first_row), "popup origin");
    check(celg_cursor_set_bounds(&cursor, {box.x + 3, first_row, width, box.h}), "popup bounds");
    for (std::size_t i = 0; i < entries.size(); ++i) {
        CellData cell = make_cell(CellKind::MenuItem, entries[i].text, kText, kButtonBg);
        cell.command = entries[i].command;
        cell.arg = entries[i].arg;
        cell.focus_index = static_cast<std::int32_t>(i);
        if (cell.focus_index == focus_) {
            cell.flags |= kFlagSelected;
        }
        popup_items_.push_back(put_wrapped(cursor, popup_group_, cell, {width, true}));
    }
}

void Ui::open(Popup popup)
{
    popup_ = popup;
    focus_ = 0;
    focus_span_ = 0;
}

void Ui::run(Command command, int arg)
{
    const bool playing = game.status == Status::Playing;
    switch (command) {
    case Command::None:
        break;
    case Command::UseItem:
        game.use_item(static_cast<std::size_t>(arg));
        break;
    case Command::Inventory:
        if (playing) {
            open(popup_ == Popup::Inventory ? Popup::None : Popup::Inventory);
        }
        break;
    case Command::Help:
        if (playing) {
            open(popup_ == Popup::Help ? Popup::None : Popup::Help);
        }
        break;
    case Command::Wait:
        open(Popup::None);
        game.wait_turn();
        break;
    case Command::Font:
        if (ttf_available_) {
            font_ = font_ == FontMode::Ttf ? FontMode::Bitmap : FontMode::Ttf;
        } else {
            game.log("No TrueType font loaded; using the bitmap font.");
        }
        break;
    case Command::Restart:
        game.restart();
        open(Popup::None);
        break;
    case Command::Close:
        open(Popup::None);
        break;
    }
}

void Ui::move(celg_dir dir)
{
    celg_nav_options options = celg_nav_options_default();
    options.scope = CELG_NAV_SCOPE_GROUP;
    options.group = map_group_;
    celg_nav_result result;
    check(celg_nav_step_cell(grid_.get(), {game.player.x, game.player.y}, dir, &options, &result),
          "step cell");
    if (result.found) {
        game.try_move({result.cell.x, result.cell.y});
    }
}

void Ui::step_toward(Pos target)
{
    const int dx = sign(target.x - game.player.x);
    const int dy = sign(target.y - game.player.y);
    if (dx == 0 && dy == 0) {
        return;
    }
    // Prefer the direct step, then slide along one axis if a wall is in the way.
    for (const Pos step : {Pos{dx, dy}, Pos{dx, 0}, Pos{0, dy}}) {
        const Pos next{game.player.x + step.x, game.player.y + step.y};
        if (next != game.player && (game.tile(next) != Tile::Wall)) {
            move(dir_from_delta(step.x, step.y));
            return;
        }
    }
    move(dir_from_delta(dx, dy)); // Blocked: report the wall.
}

void Ui::move_focus(celg_dir dir)
{
    // Menus are a single column. A wrapping E/W search would jump to another
    // row (spec 8.3 shifts the origin sideways), so only N/S move the focus.
    if (popup_items_.empty() || (dir != CELG_DIR_N && dir != CELG_DIR_S)) {
        return;
    }
    celg_nav_options options = celg_nav_options_default();
    options.scope = CELG_NAV_SCOPE_GROUP;
    options.wrap = true;
    celg_nav_result result;
    check(celg_nav_move_chunk(grid_.get(), popup_items_[static_cast<std::size_t>(focus_)], dir,
                              &options, &result),
          "move focus");
    if (result.found) {
        if (const CellData *cell = data(result.chunk)) {
            focus_ = cell->focus_index;
            focus_span_ = result.span_index;
        }
    }
}

void Ui::handle(Input input, celg_dir dir)
{
    const bool in_popup = popup_ != Popup::None;
    switch (input) {
    case Input::Move:
        if (in_popup) {
            move_focus(dir);
        } else {
            move(dir);
        }
        break;
    case Input::Wait:
        if (!in_popup) {
            run(Command::Wait, -1);
        }
        break;
    case Input::ToggleInventory: run(Command::Inventory, -1); break;
    case Input::ToggleHelp: run(Command::Help, -1); break;
    case Input::ToggleFont: run(Command::Font, -1); break;
    case Input::Restart: run(Command::Restart, -1); break;
    case Input::Cancel:
        if (popup_ != Popup::GameOver) {
            open(Popup::None);
        }
        break;
    case Input::Activate:
        if (in_popup && !popup_items_.empty()) {
            if (const CellData *cell = data(popup_items_[static_cast<std::size_t>(focus_)])) {
                const CellData copy = *cell;
                run(copy.command, copy.arg);
            }
        }
        break;
    }
    rebuild();
}

void Ui::click(float px, float py)
{
    mouse_x_ = px;
    mouse_y_ = py;
    celg_hit_result hit;
    check(celg_hit_test_pixel(grid_.get(), px, py, &hit), "click hit");
    if (hit.kind == CELG_HIT_NONE) {
        return;
    }

    CellData cell;
    if (hit.kind == CELG_HIT_CHUNK) {
        if (const CellData *stored = data(hit.chunk)) {
            cell = *stored;
        }
    }

    if (popup_ != Popup::None && !celg_group_id_eq(hit.group, popup_group_)) {
        // Outside the popup: close it. Sidebar buttons still act.
        const Popup was = popup_;
        if (was != Popup::GameOver) {
            open(Popup::None);
        }
        const bool own_toggle = (was == Popup::Inventory && cell.command == Command::Inventory) ||
                                (was == Popup::Help && cell.command == Command::Help);
        if (cell.kind == CellKind::Button && !own_toggle) {
            run(cell.command, cell.arg);
        }
    } else if (cell.kind == CellKind::Button || cell.kind == CellKind::MenuItem) {
        if (cell.kind == CellKind::MenuItem) {
            focus_ = cell.focus_index;
            focus_span_ = hit.span_index;
        }
        run(cell.command, cell.arg);
    } else if (cell.kind == CellKind::MapTile) {
        const Pos target{hit.cell.x, hit.cell.y};
        const Enemy *enemy = game.enemy_at(target);
        const Pos near = enemy != nullptr ? enemy->nearest(game.player) : target;
        // Any cell of an adjacent enemy attacks it, even a far corner.
        if (enemy != nullptr && std::abs(near.x - game.player.x) <= 1 &&
            std::abs(near.y - game.player.y) <= 1) {
            game.try_move(near);
        } else {
            step_toward(target);
        }
    }
    // Anything else, including opaque popup padding, swallows the click.
    rebuild();
}

bool Ui::hover(float px, float py)
{
    mouse_x_ = px;
    mouse_y_ = py;
    celg_hit_result hit;
    check(celg_hit_test_pixel(grid_.get(), px, py, &hit), "hover hit");
    const celg_chunk_id target = hit.kind == CELG_HIT_CHUNK ? hit.chunk : CELG_CHUNK_NONE;
    if (celg_chunk_id_eq(target, hovered_) &&
        (celg_chunk_id_is_none(target) || hit.span_index == hovered_span_)) {
        return false;
    }
    rebuild();
    return true;
}

} // namespace rogue
