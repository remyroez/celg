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
    const std::size_t n = std::min(text.size(), static_cast<std::size_t>(kGridCols));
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
        std::fprintf(stderr, "celg error %d: %s\n", static_cast<int>(status), what);
        std::abort();
    }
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

celg_group_id Ui::add_group(celg_rect_i32 bounds, GroupTag tag, int layer)
{
    celg_group_desc desc = celg_group_desc_default();
    desc.bounds = bounds;
    desc.layer = layer;
    desc.opaque = true;
    desc.tag = static_cast<std::uint64_t>(tag);
    celg_group_id id{};
    check(celg_group_create(grid_.get(), &desc, &id), "create group");
    return id;
}

celg_chunk_id Ui::add(celg_group_id group, int x, int y, int w, const CellData &cell,
                      bool interactive)
{
    celg_chunk_desc desc = celg_chunk_desc_default();
    desc.group = group;
    desc.cell_rect = {x, y, w, 1};
    desc.interactive = interactive;
    desc.user_data = &cell;
    desc.user_data_size = sizeof(cell);
    celg_chunk_id id{};
    check(celg_chunk_create(grid_.get(), &desc, &id), "create chunk");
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
    add(group, x, y, static_cast<int>(text.size()), make_cell(CellKind::Label, text, fg, bg),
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

    celg_hit_result hit;
    check(celg_hit_test_pixel(grid_.get(), mouse_x_, mouse_y_, &hit), "hover hit");
    if (hit.kind == CELG_HIT_CHUNK) {
        auto *cell =
            static_cast<CellData *>(celg_chunk_user_data_mut(grid_.get(), hit.chunk, nullptr));
        if (cell != nullptr && cell->kind != CellKind::LogLine) {
            cell->flags |= kFlagHover;
            hovered_ = hit.chunk;
        }
    }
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
            add(map_group_, x, y, 1, cell, true);
        }
    }
}

void Ui::build_sidebar()
{
    const celg_group_id side = add_group({kSideX, 0, kSideW, kGridRows}, GroupTag::Sidebar, 0);
    const auto num = [](int v) { return std::to_string(v); };

    celg_cursor cursor;
    check(celg_cursor_init(&cursor, kSideX + 1, 0, 1), "cursor init");
    const auto line = [&](std::string_view text, Rgb fg) {
        label(side, cursor.pos.x, cursor.pos.y, text, fg);
        check(celg_cursor_newline(&cursor), "cursor newline");
    };
    line("celg roguelike", kAccent);
    line("", kText);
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
        buttons_.push_back(add(side, cursor.pos.x, cursor.pos.y, kSideW - 2, cell, true));
        check(celg_cursor_newline(&cursor), "cursor newline");
        check(celg_cursor_newline(&cursor), "cursor newline");
    }
    line("@ you   > stairs", kDim);
    line("g goblin  o orc", kDim);
    line("! potion  $ gold", kDim);
    line("/ sword   ] armor", kDim);
    line("", kDim);
    line("Seed", kDim);
    // A 20-digit seed needs the sidebar's full width.
    const std::string seed = std::to_string(game.seed);
    label(side, seed.size() < kSideW ? cursor.pos.x : kSideX, cursor.pos.y, seed, kDim);
}

void Ui::build_log()
{
    const celg_group_id log_group = add_group({0, kMapH, kMapW, kGridRows - kMapH},
                                              GroupTag::Log, 0);
    label(log_group, 0, kMapH, std::string(kMapW, '-'), kDim);
    for (std::size_t i = 0; i < game.messages.size(); ++i) {
        std::string text = " " + game.messages[i];
        text.resize(kMapW, ' ');
        const bool newest = i + 1 == game.messages.size();
        add(log_group, 0, kMapH + 1 + static_cast<int>(i), kMapW,
            make_cell(CellKind::LogLine, text, newest ? kText : kDim, kLogBg), true);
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
        box = {8, 3, 44, 17};
        title = " Help / Commands";
    } else if (popup_ == Popup::GameOver) {
        box = {14, 7, 32, 7};
        title = game.status == Status::Won ? " VICTORY!" : " YOU DIED";
    }
    popup_group_ = add_group(box, GroupTag::Popup, 10);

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
        entries = {{"Close", Command::Close, -1},
                   {"Inventory", Command::Inventory, -1},
                   {"Wait one turn", Command::Wait, -1},
                   {"Toggle font", Command::Font, -1},
                   {"Restart", Command::Restart, -1}};
    } else {
        entries = {{"Restart", Command::Restart, -1}};
    }

    focus_ = std::clamp(focus_, 0, static_cast<int>(entries.size()) - 1);
    const int width = box.w - 6;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        std::string text = " " + entries[i].text;
        text.resize(static_cast<std::size_t>(width), ' ');
        CellData cell = make_cell(CellKind::MenuItem, text, kText, kButtonBg);
        cell.command = entries[i].command;
        cell.arg = entries[i].arg;
        cell.focus_index = static_cast<std::int32_t>(i);
        if (cell.focus_index == focus_) {
            cell.flags |= kFlagSelected;
        }
        popup_items_.push_back(add(popup_group_, box.x + 3, first_row + static_cast<int>(i),
                                   width, cell, true));
    }
}

void Ui::open(Popup popup)
{
    popup_ = popup;
    focus_ = 0;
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
        }
        run(cell.command, cell.arg);
    } else if (cell.kind == CellKind::MapTile) {
        step_toward({hit.cell.x, hit.cell.y});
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
    if (celg_chunk_id_eq(target, hovered_)) {
        return false;
    }
    rebuild();
    return true;
}

} // namespace rogue
