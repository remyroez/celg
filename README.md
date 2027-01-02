# celg (Cell Grid)

English | [日本語](README.ja.md)

[![CI](https://github.com/remyroez/celg/actions/workflows/ci.yml/badge.svg)](https://github.com/remyroez/celg/actions/workflows/ci.yml)

**celg** is a renderer-agnostic, cell-based terminal-style layout and spatial navigation library written in **C11**, designed for traditional roguelikes, TUI-inspired game interfaces, and diegetic in-game console screens.

---

## Concept

Standard terminals partition a screen into uniform character cells: narrow characters take 1 cell, wide characters take 2 cells, and TUI applications arrange interactive views on that discrete grid.

**celg** pushes this model one step further onto an arbitrary logical framebuffer while staying **completely decoupled from rendering**:

* **Zero Rendering Dependency**: `celg` computes cell occupancy, wrapping, hit-testing, and directional navigation, while the host owns all rendering (bitmap fonts, TrueType fonts, texture atlases, graphical tiles, shaders) and draw order.
* **Unified `Chunk` Abstraction & Opaque User Data**: Every placed element—whether a text string, single glyph, graphical tile, icon, or menu item—is represented as a **Chunk**. `celg` stores no built-in font, color, or style attributes; instead, the host attaches arbitrary opaque **user data** (text pointer/length, foreground/background colors, font size, bold/italic/underline flags, selection state, tile IDs, etc.) to each Chunk and passes rendered dimensions via measurement callbacks or explicit sizes.
* **Dual Coordinate Modes (Cell-Snapped & Pixel-Continuous)**: Supports both traditional integer cell-boundary snapping (advancing to the next cell boundary based on occupied cell count) and pixel-continuous placement (flowing elements at pixel precision while reverse-calculating all occupied grid cells).
* **Multi-Span Line Wrapping (`Span`)**: When right-edge wrapping splits a single Chunk across two or more rows, the Chunk holds multiple occupied cell intervals (**Spans**), each recording its cell range together with the element/character `offset` and `length` so the host can draw each slice from the Chunk's user data.
* **Configurable Overlap Priority**: Chunks and layered console windows may overlap. Draw order remains up to the host, while mouse hit-testing priority is configurable—defaulting to **Later Wins**, so clicking the overlap where an oversized left Chunk bleeds into its right neighbor naturally selects the right Chunk.
* **Grouping & Dual Input Queries**: Chunks can be grouped into menus or layered retro-console windows. Hosts can query which cell or Chunk was clicked by mouse coordinates, or which cell/Chunk is reached when moving in an arbitrary direction from the current selection.

## Non-goals

The following are out of scope for `celg` and belong to the host: rendering and draw order, field of view (FOV), pathfinding, map generation, Unicode shaping and bidirectional text (BiDi), text editing, and scroll state management.

## Language & Milestones

* **Core Library**: Pure **C11** (`celg_` API prefix, zero external dependencies, C++-friendly headers).
* **Samples / Demos**: **C++20**.
* **Phase 1 (implemented)**: Fixed-width cell layout powering a minimal playable roguelike operable seamlessly with **both mouse and keyboard**.
* **Phase 2 (v0.2.0, implemented)** adds multi-span right-edge wrapping with `CELG_WRAP_CELL`, measured placement via `celg_measure_fn` and `celg_cursor_put_measured`, mixed-size row advancement via `celg_line_advance_mode`, and direct multi-span creation via `celg_chunk_create_spans`. Hit testing identifies the hit span, and directional navigation reports the destination span in `celg_nav_result.span_index`.
* **Phase 3 (v0.3.0, implemented)** adds pixel-continuous layout (`CELG_LAYOUT_PIXEL_CONTINUOUS`), cell-row snapping for line advance (`CELG_LINE_ADVANCE_CELL_ROW_SNAP`), pixel-to-cell coverage via `celg_pixel_rect_to_cells`, direct placement via `celg_chunk_create_pixel_rect` and `celg_chunk_create_pixel_spans`, and pixel cursor initialization via `celg_cursor_init_pixels`. It also adds exact pixel hit testing with `celg_hit_test_pixel` and `celg_hit_test_pixel_all`, per-group overlap policies (`celg_group_overlap_policy`), chunk `z_order`, modal groups via `celg_grid_set_modal_group`, and the `console_ui` sample.
* **v0.4.0 (implemented)** adds `celg_grid_get_stack` for allocation-free priority-order stack queries, `celg_cursor_set_origin` for cell-snapped cursor origin updates, `celg_status_name` for status names, `out_id == NULL` in `celg_cursor_put_cells`, a pure C11 minimal example (`examples/minimal/`), and the `celg::celg` target with `PROJECT_IS_TOP_LEVEL` defaults for subproject use.
* **Documentation**: [Architecture](docs/architecture.md), [Phase 1–3 API specification](docs/spec.md), [Phase 1 review](docs/review-phase1.md), [Phase 2 review](docs/review-phase2.md), [Phase 3 review](docs/review-phase3.md) (all of these, including the architecture and the specification, are written in Japanese), and [Changelog](CHANGELOG.md).

## Build & Test

From the repository root, enter the Nix Flake dev shell with `direnv allow` (with direnv installed and hooked into your shell) or `nix develop`. The shell provides CMake, Ninja, and the SDL3 and SDL3_ttf dependencies. With a local toolchain, use CMake and Ninja with a C11 compiler, plus a C++20 compiler and SDL dependencies when building the samples.

The `debug`, `sanitize` (ASan + UBSan), and `release` presets build the core, tests, and samples. The explicit `core-only` configuration builds the C11 core and tests with the samples disabled.

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
cmake --preset sanitize && cmake --build --preset sanitize && ctest --preset sanitize
cmake --preset release && cmake --build --preset release && ctest --preset release
cmake -B build/core-only -G Ninja -DCELG_BUILD_EXAMPLES=OFF -DCELG_BUILD_TESTS=ON -DCELG_WARNINGS_AS_ERRORS=ON && cmake --build build/core-only && ctest --test-dir build/core-only --output-on-failure
```

### Platforms Verified in CI

| Platform | Scope | Configurations |
| --- | --- | --- |
| Linux | C11 core and C++20 samples | debug, sanitize (ASan + UBSan), release, core-only |
| macOS | C11 core and C++20 samples | debug, sanitize (ASan + UBSan), release, core-only |
| Windows | C11 core only | Debug, Release |

## Using celg from CMake

Add the source tree with `add_subdirectory` and link `celg::celg`. As a subproject (`PROJECT_IS_TOP_LEVEL` is off), tests and samples are disabled by default, so neither SDL nor a C++ compiler is needed.

```cmake
add_subdirectory(third_party/celg)
target_link_libraries(your_app PRIVATE celg::celg)
```

Or fetch it:

```cmake
include(FetchContent)
FetchContent_Declare(celg
    GIT_REPOSITORY https://github.com/remyroez/celg.git
    GIT_TAG main) # Pin a commit or tag for reproducible builds.
FetchContent_MakeAvailable(celg)
target_link_libraries(your_app PRIVATE celg::celg)
```

The core of a host looks like this (error checks omitted). See [`examples/minimal/main.c`](examples/minimal/main.c) for the complete C11 program.

```c
celg_grid_config config = celg_grid_config_default(); /* 80x24 cells */
celg_grid *grid = NULL;
celg_grid_create(&config, &grid);

celg_chunk_desc desc = celg_chunk_desc_default();
desc.cell_rect = (celg_rect_i32){2, 1, 6, 1};
celg_chunk_id start;
celg_chunk_create(grid, &desc, &start);

celg_hit_result hit;
celg_hit_test_cell(grid, 3, 1, &hit); /* hit.chunk is start */

celg_nav_result next;
celg_nav_move_chunk(grid, start, CELG_DIR_E, NULL, &next); /* nothing there yet */

celg_grid_destroy(grid);
```

## Roguelike Sample

See the sample guides for architecture notes, symbols, and full controls: [English](examples/roguelike/README.md) | [日本語](examples/roguelike/README.ja.md).

Phase 2 adds a word-wrapped multi-span message log that highlights the span under the mouse, a 2×2 Ogre represented by one chunk, and a two-row heading using `CELG_LINE_ADVANCE_MAX_HEIGHT`. The Help popup uses `celg_nav_move_chunk` to move focus between multi-span items.

After building the `debug` preset, launch the sample from the repository root.

```sh
./build/debug/examples/roguelike/celg_roguelike
```

| Option | Behavior |
| --- | --- |
| `--seed N` | Use an unsigned decimal 64-bit seed. Defaults to the current time. |
| `--font PATH` | Try the specified TrueType font first. |
| `--bitmap` | Start with the built-in bitmap font. |
| `--headless-smoke` | Run the sample's smoke checks without opening a window. |
| `--screenshot FILE.bmp` | Render the initial screen to a BMP and exit. |
| `--popup inventory\|help` | Open the specified popup in a screenshot. Use with `--screenshot`. |

- **Move or attack** with the arrow keys, WASD, HJKL, or the numeric keypad. Use Y/U/B/N or keypad 7/9/1/3 for NW/NE/SW/SE. Left-click a map tile to take one step toward it or attack.
- **Wait** with `.`, keypad 5, or Shift+W. Toggle inventory with I and help with F1, ?, or Shift+H.
- **Menus** use the up/down movement keys to change focus. Enter, keypad Enter, or Space activates the focused item. Left-click an item or sidebar button to activate it. Esc or a click elsewhere in the grid dismisses inventory and help.
- **Font** uses F or the `[F] Font` button to switch at runtime between SDL3_ttf and the built-in bitmap font. The sample uses the bitmap font if no TrueType font loads.
- **Restart** with R. Quit with Q.

## Console UI Sample

The multi-window console demonstrates proportional text, overlap priority, modal dialogs, and live hit-test inspection. See the sample guides for details. [English](examples/console_ui/README.md) | [日本語](examples/console_ui/README.ja.md)

After building the `debug` preset, launch from the repository root.

```sh
./build/debug/examples/console_ui/celg_console_ui
```

| Option | Behavior |
| --- | --- |
| `--font PATH` | Try the specified TrueType font first. |
| `--bitmap` | Start with the built-in proportional bitmap font. |
| `--headless-smoke` | Run smoke checks without opening a window. |
| `--screenshot FILE.bmp` | Render to a BMP with the software renderer and exit. |
| `--modal` | Open the modal dialog in the screenshot. Use with `--screenshot`. |
| `--cells` | Show the cell overlay in the screenshot. Use with `--screenshot`. |

- Move focus with the arrow keys, `W`/`A`/`S`/`D`, or `H`/`J`/`K`/`L`. Activate the focused item with `Enter` or `Space`.
- Press `O` to toggle the cell overlay, `P` to switch the grid overlap policy, `V` to cycle line advance modes, `M` to toggle the modal dialog, and `F` to switch between TrueType and bitmap fonts. Press `R` to reset, `Esc` to close the dialog, and `Q` to quit.
- Hover over a chunk to highlight it and update the inspector. Click a window to bring it to the front (behind the others with `Grid: Earlier`) and click a button, tag, or box to activate it. Drag a title bar to move the window in cell increments below the toolbar.
- The overlay shows each span's occupied cells in cyan and its pixel rectangle in a yellow outline.

## Live Web Demos

Both C++20 samples are built for WebAssembly with Emscripten (`SDL3` + `SDL3_ttf` + bundled DejaVu fonts) and published on GitHub Pages:

* **Launcher**: [https://remyroez.github.io/celg/](https://remyroez.github.io/celg/)
* **Roguelike**: [https://remyroez.github.io/celg/roguelike/](https://remyroez.github.io/celg/roguelike/)
* **Console UI**: [https://remyroez.github.io/celg/console_ui/](https://remyroez.github.io/celg/console_ui/)

Press `F` inside either demo to toggle live between the bundled TrueType font and the built-in bitmap font. To build and serve the Web demos locally:

```sh
nix develop .#web -c ./tools/build-web.sh
python3 -m http.server --directory dist
```

## Security

Report security issues through GitHub Security Advisories (the repository's Security tab) where available, or otherwise through an Issue.

## License

Released under the [MIT License](LICENSE).
