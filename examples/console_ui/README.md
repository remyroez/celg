# celg Console UI Sample

English | [日本語](README.ja.md)

A C++20 retro multi-window console built on **`celg`** (v0.3.0): proportional text placed at sub-cell pixel positions, overlapping and draggable windows, overlap priority controls, a modal dialog and a live hit-test inspector.

---

## Overview & Architecture

| Files | Responsibility |
| --- | --- |
| `app.hpp`, `app.cpp` | Builds the grid, windows and chunks; handles hit-testing, dragging, commands, modal state and focus navigation. Draws nothing. |
| `renderer.hpp`, `renderer.cpp` | Draws groups and spans back to front in the library's hit priority order, plus the cell overlay. |
| `fonts.hpp`, `fonts.cpp` | Proportional text metrics from `SDL3_ttf` or the bitmap atlas; used by the `celg_measure_fn` and the renderer. |
| `bitmap_font.hpp`, `bitmap_font.cpp` | Built-in variable-width ASCII font (5×7 shapes trimmed per glyph, 7 columns for `M W m w`). |
| `smoke.hpp`, `smoke.cpp` | Headless automated checks (`--headless-smoke`, CTest `console_ui_smoke`). |
| `main.cpp` | CLI parsing, SDL3 lifecycle, event loop and `--screenshot` export. |

`celg` stores no visual attributes. Window colors come from `celg_group_desc::tag` (`GroupTag`); chunk text, colors, font size, flags and commands are a `CellData` value copied into `user_data`. Because moving a window or changing fonts rebuilds its chunks, focus and hover are tracked by a stable `CellData::key` rather than by chunk handle.

### Draw order

Visual stacking has to match hit-testing when policies change, so the renderer sorts spans by the mirror image of `docs/spec.md` §7.2: `layer`; window `order_seq` (reversed when the grid is `EARLIER_WINS`); background before chunks; `z_order`; chunk `order_seq` and `span_index` (both reversed when the window's effective policy is `EARLIER_WINS`); chunk index.

---

## Windows

The grid is **80 × 32** cells of `12 × 24` px (logical `960 × 768`, letterboxed).

| Window | Layer | Shows |
| --- | ---: | --- |
| Top control bar | `5` | Clickable toolbar, pinned over the top two rows. |
| Proportional Console | `0` | `CELG_LAYOUT_PIXEL_CONTINUOUS` + `CELG_WRAP_CELL`: mixed sizes, multi-span paragraphs, clickable tags, and two tags (`i`, `l`) that start in the same cell. |
| Overlap & Priority Lab | `0` | Boxes A and B (`z_order = 0`) and a pinned box (`z_order = 10`), with a per-window overlap policy button. |
| Live Inspector | `0` | Probed pixel and cell, hit result, span range, `pixel_rect`, `cell_rect`, `pixel_all` vs `cell_all` counts, and current state. |
| Modal Confirm Dialog | `20` | Hidden until opened; `celg_grid_set_modal_group` blocks everything below it, including the toolbar. |

## `celg` v0.3.0 features showcased

* `celg_cursor_init_pixels` + `celg_cursor_put_measured` with real proportional widths and `advance_x_px`.
* All three `celg_line_advance_mode` values: switch with `A` and watch the rows below the large heading.
* Pixel-exact `celg_hit_test_pixel` versus cell-based `celg_hit_test_cell_all`.
* Grid and per-group overlap policies, `z_order`, `celg_group_bring_to_front`.
* Modal groups and `celg_nav_move_chunk` focus navigation.

Note that the grid policy also orders windows against each other: with `Grid: Earlier`, bringing a window to the front sends it behind the others. The Lab's per-window policy only affects chunks inside the Lab.

---

## Build, Run & CLI Options

From the repository root, inside the Nix Flake dev shell (`direnv allow` or `nix develop`):

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
./build/debug/examples/console_ui/celg_console_ui
```

| Option | Description |
| --- | --- |
| `--font PATH` | TrueType font to try first. |
| `--bitmap` | Start with the built-in proportional bitmap font. |
| `--headless-smoke` | Run automated checks without a window (exits `0` on pass). |
| `--screenshot FILE.bmp` | Render with the software renderer to a BMP file and exit. |
| `--modal` | With `--screenshot`, open the modal dialog. |
| `--cells` | With `--screenshot`, show the cell overlay. |

### Font lookup

1. `--font PATH`
2. `CELG_PROPORTIONAL_FONT`
3. `CELG_FONT_PATH`
4. `DejaVuSans.ttf` in the directory of `CELG_DEFAULT_FONT`
5. `CELG_DEFAULT_FONT`
6. System fonts (`Helvetica.ttc`, `Menlo.ttc`, `DejaVuSans.ttf`, `DejaVuSansMono.ttf`)

If none loads, the sample uses the bitmap font.

---

## Controls

### Keyboard

| Action | Keys |
| --- | --- |
| Move focus | Arrow keys, `W` `S` `D`, `H` `J` `K` `L`, `Shift+A` |
| Activate focused button, tag or box | `Enter`, `Space` |
| Toggle cell overlay | `O` |
| Toggle grid overlap policy | `P` |
| Cycle line advance mode | `A` |
| Open / close modal dialog | `M` |
| Toggle TTF / bitmap font | `F` |
| Reset windows, policies, modal, advance mode and counters | `R` |
| Close modal dialog | `Esc` |
| Quit | `Q` or close the window |

`A` is the advance mode shortcut, so it does not move focus left as `WASD` would suggest; use `Left`, `H` or `Shift+A`. The shortcuts keep working while the dialog is open.

### Mouse

* **Hover** highlights the chunk under the pointer and updates the inspector.
* **Click** a button, tag or box to activate it. Clicking anywhere in a window brings it to the front.
* **Drag** a title bar to move a window, one cell at a time, within the area below the toolbar.

### Cell overlay

Cyan areas are each span's occupied `cell_rect`; yellow outlines are its `pixel_rect`.
