# celg Roguelike Sample

English | [日本語](README.ja.md)

A compact C++20 roguelike demonstrating how to build a complete, mouse- and keyboard-operable game interface on top of **`celg`** (v0.4.0) while keeping all game rules and rendering strictly decoupled from the core library.

---

## Overview & Architecture

The sample separates responsibilities cleanly across modules:

| Files | Responsibility |
| --- | --- |
| `game.hpp`, `game.cpp` | Pure turn-based dungeon rules (rooms, corridors, combat, items, stairs, deterministic `splitmix64` RNG). Knows nothing about SDL or `celg`. |
| `ui.hpp`, `ui.cpp` | Builds the `celg` grid, groups, chunks, and wrapped spans; handles mouse hit-testing, hover state, and directional navigation. Stores all visuals in opaque `CellData` chunk `user_data`. |
| `renderer.hpp`, `renderer.cpp` | Gets group backgrounds and spans in hit priority order from `celg_grid_get_stack`, walks them back to front, and draws with SDL3 using either `SDL3_ttf` or the built-in bitmap atlas. |
| `bitmap_font.hpp`, `bitmap_font.cpp` | Built-in 5×7-in-8×8 monospace bitmap font covering printable ASCII (`0x20`–`0x7E`). |
| `smoke.hpp`, `smoke.cpp` | Headless automated smoke test (`--headless-smoke`) verifying layout, hit-testing, opaque popup blocking, wrapping, 2×2 enemy handling, and navigation. |
| `main.cpp` | CLI argument parsing, SDL3 window/renderer lifecycle, event loop, and `--screenshot` BMP export. |

---

## How `celg` Features Are Used

The interface uses an **80 × 30** cell grid (`12 × 24` px per cell, logical `960 × 720` px with letterboxed scaling).

### Groups & Layering

| Group | Bounds `(x, y, w, h)` | Layer | Wrap Mode | Opaque | Role |
| --- | --- | ---: | --- | --- | --- |
| Map | `(0, 0, 60, 23)` | `0` | `CELG_WRAP_NONE` | Yes | Dungeon floor, walls, stairs, items, enemies, and player. |
| Log | `(0, 23, 60, 7)` | `0` | `CELG_WRAP_CELL` | Yes | Top separator rule plus word-wrapped multi-span message log. |
| Sidebar | `(60, 0, 20, 30)` | `0` | `CELG_WRAP_NONE` | Yes | Two-row heading, stats, action buttons, legend, hovered/focused span readout, and seed. |
| Popup | Dynamic box | `10` | `CELG_WRAP_CELL` | Yes | Inventory, Help / Commands, or Game Over overlay. |

Because `celg` stores no built-in colors or styles, group backgrounds are derived from `celg_group_desc::tag` (`GroupTag`), and chunk text/colors/flags/commands travel inside `CellData` value-copied into each chunk's `user_data`.

### Phase 1 & Phase 2 Highlights

* **Word-wrapped multi-span log (`CELG_WRAP_CELL` + `celg_cursor_put_measured`)**: Each log message is stored as a single logical chunk split into per-row `celg_span`s using word-boundary measurement (`measure_words`). Hovering a log line softly brightens the entire chunk and strongly highlights the exact span under the pointer, showing `Span #<i> [<start>..<end>]` in the sidebar.
* **2×2 large enemy (`Ogre 'O'`)**: One Ogre spawns per floor as a **single `2 × 2` chunk**. Clicking or attacking any of its 4 occupied cells hits the same chunk and targets the closest cell for combat. `Renderer::draw_span` scales glyphs by `span.cell_rect.h` so `O` fills the 2×2 tile area in both TTF and bitmap modes.
* **Mixed-height heading (`CELG_LINE_ADVANCE_MAX_HEIGHT`)**: The sidebar places the 2-row-tall `ROGUELIKE` title (`2` cells wide per character) using `celg_cursor_put_cells`, letting `celg_cursor_newline` automatically advance past the taller row.
* **Opaque popup click blocking**: Open popups sit on `layer = 10` with `opaque = true`. Clicking empty padding inside a popup hits `CELG_HIT_GROUP_BACKGROUND` and swallows the click without bleeding through to the map below.
* **Directional navigation**:
  * Map movement drives 8-direction steps with `celg_nav_step_cell` scoped to the Map group.
  * Popup focus moves vertically across multi-span wrapped items using `celg_nav_move_chunk` (`CELG_NAV_SCOPE_GROUP`, `wrap = true`), updating both `focus_` and `focus_span_` from `result.span_index`. Horizontal menu moves are ignored because menus are a single column.

---

## Gameplay & Symbols

Descend through **5 floors** by reaching the stairs (`>`). Reach floor 5's stairs to win, or keep your HP above 0 while fighting enemies and collecting gear. Inventory holds up to **10** items.

| Symbol | Meaning |
| :---: | --- |
| `@` | Player |
| `#` | Wall |
| `.` | Floor |
| `>` | Stairs down (next floor / victory on floor 5) |
| `g` | Goblin (1×1 enemy) |
| `o` | Orc (1×1 enemy) |
| `O` | Ogre (2×2 large enemy, 1 per floor) |
| `!` | Potion (restores HP) |
| `$` | Gold |
| `/` | Weapon (ATK bonus when equipped) |
| `]` | Armor (DEF bonus when equipped) |

---

## Build, Run & CLI Options

Build from the repository root inside the Nix Flake dev shell (`direnv allow` or `nix develop`):

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
./build/debug/examples/roguelike/celg_roguelike
```

| Option | Description |
| --- | --- |
| `--seed N` | Unsigned decimal 64-bit RNG seed for deterministic dungeons (defaults to current time). |
| `--font PATH` | TrueType font path to try first. |
| `--bitmap` | Start using the built-in bitmap font instead of TrueType. |
| `--headless-smoke` | Run automated checks without creating a window (exits `0` on pass). |
| `--screenshot FILE.bmp` | Render the initial frame with a software renderer to a BMP file and exit. |
| `--popup inventory\|help` | Open the specified popup when used with `--screenshot`. |

### Font Lookup & Fallback

When loading TrueType fonts (`SDL3_ttf`), the renderer checks paths in this order:
1. `--font PATH`
2. `CELG_FONT_PATH` environment variable
3. `CELG_DEFAULT_FONT` environment variable (set automatically by `flake.nix`)
4. Common system monospace fonts (`Menlo.ttc`, `Monaco.ttf`, `DejaVuSansMono.ttf`, `consola.ttf`)

If no TrueType font loads, the sample automatically falls back to the built-in bitmap atlas.

---

## Controls

### Keyboard

| Action | Keys |
| --- | --- |
| Move / attack (N, S, W, E) | Arrow keys, `W`/`A`/`S`/`D`, `H`/`J`/`K`/`L`, Numpad `8`/`2`/`4`/`6` |
| Move / attack (diagonals) | `Y` (NW), `U` (NE), `B` (SW), `N` (SE), Numpad `7`/`9`/`1`/`3` |
| Wait 1 turn | `.`, Numpad `5`, `Shift+W` |
| Toggle Inventory popup | `I` |
| Toggle Help / Commands popup | `F1`, `?`, `Shift+H` |
| Switch font (`TTF <-> Bitmap`) | `F` |
| Move focus inside popup | Up / down movement keys (`celg_nav_move_chunk`, wraps) |
| Activate focused menu item | `Enter`, Numpad `Enter`, `Space` |
| Close Inventory / Help popup | `Esc` (Game Over popup stays until Restart) |
| Restart (same seed, floor 1) | `R` |
| Quit | `Q` (or close the window) |

> **Note**: Lowercase `w` and `h` move north and west (for `WASD` / `HJKL`), while `Shift+W` waits and `Shift+H` toggles Help.

### Mouse

* **Hover**: Highlights the cell/chunk under the cursor via `celg_hit_test_pixel`. For wrapped multi-span log and Help items, the whole chunk glows softly and the hovered span highlights strongly, displaying its index and element range in the sidebar.
* **Map click**: Takes one step toward the clicked tile (sliding around walls on one axis if needed). Clicking any cell of an adjacent enemy—including any of the 4 cells of a 2×2 Ogre—attacks it.
* **Sidebar buttons**: Click `[I] Inventory`, `[W] Wait`, `[F] Font`, `[H] Help`, or `[R] Restart`.
* **Popup clicks**: Click a menu/inventory item to activate it. Clicking empty padding inside an open popup is swallowed by the opaque group background. Clicking outside Inventory or Help closes it (clicking another sidebar button outside the popup also executes that button).
