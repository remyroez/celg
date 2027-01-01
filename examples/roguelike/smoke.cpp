#include "smoke.hpp"

#include "bitmap_font.hpp"
#include "renderer.hpp"
#include "ui.hpp"

#include <cstdio>
#include <set>

namespace rogue {
namespace {

int g_checks = 0;
int g_failures = 0;

#define EXPECT(cond)                                                                   \
    do {                                                                               \
        ++g_checks;                                                                    \
        if (!(cond)) {                                                                 \
            ++g_failures;                                                              \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
        }                                                                              \
    } while (false)

celg_hit_result hit_cell(const Ui &ui, int x, int y)
{
    celg_hit_result hit;
    check(celg_hit_test_cell(ui.grid(), x, y, &hit), "hit cell");
    return hit;
}

celg_rect_i32 chunk_rect(const Ui &ui, celg_chunk_id id)
{
    celg_chunk_info info{};
    check(celg_chunk_get_info(ui.grid(), id, &info), "chunk info");
    return info.cell_rect;
}

void click_cell(Ui &ui, int x, int y)
{
    ui.click((static_cast<float>(x) + 0.5f) * kCellW, (static_cast<float>(y) + 0.5f) * kCellH);
}

void click_command(Ui &ui, Command command)
{
    const celg_chunk_id id = ui.find_command(command);
    EXPECT(!celg_chunk_id_is_none(id));
    if (!celg_chunk_id_is_none(id)) {
        const celg_rect_i32 r = chunk_rect(ui, id);
        click_cell(ui, r.x, r.y);
    }
}

// An open 10x10 room with the player in the middle and nothing else.
void arena(Ui &ui)
{
    ui.game.restart();
    ui.game.enemies.clear();
    ui.game.floor_items.clear();
    for (int y = 0; y < kMapH; ++y) {
        for (int x = 0; x < kMapW; ++x) {
            const bool open = x >= 1 && x <= 10 && y >= 1 && y <= 10;
            ui.game.set_tile({x, y}, open ? Tile::Floor : Tile::Wall);
        }
    }
    ui.game.player = {5, 5};
    ui.handle(Input::Cancel);
}

bool same_dungeon(const Game &a, const Game &b)
{
    for (int y = 0; y < kMapH; ++y) {
        for (int x = 0; x < kMapW; ++x) {
            if (a.tile({x, y}) != b.tile({x, y}) ||
                (a.enemy_at({x, y}) == nullptr) != (b.enemy_at({x, y}) == nullptr)) {
                return false;
            }
        }
    }
    return a.player == b.player && a.floor_items.size() == b.floor_items.size();
}

// Every floor tile, and so the stairs, is reachable from the start.
bool connected(const Game &game)
{
    std::set<std::pair<int, int>> seen{{game.player.x, game.player.y}};
    std::vector<Pos> open{game.player};
    while (!open.empty()) {
        const Pos p = open.back();
        open.pop_back();
        for (const Pos n : {Pos{p.x + 1, p.y}, Pos{p.x - 1, p.y}, Pos{p.x, p.y + 1},
                            Pos{p.x, p.y - 1}}) {
            if (game.tile(n) != Tile::Wall && seen.insert({n.x, n.y}).second) {
                open.push_back(n);
            }
        }
    }
    int walkable = 0;
    int stairs = 0;
    for (int y = 0; y < kMapH; ++y) {
        for (int x = 0; x < kMapW; ++x) {
            walkable += game.tile({x, y}) != Tile::Wall ? 1 : 0;
            stairs += game.tile({x, y}) == Tile::Stairs ? 1 : 0;
        }
    }
    return stairs == 1 && static_cast<int>(seen.size()) == walkable;
}

void test_generation_and_hits()
{
    Ui ui(1234, true, FontMode::Ttf);
    const Game twin(1234);
    const Game other(99);
    EXPECT(same_dungeon(ui.game, twin));
    EXPECT(!same_dungeon(ui.game, other));
    for (std::uint64_t seed = 0; seed < 100; ++seed) {
        EXPECT(connected(Game(seed)));
    }
    EXPECT(celg_grid_group_count(ui.grid()) == 3);

    const Pos p = ui.game.player;
    const celg_hit_result map_hit = hit_cell(ui, p.x, p.y);
    EXPECT(map_hit.kind == CELG_HIT_CHUNK);
    EXPECT(celg_group_id_eq(map_hit.group, ui.map_group()));
    const CellData *cell = ui.data(map_hit.chunk);
    EXPECT(cell != nullptr && cell->text[0] == '@');

    celg_hit_result pixel;
    check(celg_hit_test_pixel(ui.grid(), (static_cast<float>(p.x) + 0.9f) * kCellW,
                              (static_cast<float>(p.y) + 0.1f) * kCellH, &pixel),
          "pixel hit");
    EXPECT(celg_chunk_id_eq(pixel.chunk, map_hit.chunk));
    check(celg_hit_test_pixel(ui.grid(), -1.0f, 0.0f, &pixel), "pixel hit");
    EXPECT(pixel.kind == CELG_HIT_NONE);

    for (const Command command : {Command::Inventory, Command::Wait, Command::Font,
                                  Command::Help, Command::Restart}) {
        const celg_chunk_id id = ui.find_command(command);
        const celg_rect_i32 r = chunk_rect(ui, id);
        const celg_hit_result hit = hit_cell(ui, r.x + r.w - 1, r.y);
        EXPECT(hit.kind == CELG_HIT_CHUNK && celg_chunk_id_eq(hit.chunk, id));
    }

    const celg_hit_result log_hit = hit_cell(ui, 2, kMapH + 1);
    const CellData *log_cell = ui.data(log_hit.chunk);
    EXPECT(log_cell != nullptr && log_cell->kind == CellKind::LogLine);

    // Hover is carried in user data.
    EXPECT(ui.hover((static_cast<float>(p.x) + 0.5f) * kCellW,
                    (static_cast<float>(p.y) + 0.5f) * kCellH));
    const CellData *hovered = ui.data(hit_cell(ui, p.x, p.y).chunk);
    EXPECT(hovered != nullptr && (hovered->flags & kFlagHover) != 0);
}

void test_popup_blocking()
{
    Ui ui(1234, true, FontMode::Ttf);
    click_command(ui, Command::Inventory);
    EXPECT(ui.popup() == Popup::Inventory);

    // (13, 5) is popup padding lying over the map.
    const celg_hit_result pad = hit_cell(ui, 13, 5);
    EXPECT(pad.kind == CELG_HIT_GROUP_BACKGROUND);
    EXPECT(celg_group_id_eq(pad.group, ui.popup_group()));
    const Pos before = ui.game.player;
    const int turns = ui.game.turns;
    click_cell(ui, 13, 5);
    EXPECT(ui.popup() == Popup::Inventory);
    EXPECT(ui.game.player == before && ui.game.turns == turns);

    click_cell(ui, 2, 2); // Outside: closes without moving.
    EXPECT(ui.popup() == Popup::None);
    EXPECT(ui.game.player == before && ui.game.turns == turns);
    EXPECT(celg_group_id_eq(hit_cell(ui, 13, 5).group, ui.map_group()));

    ui.handle(Input::ToggleHelp);
    EXPECT(ui.popup() == Popup::Help);
    click_command(ui, Command::Inventory); // Topmost match is the popup entry.
    EXPECT(ui.popup() == Popup::Inventory);
    ui.handle(Input::Cancel);
    EXPECT(ui.popup() == Popup::None);
}

void test_movement_combat_items()
{
    Ui ui(1234, true, FontMode::Ttf);
    for (int d = CELG_DIR_N; d <= CELG_DIR_NW; ++d) {
        arena(ui);
        std::int32_t dx = 0;
        std::int32_t dy = 0;
        check(celg_dir_delta(static_cast<celg_dir>(d), &dx, &dy), "delta");
        ui.handle(Input::Move, static_cast<celg_dir>(d));
        EXPECT((ui.game.player == Pos{5 + dx, 5 + dy}));
        EXPECT(ui.game.turns == 1);
    }

    arena(ui);
    ui.game.player = {1, 1};
    ui.handle(Input::Move, CELG_DIR_W);
    EXPECT((ui.game.player == Pos{1, 1}) && ui.game.turns == 0);
    ui.game.player = {0, 0}; // Map edge: celg reports no cell.
    ui.handle(Input::Move, CELG_DIR_NW);
    EXPECT((ui.game.player == Pos{0, 0}) && ui.game.turns == 0);

    // Clicking a far cell takes a single step towards it.
    arena(ui);
    click_cell(ui, 9, 5);
    EXPECT((ui.game.player == Pos{6, 5}));

    arena(ui);
    ui.game.enemies.push_back({EnemyKind::Goblin, {6, 5}, 8, 4, 0});
    ui.rebuild();
    ui.handle(Input::Move, CELG_DIR_E);
    EXPECT((ui.game.player == Pos{5, 5}));
    EXPECT(ui.game.enemies.size() == 1 && ui.game.enemies[0].hp == 3);
    EXPECT(ui.game.hp == ui.game.max_hp - 3);
    click_cell(ui, 6, 5); // Adjacent click attacks.
    EXPECT(ui.game.enemies.empty());

    arena(ui);
    ui.game.floor_items = {{{6, 5}, {ItemKind::Weapon, 3}},
                           {{7, 5}, {ItemKind::Potion, 12}},
                           {{8, 5}, {ItemKind::Gold, 17}},
                           {{9, 5}, {ItemKind::Armor, 2}}};
    ui.rebuild();
    for (int i = 0; i < 4; ++i) {
        ui.handle(Input::Move, CELG_DIR_E);
    }
    EXPECT(ui.game.floor_items.empty());
    EXPECT(ui.game.inventory.size() == 3 && ui.game.gold == 17);

    const int atk = ui.game.attack();
    const int def = ui.game.defense();
    ui.game.hp = 10;
    ui.handle(Input::ToggleInventory);
    ui.handle(Input::Activate); // Sword.
    EXPECT(ui.game.attack() == atk + 3 && ui.game.inventory.size() == 2);
    ui.handle(Input::Activate); // Potion.
    EXPECT(ui.game.hp == 22 && ui.game.inventory.size() == 1);
    click_command(ui, Command::UseItem); // Armor.
    EXPECT(ui.game.defense() == def + 2 && ui.game.inventory.empty());
    ui.handle(Input::Cancel);

    // Stairs advance floors; leaving the last one wins.
    arena(ui);
    ui.game.set_tile({6, 5}, Tile::Stairs);
    ui.handle(Input::Move, CELG_DIR_E);
    EXPECT(ui.game.floor == 2);
    arena(ui);
    ui.game.floor = kFinalFloor;
    ui.game.set_tile({6, 5}, Tile::Stairs);
    ui.handle(Input::Move, CELG_DIR_E);
    EXPECT(ui.game.status == Status::Won && ui.popup() == Popup::GameOver);

    arena(ui);
    ui.game.hp = 1;
    ui.game.enemies.push_back({EnemyKind::Orc, {6, 5}, 20, 9, 2});
    ui.rebuild();
    ui.handle(Input::Wait);
    EXPECT(ui.game.status == Status::Dead && ui.popup() == Popup::GameOver);
    ui.handle(Input::Cancel);
    EXPECT(ui.popup() == Popup::GameOver);
    ui.handle(Input::Activate);
    EXPECT(ui.game.status == Status::Playing && ui.popup() == Popup::None);
}

void test_focus_wrap()
{
    Ui ui(1234, true, FontMode::Ttf);
    ui.handle(Input::ToggleHelp);
    const int count = static_cast<int>(ui.popup_items().size());
    EXPECT(count == 5 && ui.focus() == 0);
    for (int i = 1; i <= count; ++i) {
        ui.handle(Input::Move, CELG_DIR_S);
        EXPECT(ui.focus() == i % count);
    }
    ui.handle(Input::Move, CELG_DIR_N);
    EXPECT(ui.focus() == count - 1);
    ui.handle(Input::Move, CELG_DIR_E); // Nothing to the side.
    EXPECT(ui.focus() == count - 1);

    // The wrap stays inside the popup group.
    celg_nav_options options = celg_nav_options_default();
    options.scope = CELG_NAV_SCOPE_GROUP;
    options.wrap = true;
    celg_nav_result result;
    check(celg_nav_move_chunk(ui.grid(), ui.popup_items().back(), CELG_DIR_S, &options, &result),
          "nav");
    EXPECT(result.found && result.wrapped);
    EXPECT(celg_chunk_id_eq(result.chunk, ui.popup_items().front()));
}

void test_font()
{
    std::set<Glyph> unique;
    for (char c = kFirstGlyph; c <= kLastGlyph; ++c) {
        const Glyph &glyph = glyph_for(c);
        unique.insert(glyph);
        for (const std::uint8_t row : glyph) {
            EXPECT(row < 32);
        }
        EXPECT((glyph == Glyph{}) == (c == ' '));
    }
    EXPECT(unique.size() == static_cast<std::size_t>(kGlyphCount));
    EXPECT(glyph_for('\n') == glyph_for('?'));

    Ui ui(1, true, FontMode::Ttf);
    ui.handle(Input::ToggleFont);
    EXPECT(ui.font_mode() == FontMode::Bitmap);
    click_command(ui, Command::Font);
    EXPECT(ui.font_mode() == FontMode::Ttf);
    Ui no_ttf(1, false, FontMode::Ttf);
    no_ttf.handle(Input::ToggleFont);
    EXPECT(no_ttf.font_mode() == FontMode::Bitmap);
}

// Software rendering into a surface needs neither a window nor a display.
void test_render()
{
    SDL_Surface *surface = SDL_CreateSurface(
        static_cast<int>(kCellW) * kGridCols, static_cast<int>(kCellH) * kGridRows,
        SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer *sdl = surface ? SDL_CreateSoftwareRenderer(surface) : nullptr;
    EXPECT(sdl != nullptr);
    if (sdl != nullptr) {
        Renderer renderer(sdl);
        EXPECT(renderer.create_bitmap_atlas());
        Ui ui(1234, false, FontMode::Bitmap);
        ui.handle(Input::ToggleInventory);
        renderer.draw(ui.grid(), ui.font_mode());
        SDL_FlushRenderer(sdl);
        Uint8 r = 0;
        Uint8 g = 0;
        Uint8 b = 0;
        // Popup padding is drawn over the map with the popup background.
        EXPECT(SDL_ReadSurfacePixel(surface, 13 * 12 + 6, 5 * 24 + 12, &r, &g, &b, nullptr));
        EXPECT(r == 36 && g == 36 && b == 62);
    }
    SDL_DestroyRenderer(sdl);
    SDL_DestroySurface(surface);
}

} // namespace

int run_headless_smoke()
{
    test_generation_and_hits();
    test_popup_blocking();
    test_movement_combat_items();
    test_focus_wrap();
    test_font();
    test_render();
    std::printf("headless smoke: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

} // namespace rogue
